// ======================================================================
/*!
 * \brief Amalgamate nearby polygons using constrained Delaunay triangulation
 *
 * Merges nearby small polygons into larger ones (e.g. archipelago islands)
 * by triangulating the gaps between them and accepting gap triangles with
 * short enough edges.
 */
// ======================================================================

#pragma once

#include "Types.h"
#include <cstddef>
#include <vector>

class OGRSpatialReference;

namespace Fmi
{

class GeometryAmalgamator
{
 public:
  // The unit of the length and area limits. Coordinate means the units of the coordinate
  // system of the geometries (metres in most projected systems, degrees in geographic ones),
  // for areas their square. Metre and Degree limits are converted to the coordinate units of
  // the geometries when applied, a degree being 111.195 km (one degree of latitude on the
  // mean Earth radius) and for areas a square degree that squared.
  enum class Unit
  {
    Coordinate,
    Metre,
    Degree
  };

  void lengthLimit(double limit, Unit unit = Unit::Coordinate)
  {
    m_lengthLimit = limit;
    m_lengthUnit = unit;
  }
  void areaLimit(double limit, Unit unit = Unit::Coordinate)
  {
    m_areaLimit = limit;
    m_areaUnit = unit;
  }

  // The limits in the coordinate units of the given spatial reference. Throws if a
  // Metre or Degree limit is given and the spatial reference is null.
  double lengthLimit(const OGRSpatialReference* crs) const;
  double areaLimit(const OGRSpatialReference* crs) const;

  // Optional speedup hint: any cluster whose total geographic area (km^2) is
  // below this threshold is skipped before triangulation. The cluster's total
  // area is an upper bound on the merged-polygon area it could ever produce,
  // so a cluster smaller than the downstream km^2 minarea filter cannot
  // possibly contribute anything that survives that filter — we can drop the
  // whole cluster up front. Set this to the value of the downstream km^2
  // minarea filter (e.g. WMS Map.minarea). Default 0 disables the filter.
  void minTotalArea(double km2) { m_minTotalArea = km2; }

  // Optional speedup: polygons whose individual geographic area (km^2) is
  // at or above this threshold are excluded from the constrained Delaunay
  // triangulation entirely and emitted unchanged to the output. The intent
  // is "the mainland" — a few huge polygons that dominate the input vertex
  // count but cannot benefit from amalgamation (their merged outline with a
  // tiny neighbour is essentially identical to themselves). On a typical
  // dense archipelago dataset just three or four polygons can hold the
  // majority of all vertices, and removing them shrinks the CDT input
  // dramatically. Default 0 disables this filter.
  void mainlandArea(double km2) { m_mainlandArea = km2; }

  // Optional: instead of emitting bypassed mainland polygons unchanged, run
  // each through the constrained Delaunay triangulation by itself. The
  // single-polygon CDT pass closes concavities (small bays / inlets) whose
  // gap triangles all have edges shorter than lengthLimit, producing a
  // visibly more solid coastline. Pays the per-mainland CDT cost; cheaper
  // than putting the mainland into the global cluster CDT because there's
  // no clustering or neighbour search, but still much heavier than the
  // unchanged-bypass path. Has no effect unless mainlandArea() is set.
  void mainlandAmalgamate(bool flag) { m_mainlandAmalgamate = flag; }

  std::size_t hash_value() const;
  void apply(std::vector<OGRGeometryPtr>& geoms) const;

 private:
  double m_lengthLimit = 0;  // max gap triangle edge length (m_lengthUnit)
  double m_areaLimit = 0;    // min polygon area to keep (m_areaUnit squared)
  Unit m_lengthUnit = Unit::Coordinate;
  Unit m_areaUnit = Unit::Coordinate;
  double m_minTotalArea = 0;          // optional pre-CDT cluster total-area filter (km^2)
  double m_mainlandArea = 0;          // optional pre-CDT mainland-bypass threshold (km^2)
  bool m_mainlandAmalgamate = false;  // run isolated CDT on bypassed mainland
};

}  // namespace Fmi
