#include "GeometrySmoother.h"
#include "Box.h"
#include "VertexCounter.h"
#include <macgyver/Exception.h>
#include <macgyver/Hash.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <ogr_geometry.h>
#include <string>
#include <unordered_map>
#include <utility>

namespace Fmi
{

namespace
{

using Weight = std::function<double(double dist)>;

// The Gaussian smoothing weight depends only on the normalized distance
// t = dist/radius in [0,1): with sigma = 1.5*radius,
//     w = exp(-(dist*dist)/(2*sigma*sigma)) = exp(-t*t/4.5).
// The exp argument therefore never leaves [-1/4.5, 0] ~= [-0.222, 0], a tiny
// domain on which a degree-5 Maclaurin series of exp is accurate to ~2e-7. We
// precompute a constexpr lookup table of w(t) so the hot smoothing loop does a
// table lookup + linear interpolation instead of std::exp, which is markedly
// slower on older glibc (e.g. RHEL8 / glibc 2.28 measured ~3x slower here).
// Smoothing is an approximation of the data, so the ~1e-6 table error is
// immaterial to the result.

constexpr int kGaussianLutSize = 256;

// exp(x) for the small negative domain above (std::exp is not constexpr in C++17)
constexpr double approx_exp_small_neg(double x)
{
  return 1.0 + x * (1.0 + x * (0.5 + x * (1.0 / 6 + x * (1.0 / 24 + x * (1.0 / 120)))));
}

struct GaussianLut
{
  std::array<double, kGaussianLutSize + 1> w{};
  constexpr GaussianLut()
  {
    for (int i = 0; i <= kGaussianLutSize; ++i)
    {
      const double t = static_cast<double>(i) / kGaussianLutSize;
      w[i] = approx_exp_small_neg(-(t * t) / 4.5);
    }
  }
};

constexpr GaussianLut kGaussianLut;

// Table lookup replacement for exp(-(dist*dist)/(2*(1.5*radius)^2))
inline double gaussian_weight(double dist, double radius)
{
  if (dist >= radius)
    return 0.0;
  const double f = (dist / radius) * kGaussianLutSize;
  int i = static_cast<int>(f);
  if (i >= kGaussianLutSize)  // guard against dist/radius rounding up to 1.0
    return kGaussianLut.w[kGaussianLutSize];
  const double frac = f - i;
  return kGaussianLut.w[i] * (1.0 - frac) + kGaussianLut.w[i + 1] * frac;
}

// Factory method to generate a lambda function for the chosen weighting function
Weight create_weight_lambda(GeometrySmoother::Type type, double radius)
{
  switch (type)
  {
    case GeometrySmoother::Type::Tukey:
      return [radius](double dist)
      {
        if (dist >= radius)
          return 0.0;

        double normalizedDistance = dist / radius;
        double t = (1.0 - (normalizedDistance * normalizedDistance));
        return t * t;
      };

    case GeometrySmoother::Type::Linear:
      return [radius](double dist)
      {
        if (dist >= radius)
          return 0.0;
        return (radius - dist) / radius;
      };

    case GeometrySmoother::Type::Average:
      return [radius](double dist)
      {
        if (dist >= radius)
          return 0.0;
        return 1.0;
      };

    case GeometrySmoother::Type::Gaussian:
    case GeometrySmoother::Type::Taubin:  // Taubin uses a Gaussian kernel for each pass
    default:
      return [radius](double dist) { return gaussian_weight(dist, radius); };
  }
}

// Utility class to handle weighting by a distance based filter
class LineFilter
{
 private:
  std::unordered_map<OGRPoint, OGRPoint, OGRPointHash, OGRPointEqual> m_cache;  // cached results
  VertexCounter m_counter;          // how many times a vertex appears in the full geometry
  Weight m_filter;                  // filterer
  std::vector<double> m_distances;  // distances between adjacent vertices in current polyline
  std::vector<int> m_counts;        // occurrence counts for current polyline
  OGRPoint m_first_point{0, 0};
  OGRPoint m_prev_point{0, 0};
  int m_first_pos = 0;
  double m_path_length = 0;
  double m_sum_x = 0;
  double m_sum_y = 0;
  double m_total_weight = 0;
  double m_relax = 1.0;  // relaxation factor: new = orig + relax*(avg - orig)
  bool m_from_cache = false;
  bool m_closed = false;
  bool m_debug = false;

