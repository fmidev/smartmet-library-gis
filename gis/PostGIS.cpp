#ifdef UNIX

#include "PostGIS.h"
#include "CoordinateTransformation.h"
#include "GdalError.h"
#include "GeometryProjector.h"
#include "SpatialReference.h"
#include <fmt/format.h>
#include <macgyver/Cancellation.h>
#include <macgyver/DateTime.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <memory>
#include <ogrsf_frmts.h>
#include <stdexcept>
#include <utility>

#if GDAL_VERSION_MAJOR > 3 || (GDAL_VERSION_MAJOR == 3 && GDAL_VERSION_MINOR >= 13)
struct OGRSpatialReferenceReleaser
{
  void operator()(OGRSpatialReference* p) const
  {
    if (p)
      p->Release();
  }
};
#endif

// Segment geometries by 1 degree accuracy when clipping/cutting to a rectangle
const double default_segmentation_length = 1.0;

namespace
{

// Force the last point of a polygon ring to be exactly equal to the first when the gap
// between them is a small floating-point error.  Polygon rings must always be closed by
// definition; any non-zero gap is a data-quality issue that can cause rendering artefacts
// (spurious lines from the polygon interior to the bounding-box boundary).
//
// We only close gaps that are smaller than 1e-6 × the coordinate magnitude — i.e., gaps
// that are pure floating-point noise and not a genuine geometry defect.  For typical
// WGS-84 coordinates (lon ≈ 25, lat ≈ 65) this is about 6.5e-5 degrees ≈ 7 m; for
// ETRS-TM35FIN coordinates (y ≈ 7 000 000 m) it is about 7 m as well.
void forceCloseRingIfNeeded(OGRLinearRing* ring)
{
  if (!ring)
    return;
  const int n = ring->getNumPoints();
  if (n < 2)
    return;

  const double x0 = ring->getX(0);
  const double y0 = ring->getY(0);
  const double xn = ring->getX(n - 1);
  const double yn = ring->getY(n - 1);

  if (x0 == xn && y0 == yn)
    return;  // already exactly closed

  const double dx = x0 - xn;
  const double dy = y0 - yn;
  const double gap = std::sqrt(dx * dx + dy * dy);

  // Threshold: 1e-6 × coordinate magnitude, floored at 1e-10 to handle near-zero coords.
  const double mag =
      std::max({std::abs(x0), std::abs(y0), std::abs(xn), std::abs(yn), 1.0});
  if (gap < mag * 1e-6)
    ring->setPoint(n - 1, x0, y0);
}

// OGR reports read failures through the CPL error stack rather than through the
// return value: a cursor that dies mid-FETCH makes GetNextFeature() return
// nullptr, which is indistinguishable from a clean end of data. Silently
// returning nothing turns a lost connection or a cancelled query into an empty
// result set that the caller cannot tell from a genuinely empty table -- and may
// then cache for the lifetime of the process.
//
// next_feature() resets the error state immediately before each fetch, so after
// the loop the state describes only the fetch that ended it. Errors raised by
// anything done between two fetches -- a failed reprojection, for example -- are
// cleared by the next fetch and are accounted for separately below.
//
// Note that SetAttributeFilter() reports success for a WHERE clause that the
// server will go on to reject, because OGR parses the expression itself. Such a
// query fails at FETCH time, and this is what catches it.
void checkReadErrors(const std::string& theName)
{
  if (CPLGetLastErrorType() < CE_Failure)
    return;

  throw std::runtime_error(
      fmt::format("Failed to read '{}' from the database: {}", theName, CPLGetLastErrorMsg()));
}

// A reprojection failure yields nullptr for one feature, and dropping a single
// feature that falls outside the target projection is normal. Dropping every
// feature is not: it means the transformation itself is unusable (a transient
// PROJ failure, an unavailable datum shift), which must not be reported as an
// empty table for the same reason as above.
//
// theError is what GDAL reported for the first dropped feature, see
// noteDroppedGeometry(). It may be empty: a feature that is merely outside the
// valid area of the target projection is dropped without any GDAL error.
void checkDroppedGeometries(const std::string& theName,
                            std::size_t theGeometries,
                            std::size_t theDropped,
                            const std::string& theError)
{
  if (theDropped == 0 || theGeometries > 0)
    return;

  throw std::runtime_error(
      fmt::format("Failed to reproject any of the {} geometries read from '{}'{}",
                  theDropped,
                  theName,
                  theError));
}

// Count a dropped feature and remember what GDAL said about the first one. The
// message must be collected right away, since the next fetch resets the error
// state (see checkReadErrors).
void noteDroppedGeometry(std::size_t& theDropped, std::string& theError)
{
  if (theDropped++ == 0)
    theError = Fmi::gdalErrorSuffix();
}

void forceClosePolygonRings(OGRGeometry* geom)
{
  if (!geom)
    return;

  switch (wkbFlatten(geom->getGeometryType()))
  {
    case wkbPolygon:
    {
      auto* poly = static_cast<OGRPolygon*>(geom);
      forceCloseRingIfNeeded(poly->getExteriorRing());
      for (int i = 0; i < poly->getNumInteriorRings(); ++i)
        forceCloseRingIfNeeded(poly->getInteriorRing(i));
      break;
    }
    case wkbMultiPolygon:
    case wkbGeometryCollection:
    {
      auto* coll = static_cast<OGRGeometryCollection*>(geom);
      for (int i = 0; i < coll->getNumGeometries(); ++i)
        forceClosePolygonRings(coll->getGeometryRef(i));
      break;
    }
    default:
      break;
  }
}

}  // namespace

