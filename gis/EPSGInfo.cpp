#ifdef UNIX

#include "EPSGInfo.h"
#include "CoordinateTransformation.h"
#include "SpatialReference.h"
#include <fmt/format.h>
#include <macgyver/Cache.h>
#include <macgyver/Exception.h>
#include <macgyver/StringConversion.h>
#include <proj/io.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <sqlite3.h>
#include <vector>

namespace Fmi
{
namespace EPSGInfo
{
namespace
{
// Internal caches
const int default_cache_size = 1000;
using EPSGCache = Cache::Cache<int, EPSG>;
EPSGCache g_epsg_cache(default_cache_size);

using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

Statement prepare(sqlite3* db, const std::string& sql)
{
  sqlite3_stmt* stmt = nullptr;
  if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
    throw Fmi::Exception(BCP, "Failed to prepare a query to the PROJ database")
        .addParameter("Error", sqlite3_errmsg(db));
  return {stmt, &sqlite3_finalize};
}

// Advance to the next row, returns false when there are no more rows
bool next_row(sqlite3* db, const Statement& stmt)
{
  const int rc = sqlite3_step(stmt.get());
  if (rc == SQLITE_ROW)
    return true;
  if (rc == SQLITE_DONE)
    return false;
  throw Fmi::Exception(BCP, "Failed to query the PROJ database")
      .addParameter("Error", sqlite3_errmsg(db));
}

// NULL is returned as an empty string
std::string column_text(const Statement& stmt, int column)
{
  const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt.get(), column));
  return (text != nullptr ? text : "");
}

// Calculating the area in degrees is not really accurate, but this is good enough for SmartMet
double area(const BBox& bbox)
{
  return (bbox.east - bbox.west) * (bbox.north - bbox.south);
}

// The bounds of the area of use in native coordinates: the envelope of the edges of the area.
// The corners alone do not span the area. In a polar system the south west and the north east
// corner of the area -180...180, 60...90 are a point of the 60th parallel and the pole itself,
// and in a conic or a transverse projection the edges bulge beyond the corners.
BBox projected_bounds(const BBox& bbox, int code)
{
  const int steps = 1000;  // along each edge

  std::vector<double> x;
  std::vector<double> y;
  x.reserve(4 * (steps + 1));
  y.reserve(4 * (steps + 1));

  for (int i = 0; i <= steps; i++)
  {
    // The corners exactly
    const double lon = (i == steps ? bbox.east : bbox.west + i * (bbox.east - bbox.west) / steps);
    const double lat =
        (i == steps ? bbox.north : bbox.south + i * (bbox.north - bbox.south) / steps);

    x.push_back(lon);
    y.push_back(bbox.south);
    x.push_back(lon);
    y.push_back(bbox.north);
    x.push_back(bbox.west);
    y.push_back(lat);
    x.push_back(bbox.east);
    y.push_back(lat);
  }

  CoordinateTransformation transformation("WGS84", code);
  transformation.transform(x, y);

  // The points which cannot be projected are skipped
  BBox bounds;
  bool first = true;
  for (std::size_t i = 0; i < x.size(); i++)
  {
    if (!std::isfinite(x[i]) || !std::isfinite(y[i]))
      continue;

    if (first)
    {
      bounds = BBox(x[i], x[i], y[i], y[i]);
      first = false;
    }
    else
    {
      bounds.west = std::min(bounds.west, x[i]);
      bounds.east = std::max(bounds.east, x[i]);
      bounds.south = std::min(bounds.south, y[i]);
      bounds.north = std::max(bounds.north, y[i]);
    }
  }
  return bounds;
}

}  // namespace

// Is the EPSG code valid?
bool isValid(int code)
{
  return !!getInfo(code);
}

// Get all EPSG information
std::optional<EPSG> getInfo(int code)
{
  // Get EPSG information from the cache, getting the information from PROJ first if necessary
  const auto& obj = g_epsg_cache.find(code);
  if (obj)
    return obj;

  auto db_context = NS_PROJ::io::DatabaseContext::create().as_nullable();
  auto* projdb = reinterpret_cast<sqlite3*>(db_context->getSqliteHandle());

  // At least these tables have commonly needed extent information
  const std::vector<std::string> tables = {"projected_crs", "geodetic_crs"};
  std::optional<EPSG> ret;

  for (const auto& object_table_name : tables)
  {
    std::string sql = fmt::format(
        "select usage.object_code, "
        "extent.west_lon, extent.east_lon, extent.south_lat, extent.north_lat, "
        "{1}.name, scope.scope, {1}.deprecated "
        "from {1},extent,scope,usage "
        "where extent.code=usage.extent_code "
        "and scope.code=usage.scope_code "
        "and {1}.code=usage.object_code "
        "and usage.object_auth_name='EPSG' "
        "and usage.object_table_name='{1}' "
        "and {1}.auth_name='EPSG' "
        "and scope.auth_name='EPSG' "
        "and extent.auth_name='EPSG' "
        "and usage.object_code='{0}'",
        code,
        object_table_name);

    bool geodetic = (object_table_name == "geodetic_crs");

    const auto stmt = prepare(projdb, sql);

    // Look for the largest valid area
    while (next_row(projdb, stmt))
    {
      EPSG epsg;
      epsg.number = Fmi::stoi(column_text(stmt, 0));
      epsg.bbox.west = sqlite3_column_double(stmt.get(), 1);
      epsg.bbox.east = sqlite3_column_double(stmt.get(), 2);
      epsg.bbox.south = sqlite3_column_double(stmt.get(), 3);
      epsg.bbox.north = sqlite3_column_double(stmt.get(), 4);
      epsg.name = column_text(stmt, 5);
      epsg.scope = column_text(stmt, 6);
      epsg.deprecated = (sqlite3_column_int(stmt.get(), 7) != 0);
      epsg.geodetic = geodetic;

      // If longitude_east < longitude_west, add 360.0 to logitude_east
      if (epsg.bbox.east < epsg.bbox.west)
        epsg.bbox.east += 360.0;

      if (!ret || area(epsg.bbox) > area(ret->bbox))
        ret = epsg;
    }

    if (ret)
      break;
  }

  if (!ret)
    return ret;

  // Calculate projected bounds

  ret->bounds = projected_bounds(ret->bbox, code);

  // Cache the result
  g_epsg_cache.insert(code, *ret);

  return ret;
}

// Resize the cache from the default
void setCacheSize(std::size_t newMaxSize)
{
  try
  {
    g_epsg_cache.resize(newMaxSize);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Failed to resize the EPSG cache!")
        .addParameter("Wanted size", Fmi::to_string(newMaxSize));
  }
}

Cache::CacheStats getCacheStats()
{
  return g_epsg_cache.statistics();
}

std::string to_string(const Fmi::EPSGInfo::EPSG& epsg)
{
  return fmt::format(
      "Name: {}\n"
      "Scope: {}\n"
      "Number: {}\n"
      "BBox: {},{},{},{}\n"
      "Bounds: {},{},{},{}\n",
      epsg.name,
      epsg.scope,
      epsg.number,
      epsg.bbox.west,
      epsg.bbox.south,
      epsg.bbox.east,
      epsg.bbox.north,
      epsg.bounds.west,
      epsg.bounds.south,
      epsg.bounds.east,
      epsg.bounds.north);
}

}  // namespace EPSGInfo
}  // namespace Fmi

#endif  // UNIX