 public:
  // relax = 1 moves each vertex all the way to the weighted average (the plain
  // moving-average smoother). A smaller positive relax is a partial (shrinking)
  // move; a negative relax inflates. Taubin smoothing alternates a positive and
  // a negative relax pass to smooth without shrinking.
  LineFilter(GeometrySmoother::Type t, double r, double relax = 1.0)
      : m_filter(create_weight_lambda(t, r)), m_relax(relax)
  {
  }

  void init(const OGRLineString* geom)
  {
    m_closed = geom->get_IsClosed();
    init_counts(geom);
    init_distances(geom);
  }

  // Start filtering from a point. Returns false if smoothing at the vertex is disabled
  bool reset(const OGRPoint* point, int i)
  {
    // Indicate filtering not accepted at least yet for append()
    m_total_weight = 0;
    m_from_cache = false;
    m_debug = false;
    m_first_pos = i;
    m_first_point = *point;

    if (!allowed(i))
      return false;

    // Cannot smoothen a point if when adjacent points are not allowed either or there would
    // be a gap between isobands where they diverge
    long n = m_counts.size();
    if (m_closed)
    {
      int prev = (i > 0 ? i - 1 : n - 2);  // yes, n-2 since first vertex is duplicated
      int next = (i < n - 2 ? i + 1 : 0);
      if (!allowed(prev) || !allowed(next))
        return false;
    }
    else
    {
      if (i > 0 && !allowed(i - 1))
        return false;
      if (i < n - 1 && !allowed(i + 1))
        return false;
    }

    // Caching guarantees there are no gaps between isobands simply due to the different winding
    // order of the polygons
    auto pos = m_cache.find(*point);
    if (pos != m_cache.end())
    {
      m_sum_x = pos->second.getX();  // Set result to be the cached (already relaxed) value
      m_sum_y = pos->second.getY();
      m_total_weight = 1;
      m_from_cache = true;
      return false;
    }

    m_prev_point = *point;
    m_path_length = 0;
    m_sum_x = 0;
    m_sum_y = 0;

    return true;
  }

  void append(OGRLineString* geom)
  {
    if (m_total_weight == 0)
      geom->addPoint(m_first_point.getX(), m_first_point.getY());  // filtering was not allowed
    else if (m_from_cache)
      geom->addPoint(m_sum_x, m_sum_y);  // already relaxed and cached, do not relax again
    else
    {
      // Weighted average position, then a relaxed move towards it from the
      // original vertex. relax==1 reproduces the plain moving average.
      const auto avg_x = m_sum_x / m_total_weight;
      const auto avg_y = m_sum_y / m_total_weight;
      const auto x = m_first_point.getX() + m_relax * (avg_x - m_first_point.getX());
      const auto y = m_first_point.getY() + m_relax * (avg_y - m_first_point.getY());
      geom->addPoint(x, y);

      m_cache.insert(std::make_pair(m_first_point, OGRPoint(x, y)));
    }
  }

  // Reset accumulated path length
  void resetPathLength()
  {
    m_path_length = 0;
    m_prev_point = m_first_point;
  }

  // Add a point
  bool add(const OGRLineString* geom, int j, int dist_pos)
  {
    const auto n = geom->getNumPoints();
    if (j < 0)
      j = n + j - 1;  // j=-1 becomes n-2, the last point is skipped as a duplicate of the 1st one
    else if (j >= n)
      j = j - n + 1;  // j=n becomes 1, 1st point is skipped as a duplicate of the last one

    OGRPoint pt;
    geom->getPoint(j, &pt);
    if (!allowed(j))
      return false;

    if (dist_pos < 0)
      dist_pos = n + dist_pos - 1;
    else if (dist_pos >= n)
      dist_pos = dist_pos - n + 1;

    double dist = 0.0;
    if (j != m_first_pos)
      dist = distance(dist_pos);

    double weight = m_filter(dist);
    if (weight == 0)
      return false;

    m_sum_x += weight * pt.getX();
    m_sum_y += weight * pt.getY();
    m_total_weight += weight;
    m_path_length = dist;
    m_prev_point = pt;

    return true;
  }

  // Test whether the vertex is allowed in smoothing
  bool allowed(int j)
  {
    // n=0: isoline, since counting is then disabled
    // n=1: unshared isoband edge, in practise grid edges or etc
    // n=2: shared isoband edge
    // n=4: shared isoband corner at a grid cell vertex
    auto n = m_counts[j];
    return (n == 0 || n == 2);
  }