namespace Fmi
{
#if 0
void print_orientation(OGRGeometry& geom);

void print_orientation(OGRLinearRing& geom)
{
  if (geom.isClockwise())
    std::cout << " linearring is CW\n";
  else
    std::cout << " linearring is CCW\n";
}

void print_orientation(OGRPolygon& geom)
{
  if (geom.IsEmpty()) return;
  std::cout << "Polygon exterior ";
  print_orientation(*geom.getExteriorRing());
  std::cout << "\tNumber of holes: " << geom.getNumInteriorRings() << "\n";
  for (int i = 0, n = geom.getNumInteriorRings(); i < n; ++i)
  {
    std::cout << "\thole " << i << " ";
    print_orientation(*geom.getInteriorRing(i));
  }
}

void print_orientation(OGRMultiPolygon& geom)
{
  if (geom.IsEmpty()) return;
  for (int i = 0, n = geom.getNumGeometries(); i < n; ++i)
  {
    std::cout << "Multipolygon:\n";
    print_orientation(dynamic_cast<OGRPolygon&>(*geom.getGeometryRef(i)));
  }
}

void print_orientation(OGRGeometryCollection& geom)
{
  if (geom.IsEmpty()) return;
  for (int i = 0, n = geom.getNumGeometries(); i < n; ++i)
  {
    std::cout << "Collection:\n";
    print_orientation(*geom.getGeometryRef(i));
  }
}

void print_orientation(OGRGeometry& geom)
{
  OGRwkbGeometryType id = geom.getGeometryType();

  switch (id)
  {
    case wkbPoint:
    case wkbPoint25D:
    case wkbLineString:
    case wkbLineString25D:
    case wkbMultiPoint:
    case wkbMultiPoint25D:
    case wkbMultiLineString:
    case wkbMultiLineString25D:
      break;
    case wkbLinearRing:
      return print_orientation(dynamic_cast<OGRLinearRing&>(geom));
    case wkbPolygon:
    case wkbPolygon25D:
      return print_orientation(dynamic_cast<OGRPolygon&>(geom));
    case wkbMultiPolygon:
    case wkbMultiPolygon25D:
      return print_orientation(dynamic_cast<OGRMultiPolygon&>(geom));
    case wkbGeometryCollection:
    case wkbGeometryCollection25D:
      return print_orientation(dynamic_cast<OGRGeometryCollection&>(geom));
    default:
      throw std::runtime_error("FOOBAR");
  }
}
#endif

namespace PostGIS
{
namespace
{
// Establish the attribute filter
void set_attribute_filter(OGRLayer& layer,
                          const std::optional<std::string>& theWhereClause,
                          const std::string& theName)
{
  if (theWhereClause && !theWhereClause->empty())
  {
    CPLErrorReset();
    auto err = layer.SetAttributeFilter(theWhereClause->c_str());
    if (err != OGRERR_NONE)
      throw std::runtime_error("Failed to set filter '" + *theWhereClause + "' on '" + theName +
                               "'" + Fmi::gdalErrorSuffix());
  }
  else
  {
    // The layer is owned by the connection and remembers the filter of the previous read
    layer.SetAttributeFilter(nullptr);
  }
}

// The next feature of the layer, or an empty pointer at the end
std::shared_ptr<OGRFeature> next_feature(OGRLayer& layer)
{
  CPLErrorReset();  // see checkReadErrors()
  return std::shared_ptr<OGRFeature>(
      layer.GetNextFeature(), [](OGRFeature* feature) { OGRFeature::DestroyFeature(feature); });
}

// Assign the spatial reference of the layer (WGS84 if not set) to the collection
void assign_layer_spatial_reference(OGRGeometryCollection& out, OGRLayer& layer)
{
  if (layer.GetSpatialRef() == nullptr)
  {
    // assignSpatialReference takes its own reference
    std::unique_ptr<OGRSpatialReference, OGRSpatialReferenceReleaser> wgs84(
        new OGRSpatialReference(), OGRSpatialReferenceReleaser());
    wgs84->SetFromUserInput("WGS84");
    out.assignSpatialReference(wgs84.get());
  }
  else
  {
    std::unique_ptr<OGRSpatialReference, OGRSpatialReferenceReleaser> crs(
        layer.GetSpatialRef()->Clone(), OGRSpatialReferenceReleaser());
    crs->SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    out.assignSpatialReference(crs.get());
  }
}

// Add the geometry to the collection, or count it as dropped if it is null
void add_geometry(OGRGeometryCollection& out,
                  OGRGeometry* clone,
                  std::size_t& geometries,
                  std::size_t& dropped,
                  std::string& error)
{
  if (clone != nullptr)
  {
    forceClosePolygonRings(clone);
    out.addGeometryDirectly(clone);  // takes ownership
    ++geometries;
  }
  else
    noteDroppedGeometry(dropped, error);
}

// Global projection bounds and the default densification
void configure_projector(GeometryProjector& projector)
{
  const double global_bound = 30000 * 1e3;  // 30,000 km
  projector.setProjectedBounds(-global_bound, -global_bound, global_bound, global_bound);
  projector.setDensifyResolutionKm(default_segmentation_length);
}

// Set the feature geometry, transformed to the target spatial reference if requested
void set_feature_geometry(Feature& item,
                          const OGRGeometry& geometry,
                          CoordinateTransformation* transformation,
                          GeometryProjector* projector,
                          const Fmi::SpatialReference* theSR)
{
  if (transformation == nullptr)
  {
    auto* clone = geometry.clone();
    forceClosePolygonRings(clone);
    item.geom.reset(clone);
    return;
  }

  auto* clone = transformation->transformGeometry(geometry, *projector);
  forceClosePolygonRings(clone);
  item.geom.reset(clone);
  if (clone != nullptr)
  {
    // Note: We clone the input SR since we have no lifetime guarantees for it
    std::shared_ptr<OGRSpatialReference> tmp(theSR->get()->Clone(),
                                             [](OGRSpatialReference* sr) { sr->Release(); });
    item.geom->assignSpatialReference(tmp.get());
  }
}
}  // namespace

// ----------------------------------------------------------------------
/*!
 * \brief Fetch a shape from the database
 *
 * \param theName "schema.table"
 * \param theSR nullptr, if original SR in database is desired
 */
// ----------------------------------------------------------------------

OGRGeometryPtr read(const Fmi::SpatialReference* theSR,
                    const GDALDataPtr& theConnection,
                    const std::string& theName,
                    const std::optional<std::string>& theWhereClause)
{
  // Get time column in UTC time
  theConnection->ExecuteSQL("SET TIME ZONE UTC", nullptr, nullptr);

  // Fetch the layer, which is owned by the data source
  CPLErrorReset();
  OGRLayer* layer = theConnection->GetLayerByName(theName.c_str());
  if (layer == nullptr)
    throw std::runtime_error("Failed to read '" + theName + "' from the database" +
                             Fmi::gdalErrorSuffix());

  // Establish the filter

  set_attribute_filter(*layer, theWhereClause, theName);

  // Owned from the start, since reprojection and the cancellation checks may throw
  auto* out = new OGRGeometryCollection;  // NOLINT
  OGRGeometryPtr ret(out, [](OGRGeometry* g) { OGRGeometryFactory::destroyGeometry(g); });

  std::shared_ptr<OGRFeature> feature;
  std::size_t geometries = 0;
  std::size_t dropped = 0;
  std::string error;

  if (theSR == nullptr)
  {
    // layer->GetSpatialRef()->SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    assign_layer_spatial_reference(*out, *layer);

    layer->ResetReading();
    while ((feature = next_feature(*layer)))
    {
      Fmi::check_cancelled();

      // owned by feature
      OGRGeometry* geometry = feature->GetGeometryRef();
      if (geometry != nullptr)
        add_geometry(*out, geometry->clone(), geometries, dropped, error);
    }
  }
  else
  {
    std::unique_ptr<SpatialReference> source;
    if (layer->GetSpatialRef() == nullptr)
      source.reset(new SpatialReference("WGS84"));
    else
      source.reset(new SpatialReference(*layer->GetSpatialRef()));

    CoordinateTransformation transformation(*source, *theSR);
    std::shared_ptr<OGRSpatialReference> tmp(theSR->get()->Clone(),
                                             [](OGRSpatialReference* sr) { sr->Release(); });
    out->assignSpatialReference(tmp.get());

    // Build the projector once. The default-segmentation overload of
    // transformGeometry would otherwise construct a new GeometryProjector for
    // every feature, which is dominated by PROJ's CRS-equivalence search
    // (~44 % of total CPU on a 17k-feature read of gshhg.gshhs_h_l1).
    GeometryProjector projector(source->get(), theSR->get());
    configure_projector(projector);

    layer->ResetReading();
    while ((feature = next_feature(*layer)))
    {
      // Reprojecting a feature may take long (clipping and cutting large polygons)
      Fmi::check_cancelled();

      const auto* defn = feature->GetDefnRef();
      int fieldIndex = defn->GetFieldIndex("iso_a2");
      bool hasfield = (fieldIndex >= 0 && feature->IsFieldSetAndNotNull(fieldIndex));
      std::string name;
      if (hasfield)
        name = feature->GetFieldAsString(fieldIndex);

      // owned by feature
      OGRGeometry* geometry = feature->GetGeometryRef();
      if (geometry != nullptr)
        add_geometry(*out,
                     transformation.transformGeometry(*geometry, projector),
                     geometries,
                     dropped,
                     error);
    }
  }

  checkReadErrors(theName);
  checkDroppedGeometries(theName, geometries, dropped, error);

  return ret;
}

namespace
{
// ----------------------------------------------------------------------
/*!
 * \brief Add the value of a set field as an attribute
 */
// ----------------------------------------------------------------------

void add_field_attribute(OGRFeature& feature,
                         int iField,
                         const OGRFieldDefn* poFieldDefn,
                         const std::string& fieldname,
                         Feature& item)
{
  const auto ftype = poFieldDefn->GetType();

  switch (ftype)
  {
    case OFTInteger:
      item.attributes.insert(make_pair(fieldname, feature.GetFieldAsInteger(iField)));
      break;
    case OFTInteger64:
      item.attributes.insert(
          make_pair(fieldname, static_cast<std::int64_t>(feature.GetFieldAsInteger64(iField))));
      break;
    case OFTReal:
    {
      item.attributes.insert(make_pair(fieldname, feature.GetFieldAsDouble(iField)));
      break;
    }
    case OFTString:
      item.attributes.insert(make_pair(fieldname, feature.GetFieldAsString(iField)));
      break;
    case OFTDateTime:
    {
      int year = 0;
      int month = 0;
      int day = 0;
      int hour = 0;
      int min = 0;
      int sec = 0;
      int tzFlag = 0;
      feature.GetFieldAsDateTime(iField, &year, &month, &day, &hour, &min, &sec, &tzFlag);
      Fmi::DateTime timestamp(Fmi::Date(year, month, day), Fmi::TimeDuration(hour, min, sec));

      item.attributes.insert(make_pair(fieldname, timestamp));
      break;
    }
    default:
      break;
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Add the wanted fields as attributes, unset and NULL fields as empty strings
 */
// ----------------------------------------------------------------------

void add_attributes(OGRFeature& feature,
                    OGRFeatureDefn& poFDefn,
                    const std::set<std::string>& theFieldNames,
                    Feature& item)
{
  int iField = 0;
  for (iField = 0; iField < poFDefn.GetFieldCount(); iField++)
  {
    OGRFieldDefn* poFieldDefn = poFDefn.GetFieldDefn(iField);
    std::string fieldname(poFieldDefn->GetNameRef());

    if (theFieldNames.find(fieldname) == theFieldNames.end())
      continue;
    // A database NULL is a set field, but its value is not usable
    if (!feature.IsFieldSetAndNotNull(iField))
    {
      item.attributes.insert(make_pair(fieldname, ""));
      continue;
    }

    add_field_attribute(feature, iField, poFieldDefn, fieldname, item);
  }
}
}  // namespace

// ----------------------------------------------------------------------
/*!
 * \brief Fetch a shape from the database along with associated attributes
 *
 * \param theSR nullptr, if original SR in database is desired
 * \param theName "schema.table"
 * \param theFieldNames names of the fields to be fetched
 * \return Features return value contains geometries and related attributes
 */
// ----------------------------------------------------------------------

Features read(const Fmi::SpatialReference* theSR,
              const GDALDataPtr& theConnection,
              const std::string& theName,
              const std::set<std::string>& theFieldNames,
              const std::optional<std::string>& theWhereClause)
{
  // Get time column in UTC time
  theConnection->ExecuteSQL("SET TIME ZONE UTC", nullptr, nullptr);

  Features ret;

  // Fetch the layer, which is owned by the data source
  CPLErrorReset();
  OGRLayer* layer = theConnection->GetLayerByName(theName.c_str());
  if (layer == nullptr)
    throw std::runtime_error("Failed to read '" + theName + "' from the database" +
                             Fmi::gdalErrorSuffix());

  // Establish the filter

  set_attribute_filter(*layer, theWhereClause, theName);

  // Establish coordinate transformation

  std::unique_ptr<CoordinateTransformation> transformation;
  std::unique_ptr<SpatialReference> source;

  if (theSR != nullptr)
  {
    if (layer->GetSpatialRef() == nullptr)
      source.reset(new SpatialReference("WGS84"));
    else
      source.reset(new SpatialReference(*layer->GetSpatialRef()));
    transformation.reset(new CoordinateTransformation(*source, *theSR));
  }

  // Build the projector once outside the loop. See note in the other read() overload.
  std::unique_ptr<GeometryProjector> projector;
  if (transformation != nullptr)
  {
    projector.reset(new GeometryProjector(source->get(), theSR->get()));
    configure_projector(*projector);
  }

  std::shared_ptr<OGRFeature> feature;
  std::size_t geometries = 0;
  std::size_t dropped = 0;
  std::string error;

  layer->ResetReading();
  while ((feature = next_feature(*layer)))
  {
    Fmi::check_cancelled();

    FeaturePtr ret_item(new Feature);
    // owned by feature
    OGRGeometry* geometry = feature->GetGeometryRef();
    if (geometry != nullptr)
    {
      set_feature_geometry(*ret_item, *geometry, transformation.get(), projector.get(), theSR);

      if (ret_item->geom)
        ++geometries;
      else
        noteDroppedGeometry(dropped, error);
    }
    else
    {
      ret_item->geom = nullptr;
    }

    // add attribute fields
    add_attributes(*feature, *layer->GetLayerDefn(), theFieldNames, *ret_item);
    ret.push_back(ret_item);
  }

  checkReadErrors(theName);
  checkDroppedGeometries(theName, geometries, dropped, error);

  return ret;
}
}  // namespace PostGIS
}  // namespace Fmi

#endif
