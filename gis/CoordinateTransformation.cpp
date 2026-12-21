#include "CoordinateTransformation.h"
#include "Box.h"
#include "GeometryProjector.h"
#include "Interrupt.h"
#include "OGR.h"
#include "OGRCoordinateTransformationFactory.h"
#include "ProjInfo.h"
#include "SpatialReference.h"
#include <macgyver/Exception.h>
#include <macgyver/Hash.h>
#include <cmath>
#include <limits>
#include <list>
#include <mutex>
#include <ogr_geometry.h>
#include <string>
#include <utility>

namespace Fmi
{

namespace
{
bool isEmpty(const OGREnvelope& env)
{
  try
  {
    return (env.MinX == 0 && env.MinY == 0 && env.MaxX == 0 && env.MaxY == 0);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// Create the transformation from the WKT of the spatial references. PROJ strings
// cannot express all datum shifts (EPSG:4326 -> EPSG:27700 differs from the
// proper transformation by over 100 m when created from them), but the WKT
// keeps the authority codes so that PROJ can choose the best operation. The
// PROJ strings remain as a fallback for definitions whose WKT cannot be used.
OGRCoordinateTransformationFactory::Ptr create_transformation(const SpatialReference& theSource,
                                                              const SpatialReference& theTarget)
{
  try
  {
    return OGRCoordinateTransformationFactory::Create(theSource.WKT(), theTarget.WKT());
  }
  catch (...)
  {
    return OGRCoordinateTransformationFactory::Create(theSource.projInfo().projStr(),
                                                      theTarget.projInfo().projStr());
  }
}

bool contains_longitudes(const OGREnvelope& env1, const OGREnvelope& env2)
{
  try
  {
    return env1.MinX <= env2.MinX && env1.MaxX >= env2.MaxX;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}
struct OGRGeometryDeleter
{
  void operator()(OGRGeometry* g) const noexcept { OGRGeometryFactory::destroyGeometry(g); }
};

using GeometryPtr = std::unique_ptr<OGRGeometry, OGRGeometryDeleter>;

GeometryPtr make_geometry_ptr(OGRGeometry* geometry)
{
  return GeometryPtr(geometry);
}

// Clone the geometry, clipping it to the projected bounds of the projector if it extends
// outside them. Returns nullptr if nothing remains.
GeometryPtr clip_to_projected_bounds(const OGRGeometry& geom, const GeometryProjector& projector)
{
  auto g = make_geometry_ptr(geom.clone());
  OGR::normalizeWindingOrder(g.get());

  if (projector.hasProjectedBounds())
  {
    double minX = NAN;
    double minY = NAN;
    double maxX = NAN;
    double maxY = NAN;
    projector.getProjectedBounds(minX, minY, maxX, maxY);

    OGREnvelope env;
    g->getEnvelope(&env);

    // Only clip if the geometry extends outside the bounds
    if (env.MinX < minX || env.MaxX > maxX || env.MinY < minY || env.MaxY > maxY)
    {
      auto clipped = make_geometry_ptr(OGR::polyclip(*g, Box(minX, minY, maxX, maxY)));
      if (!clipped || clipped->IsEmpty())
        return nullptr;
      g = std::move(clipped);
    }
  }

  return g;
}

// True if the geometry has been lost
bool is_lost(const GeometryPtr& g)
{
  return (!g || g->IsEmpty());
}

// Cut and clip the geometry with the interrupts of the target projection. Returns nullptr
// if nothing remains.
GeometryPtr apply_interrupt(GeometryPtr g,
                            const Interrupt& interrupt,
                            const OGREnvelope& cutEnvelope,
                            double densifyKm,
                            bool use_cut_geometry)
{
  for (const auto& box : interrupt.cuts)
  {
    g = make_geometry_ptr(OGR::polycut(*g, box, densifyKm));
    if (is_lost(g))
      return nullptr;
  }

  for (auto shape : interrupt.shapeCuts)  // copy, the OGR API takes a non-const reference
  {
    g = make_geometry_ptr(OGR::polycut(*g, shape, densifyKm));
    if (is_lost(g))
      return nullptr;
  }

  for (auto shape : interrupt.shapeClips)  // copy, the OGR API takes a non-const reference
  {
    g = make_geometry_ptr(OGR::polyclip(*g, shape, densifyKm));
    if (is_lost(g))
      return nullptr;
  }

  if (use_cut_geometry && interrupt.cutGeometry)
  {
    // Most features of a map are far from the cut, and removing nothing from them with
    // a GEOS overlay costs more than projecting them
    OGREnvelope env;
    g->getEnvelope(&env);
    if (env.Intersects(cutEnvelope) != 0)
    {
      g = make_geometry_ptr(g->Difference(interrupt.cutGeometry.get()));
      if (is_lost(g))
        return nullptr;
    }
  }

  if (interrupt.andGeometry)
  {
    g = make_geometry_ptr(g->Intersection(interrupt.andGeometry.get()));
    if (is_lost(g))
      return nullptr;
  }
  return g;
}
}  // namespace

class CoordinateTransformation::Impl
{
 public:
  ~Impl() = default;
  Impl() = delete;

  Impl(const Impl& other)
      : m_source(other.m_source),
        m_target(other.m_target),
        m_transformation(create_transformation(other.m_source, other.m_target)),
        m_hash(other.m_hash)
  {
  }

  Impl(const SpatialReference& theSource, const SpatialReference& theTarget)
      : m_source(theSource),
        m_target(theTarget),
        m_transformation(create_transformation(theSource, theTarget))
  {
    try
    {
      m_hash = theSource.hashValue();
      Fmi::hash_combine(m_hash, theTarget.hashValue());
    }
    catch (...)
    {
      throw Fmi::Exception::Trace(BCP, "Operation failed!");
    }
  }

  Impl& operator=(const Impl&) = delete;

  // The interrupts depend only on the target projection, but building them involves GEOS
  // operations. They are built once on first use instead of once per transformed geometry,
  // which dominated reading large tables such as GSHHG coastlines into LAEA projections.
  struct Interrupts
  {
    Interrupt interrupt;
    OGREnvelope targetEnvelope;  // interruptEnvelope() of the target
    OGREnvelope cutEnvelope;     // envelope of interrupt.cutGeometry
  };

  const Interrupts& interrupts() const
  {
    std::call_once(m_interrupts_once,
                   [this]()
                   {
                     m_interrupts.interrupt = interruptGeometry(m_target);
                     m_interrupts.targetEnvelope = interruptEnvelope(m_target);
                     if (m_interrupts.interrupt.cutGeometry)
                       m_interrupts.interrupt.cutGeometry->getEnvelope(&m_interrupts.cutEnvelope);
                   });
    return m_interrupts;
  }

  const SpatialReference m_source;
  const SpatialReference m_target;
  OGRCoordinateTransformationFactory::Ptr m_transformation;
  std::size_t m_hash = 0;

 private:
  mutable std::once_flag m_interrupts_once;
  mutable Interrupts m_interrupts;
};

CoordinateTransformation::CoordinateTransformation(const CoordinateTransformation& other)
    : impl(new Impl(*other.impl))
{
}

CoordinateTransformation::CoordinateTransformation(CoordinateTransformation&& other) noexcept
    : impl(std::move(other.impl))
{
}

CoordinateTransformation::CoordinateTransformation(const SpatialReference& theSource,
                                                   const SpatialReference& theTarget)
    : impl(new Impl(theSource, theTarget))
{
}

bool CoordinateTransformation::transform(double& x, double& y) const
{
  try
  {
    bool ok = (impl->m_transformation->Transform(1, &x, &y) != 0);

    if (!ok)
    {
      x = std::numeric_limits<double>::quiet_NaN();
      y = x;
      return false;
    }

    return true;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

bool CoordinateTransformation::transform(std::vector<double>& x, std::vector<double>& y) const
{
  try
  {
    if (x.size() != y.size())
      throw Fmi::Exception::Trace(BCP, "X- and Y-coordinate vector sizes do not match");

    if (x.empty())
      throw Fmi::Exception::Trace(
          BCP, "Cannot do coordinate transformation for empty X- and Y-coordinate vectors");

    int n = static_cast<int>(x.size());
    std::vector<int> flags(n, 0);

    bool ok =
        (impl->m_transformation->Transform(n, x.data(), y.data(), nullptr, flags.data()) != 0);

    for (std::size_t i = 0; i < flags.size(); i++)
    {
      if (flags[i] == 0)
      {
        x[i] = std::numeric_limits<double>::quiet_NaN();
        y[i] = x[i];
      }
    }

    return ok;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

bool CoordinateTransformation::transform(OGRGeometry& geom) const
{
  try
  {
    bool ok = (geom.transform(impl->m_transformation.get()) == OGRERR_NONE);
    return ok;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

const SpatialReference& CoordinateTransformation::getSourceCS() const
{
  try
  {
    return impl->m_source;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

const SpatialReference& CoordinateTransformation::getTargetCS() const
{
  try
  {
    return impl->m_target;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

const OGRCoordinateTransformation& CoordinateTransformation::operator*() const
{
  try
  {
    return *impl->m_transformation;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRCoordinateTransformation* CoordinateTransformation::get() const
{
  try
  {
    return impl->m_transformation.get();
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRGeometry* CoordinateTransformation::transformGeometry(const OGRGeometry& geom,
                                                         double theMaximumSegmentLength) const
{
  try
  {
    // Source is geographic

    GeometryProjector projector(impl->m_source.get(), impl->m_target.get());
    const double global_bound = 30000 * 1e3;  // 30,000 km
    projector.setProjectedBounds(-global_bound, -global_bound, global_bound, global_bound);
    projector.setDensifyResolutionKm(theMaximumSegmentLength);
    return transformGeometry(geom, projector);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRGeometry* CoordinateTransformation::transformGeometry(const OGRGeometry& geom,
                                                         const GeometryProjector& projector) const
{
  try
  {
    if (!impl->m_source.isGeographic())
    {
      auto g = make_geometry_ptr(geom.clone());
      if (!this->transform(*g))
        return nullptr;
      OGR::normalizeWindingOrder(g.get());
      return g.release();
    }

    // Both source and target are geographic and identical: skip reprojection and interrupts
    if (impl->m_target.isGeographic() && impl->m_source.get()->IsSame(impl->m_target.get()))
      return clip_to_projected_bounds(geom, projector).release();

    const auto& interrupts = impl->interrupts();
    const auto& interrupt = interrupts.interrupt;
    const auto& target_envelope = interrupts.targetEnvelope;

    OGREnvelope shape_envelope;
    geom.getEnvelope(&shape_envelope);

    if (interrupt.empty())
    {
      auto result = projector.projectGeometry(&geom);
      return result.release();
    }

    const bool use_cut_geometry =
        (isEmpty(target_envelope) || !contains_longitudes(shape_envelope, target_envelope));

    auto g = apply_interrupt(make_geometry_ptr(geom.clone()),
                             interrupt,
                             interrupts.cutEnvelope,
                             projector.getDensifyResolutionKm(),
                             use_cut_geometry);
    if (!g)
      return nullptr;

    auto result = projector.projectGeometry(g.get());
    OGR::normalizeWindingOrder(result.get());
    return result.release();
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

std::size_t CoordinateTransformation::hashValue() const
{
  try
  {
    return impl->m_hash;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

}  // namespace Fmi