  // Distance metric
  double distance(int dist_pos) const { return m_path_length + m_distances[dist_pos]; }

  // Function to calculate the Euclidean distance between two 2D vertices
  static double distance(const OGRPoint& v1, const OGRPoint& v2)
  {
    double x = v1.getX() - v2.getX();
    double y = v1.getY() - v2.getY();
    return std::hypot(x, y);
  }

  void count(const OGRGeometry* geom) { m_counter.add(geom); }

  // Initialize occurrence counts
  void init_counts(const OGRLineString* geom)
  {
    const auto n = geom->getNumPoints();
    m_counts.clear();
    m_counts.reserve(n);

    OGRPoint pt;
    for (int i = 0; i < n; i++)
    {
      geom->getPoint(i, &pt);
      auto count = m_counter.getCount(pt);
      m_counts.push_back(count);
    }
  }

  // Calculate distances between vertices in OGRLineString/OGRLinearRing
  void init_distances(const OGRLineString* geom)
  {
    const auto n = geom->getNumPoints();

    m_distances.clear();
    m_distances.reserve(n);

    for (int i = 0; i < n - 1; i++)
    {
      OGRPoint v1;
      OGRPoint v2;
      geom->getPoint(i, &v1);
      geom->getPoint(i + 1, &v2);
      m_distances.push_back(LineFilter::distance(v1, v2));
    }

    // To simplify subsequent processing
    if (geom->get_IsClosed())
      m_distances.push_back(m_distances.front());
  }
};

// Add the stencil points jmin..jmax around vertex i to the filter: first backwards from i,
// then forwards from i+1, in both directions until the filter radius is reached
void add_stencil(LineFilter& filter, const OGRLineString* g, int i, int jmin, int jmax)
{
  for (int j = i; j >= jmin; --j)
    if (!filter.add(g, j, j))
      break;

  filter.resetPathLength();
  for (int j = i + 1; j <= jmax; ++j)
    if (!filter.add(g, j, j - 1))
      break;
}

// Forward declaration needed since two functions call each other
OGRGeometry* apply_filter(const OGRGeometry* theGeom, LineFilter& filter, uint iterations);

// Linestrings may be closed, in which case we handle them like linearrings
OGRLineString* apply_filter(const OGRLineString* geom, LineFilter& filter, uint iterations)
{
  try
  {
    if (geom == nullptr || geom->IsEmpty() != 0)
      return nullptr;

    const bool closed = (geom->get_IsClosed() == 1);

    // To avoid repeated recalculation and unordered_map fetches
    filter.init(geom);

    const OGRLineString* g = geom;
    OGRLineString* out = nullptr;

    OGRPoint v1;

    for (uint iter = 0; iter < iterations; iter++)
    {
      if (iter > 0)
        g = out;                // replace geom with filtered linestring
      out = new OGRLineString;  // new filtered result

      const int n = g->getNumPoints();
      const int max_closed_length = n / 4;  // do not process closed rings too much
      const int imax = (closed ? n - 2 : n - 1);
      for (int i = 0; i <= imax; i++)
      {
        g->getPoint(i, &v1);

        if (filter.reset(&v1, i))
        {
          // Make sure the filter has a symmetric number of points to prevent excessive isoline
          // shrinkage at the ends if the number of iterations is > 1. The effective smoothing
          // radius thus shrinks when we get close to the isoline end points.

          // Closed isoline stencil is always symmetric. Otherwise use the shorter of lengths
          // to start (0) and end vertices (n-1)
          const int max_offset = (closed ? max_closed_length : std::min(i - 0, n - 1 - i));

          // Iterate backwards and forwards until radius is reached
          add_stencil(filter, g, i, i - max_offset, i + max_offset);
        }
        filter.append(out);
      }
      if (closed && out->getNumPoints() > 0)
      {
        // OGRLineString::closeRings() is a no-op (it only operates on
        // polygon-related types). The smoothing loop processed indices
        // 0..n-2 and wrote n-1 vertices, dropping the original closing
        // duplicate v_{n-1}=v_0. For a closed polyline the caller still
        // expects first==last, so explicitly append a copy of the first
        // smoothed vertex.
        OGRPoint first;
        out->getPoint(0, &first);
        out->addPoint(first.getX(), first.getY());
      }

      if (iter > 0)
        delete g;  // the result of the previous iteration
    }

    return out;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// Linearrings must be filtered with wraparound. There is a risk that if the specified radius
// is larger than the size of the ring, an averaging filter would transform all coordinates to
// the same value.
OGRLinearRing* apply_filter(const OGRLinearRing* geom, LineFilter& filter, uint iterations)
{
  try
  {
    if (geom == nullptr || geom->IsEmpty() != 0)
      return nullptr;

    // To avoid repeated recalculation and unordered_map fetches
    filter.init(geom);

    const OGRLinearRing* g = geom;
    OGRLinearRing* out = nullptr;

    OGRPoint v1;

    for (uint iter = 0; iter < iterations; iter++)
    {
      if (iter > 0)
        g = out;                // replace geom with filtered linestring
      out = new OGRLinearRing;  // new filtered result

      const int n = g->getNumPoints();
      const int max_closed_length = n / 4;  // do not process closed rings too much
      for (int i = 0; i < n - 1; i++)       // do not process the last point, duplicate it later
      {
        g->getPoint(i, &v1);

        if (filter.reset(&v1, i))
        {
          // Iterate backwards and forwards until max radius is reached
          add_stencil(filter, g, i, i - max_closed_length, i + max_closed_length);
        }
        filter.append(out);
      }

      out->closeRings();  // Make sure the ring is exactly closed, rounding errors may be present

      if (iter > 0)
        delete g;  // the result of the previous iteration
    }

    return out;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRMultiPolygon* apply_filter(const OGRMultiPolygon* geom, LineFilter& filter, uint iterations)
{
  try
  {
    if (geom == nullptr || geom->IsEmpty() != 0)
      return nullptr;

    auto* out = new OGRMultiPolygon();

    for (int i = 0, n = geom->getNumGeometries(); i < n; ++i)
    {
      const auto* g = geom->getGeometryRef(i);
      auto* new_g = apply_filter(g, filter, iterations);
      if (new_g != nullptr)
        out->addGeometryDirectly(new_g);
    }

    return out;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRMultiLineString* apply_filter(const OGRMultiLineString* geom,
                                 LineFilter& filter,
                                 uint iterations)
{
  try
  {
    if (geom == nullptr || geom->IsEmpty() != 0)
      return nullptr;

    auto* out = new OGRMultiLineString();

    for (int i = 0, n = geom->getNumGeometries(); i < n; ++i)
    {
      auto* new_g = apply_filter(geom->getGeometryRef(i), filter, iterations);
      if (new_g != nullptr)
        out->addGeometryDirectly(new_g);
    }

    return out;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRGeometryCollection* apply_filter(const OGRGeometryCollection* geom,
                                    LineFilter& filter,
                                    uint iterations)
{
  try
  {
    if (geom == nullptr || geom->IsEmpty() != 0)
      return nullptr;

    auto* out = new OGRGeometryCollection();

    for (int i = 0, n = geom->getNumGeometries(); i < n; ++i)
    {
      const auto* g = geom->getGeometryRef(i);
      auto* new_g = apply_filter(g, filter, iterations);
      if (new_g != nullptr)
        out->addGeometryDirectly(new_g);
    }

    return out;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRPolygon* apply_filter(const OGRPolygon* geom, LineFilter& filter, uint iterations)
{
  try
  {
    if (geom == nullptr || geom->IsEmpty() != 0)
      return nullptr;

    auto* out = new OGRPolygon();
    const auto* exterior = geom->getExteriorRing();
    auto* new_exterior = apply_filter(exterior, filter, iterations);
    out->addRingDirectly(new_exterior);

    for (int i = 0, n = geom->getNumInteriorRings(); i < n; ++i)
    {
      const auto* hole = geom->getInteriorRing(i);
      auto* new_hole = apply_filter(hole, filter, iterations);
      out->addRingDirectly(new_hole);
    }

    return out;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRGeometry* apply_filter(const OGRGeometry* geom, LineFilter& filter, uint iterations)
{
  try
  {
    OGRwkbGeometryType id = geom->getGeometryType();

    switch (id)
    {
      case wkbMultiLineString:
        return apply_filter(dynamic_cast<const OGRMultiLineString*>(geom), filter, iterations);
      case wkbLineString:
        return apply_filter(dynamic_cast<const OGRLineString*>(geom), filter, iterations);
      case wkbLinearRing:
        return apply_filter(dynamic_cast<const OGRLinearRing*>(geom), filter, iterations);
      case wkbPolygon:
        return apply_filter(dynamic_cast<const OGRPolygon*>(geom), filter, iterations);
      case wkbMultiPolygon:
        return apply_filter(dynamic_cast<const OGRMultiPolygon*>(geom), filter, iterations);
      case wkbGeometryCollection:
        return apply_filter(dynamic_cast<const OGRGeometryCollection*>(geom), filter, iterations);
      case wkbPoint:
      case wkbMultiPoint:
        return geom->clone();  // nothing to smooth
      default:
        throw Fmi::Exception::Trace(
            BCP, "Encountered an unknown geometry component while filtering an isoline/isoband");
    }
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// Apply the filter to a single geometry
void apply_filter(OGRGeometryPtr& geom_ptr, LineFilter& filter, uint iterations)
{
  try
  {
    auto* out = apply_filter(geom_ptr.get(), filter, iterations);
    // The result is in the same spatial reference
    if (out != nullptr)
      out->assignSpatialReference(geom_ptr->getSpatialReference());
    geom_ptr.reset(out);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// One smoothing pass over the whole set with a single relaxation factor. The
// vertex counts are recomputed from the current (possibly already smoothed)
// geometries so that shared isoband edges are detected by coordinate and stay
// frozen together; the per-pass cache keeps shared edges bit-identical.
void apply_pass(std::vector<OGRGeometryPtr>& geoms,
                GeometrySmoother::Type kernel,
                double radius,
                double relax,
                bool preserve_topology)
{
  try
  {
    LineFilter filter(kernel, radius, relax);

    if (preserve_topology)
      for (const auto& geom_ptr : geoms)
        if (geom_ptr && !geom_ptr->IsEmpty())
          filter.count(geom_ptr.get());

    for (auto& geom_ptr : geoms)
      if (geom_ptr && !geom_ptr->IsEmpty())
        apply_filter(geom_ptr, filter, 1);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

}  // namespace

// Apply the filter
void GeometrySmoother::apply(std::vector<OGRGeometryPtr>& geoms, bool preserve_topology) const
{
  try
  {
    if (m_type == GeometrySmoother::Type::None || m_iterations == 0 || m_radius <= 0)
      return;

    if (m_type == GeometrySmoother::Type::Taubin)
    {
      // Each Taubin iteration is a shrinking (lambda) pass followed by an
      // inflating (mu) pass, so low-frequency shape and feature sizes are
      // preserved instead of collapsing.
      for (uint iter = 0; iter < m_iterations; ++iter)
      {
        apply_pass(geoms, GeometrySmoother::Type::Taubin, m_radius, m_lambda, preserve_topology);
        apply_pass(geoms, GeometrySmoother::Type::Taubin, m_radius, m_mu, preserve_topology);
      }
      return;
    }

    LineFilter filter(m_type, m_radius);

    if (preserve_topology)
      for (const auto& geom_ptr : geoms)
        if (geom_ptr && !geom_ptr->IsEmpty())
          filter.count(geom_ptr.get());

    for (auto& geom_ptr : geoms)
      if (geom_ptr && !geom_ptr->IsEmpty())
        apply_filter(geom_ptr, filter, m_iterations);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// Alter the pixel radius to a metric one based on a BBOX
void GeometrySmoother::bbox(const Fmi::Box& box)
{
  double x1 = 0;
  double y1 = 0;
  double x2 = m_radius;
  double y2 = 0;
  box.itransform(x1, y1);
  box.itransform(x2, y2);
  m_radius = std::hypot(x2 - x1, y2 - y1);
}

// Hash value for caching purposes
std::size_t GeometrySmoother::hash_value() const
{
  try
  {
    auto hash = Fmi::hash_value(static_cast<unsigned int>(m_type));
    Fmi::hash_combine(hash, Fmi::hash_value(m_radius));
    Fmi::hash_combine(hash, Fmi::hash_value(m_iterations));
    if (m_type == GeometrySmoother::Type::Taubin)
    {
      Fmi::hash_combine(hash, Fmi::hash_value(m_lambda));
      Fmi::hash_combine(hash, Fmi::hash_value(m_mu));
    }
    return hash;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

}  // namespace Fmi
