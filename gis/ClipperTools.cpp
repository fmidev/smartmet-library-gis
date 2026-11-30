#include "ClipperTools.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <ogr_geometry.h>
#include <utility>
#include <vector>

namespace Fmi
{
namespace ClipperTools
{
namespace
{
// ----------------------------------------------------------------------
/*!
 * \brief Point in ring and point on ring tests for one ring and many points
 *
 * OGRLinearRing::isPointInRing counts how many edges a ray from the point crosses, and
 * OGRLinearRing::isPointOnRingBoundary looks for an edge the point is on. Both have to study
 * all the edges for each point. Here the edges are first divided into horizontal bands, and
 * only the edges in the band of the point are studied: an edge can be crossed by the ray only
 * if the point is within the y-range of the edge, and contain the point only if the point is
 * within the y-range extended by the rounding errors.
 *
 * The results must be identical to those of GDAL, also for points on the ring. The tests for
 * each edge are those of GDAL, but GDAL may have been compiled to use fused multiply-adds,
 * which changes the rounding of the cross products. Hence an edge for which the sign of a
 * cross product is not certain is not decided here: GDAL then tests the point. This happens
 * only for points on an edge or within rounding errors of it, except that a point exactly at
 * a vertex is on the ring in GDAL however the products are rounded.
 *
 * Building the index costs about as much as a few plain tests, hence the first tests are
 * done without it.
 */
// ----------------------------------------------------------------------

class RingIndex
{
 public:
  explicit RingIndex(const OGRLinearRing* ring) : itsRing(ring) {}

  // Same as isPointInRing without the envelope test
  bool contains(double x, double y)
  {
    if (itsRing == nullptr)
      return false;

    if (++itsCount <= plain_tests || itsRing->getNumPoints() < min_points)
      return plain_contains(x, y);

    if (itsStarts.empty())
      build();

    // Horizontal edges are never crossed, and a ring with less than 4 points is not a ring
    if (itsRing->getNumPoints() < 4 || !(y >= itsYmin && y < itsYmax))
      return false;

    const auto b = band(y);
    int crossings = 0;
    for (auto k = itsStarts[b]; k < itsStarts[b + 1]; k++)
    {
      const int i = itsEdges[k];
      const double x1 = itsRing->getX(i) - x;
      const double y1 = itsRing->getY(i) - y;
      const double x2 = itsRing->getX(i - 1) - x;
      const double y2 = itsRing->getY(i - 1) - y;
      if (((y1 > 0) && (y2 <= 0)) || ((y2 > 0) && (y1 <= 0)))
      {
        const double p1 = x1 * y2;
        const double p2 = x2 * y1;
        const double det = p1 - p2;
        if (uncertain(p1, p2, det))
          return plain_contains(x, y);
        const double intersection = det / (y2 - y1);
        if (intersection == 0)
          return plain_contains(x, y);  // underflow
        if (0.0 < intersection)
          crossings++;
      }
    }
    return (crossings % 2) != 0;
  }

  // Same as isPointOnRingBoundary without the envelope test
  bool on_boundary(double x, double y)
  {
    if (itsRing == nullptr)
      return false;

    if (++itsCount <= plain_tests || itsRing->getNumPoints() < min_points)
      return plain_on_boundary(x, y);

    if (itsStarts.empty())
      build();

    if (itsRing->getNumPoints() < 4 || !(y >= itsYminExtended && y <= itsYmaxExtended))
      return false;

    const auto b = band(y);
    for (auto k = itsStarts[b]; k < itsStarts[b + 1]; k++)
    {
      const int i = itsEdges[k];
      const double dx1 = x - itsRing->getX(i);
      const double dy1 = y - itsRing->getY(i);
      const double dx2 = x - itsRing->getX(i - 1);
      const double dy2 = y - itsRing->getY(i - 1);

      // An edge of zero length is skipped by GDAL
      if (dx1 == dx2 && dy1 == dy2)
        continue;

      // At a vertex both cross products are zero, and so is the projection or it equals the
      // squared length of the edge
      if ((dx1 == 0 && dy1 == 0) || (dx2 == 0 && dy2 == 0))
        return true;

      const double p1 = dx1 * dy2;
      const double p2 = dx2 * dy1;
      if (uncertain(p1, p2, p1 - p2))
        return plain_on_boundary(x, y);
    }
    return false;
  }

 private:
  static const int min_points = 32;  // smaller rings are always tested without the index
  static const int plain_tests = 8;  // number of tests before the index is built

  bool plain_contains(double x, double y) const
  {
    OGRPoint point(x, y);
    return itsRing->isPointInRing(&point, 0) != 0;
  }

  bool plain_on_boundary(double x, double y) const
  {
    OGRPoint point(x, y);
    return itsRing->isPointOnRingBoundary(&point, 0) != 0;
  }

  // The sign of the difference of the products, also when computed with fused multiply-adds,
  // may differ from that of the given difference, or it may be zero
  static bool uncertain(double p1, double p2, double difference)
  {
    const double bound = 8 * std::numeric_limits<double>::epsilon() * (std::abs(p1) + std::abs(p2));
    return !(std::abs(difference) > bound + 1e-290);
  }

  // The y-range of an edge may contain a point on the edge only within rounding errors
  static double margin(double x1, double y1, double x2, double y2)
  {
    const double size = std::max({std::abs(x1), std::abs(y1), std::abs(x2), std::abs(y2)}) +
                        std::abs(x2 - x1) + std::abs(y2 - y1);
    return 8 * std::numeric_limits<double>::epsilon() * size + 1e-290;
  }

  std::size_t band(double y) const
  {
    if (itsBands == 1)
      return 0;  // also when there are coordinates which are not finite
    const double t = (y - itsYmin) * itsScale;
    if (!(t > 0))
      return 0;
    if (!(t < static_cast<double>(itsBands)))
      return itsBands - 1;
    return std::min(static_cast<std::size_t>(t), itsBands - 1);
  }

  // The y-range of an edge extended by the rounding errors
  std::pair<double, double> yrange(int i) const
  {
    const double xa = itsRing->getX(i - 1);
    const double ya = itsRing->getY(i - 1);
    const double xb = itsRing->getX(i);
    const double yb = itsRing->getY(i);
    const double m = margin(xa, ya, xb, yb);
    return {std::min(ya, yb) - m, std::max(ya, yb) + m};
  }

  // The number of band entries the edges would need
  std::size_t count_entries() const
  {
    std::size_t count = 0;
    const int n = itsRing->getNumPoints();
    for (int i = 1; i < n; i++)
    {
      const auto range = yrange(i);
      count += band(range.second) - band(range.first) + 1;
    }
    return count;
  }

  void set_bands(std::size_t bands)
  {
    itsBands = bands;
    itsScale = (itsYmax > itsYmin ? static_cast<double>(bands) / (itsYmax - itsYmin) : 0.0);
    if (!std::isfinite(itsScale))
      itsScale = 0.0;  // everything into the first band
  }

  void build()
  {
    const int n = itsRing->getNumPoints();

    itsYmin = std::numeric_limits<double>::infinity();
    itsYmax = -itsYmin;
    itsYminExtended = itsYmin;
    itsYmaxExtended = itsYmax;
    bool finite = true;
    for (int i = 0; i < n; i++)
    {
      const double y = itsRing->getY(i);
      finite = finite && std::isfinite(y);
      itsYmin = std::min(itsYmin, y);
      itsYmax = std::max(itsYmax, y);
    }
    for (int i = 1; i < n; i++)
    {
      const auto range = yrange(i);
      itsYminExtended = std::min(itsYminExtended, range.first);
      itsYmaxExtended = std::max(itsYmaxExtended, range.second);
    }
    if (!finite)
    {
      // Study all the edges for all the points
      itsYminExtended = -std::numeric_limits<double>::infinity();
      itsYmaxExtended = std::numeric_limits<double>::infinity();
    }

    // Long edges belong to many bands. Use fewer bands if the index would otherwise become
    // large, for example the teeth of a comb all cover the same bands.
    set_bands(finite ? std::max(1, n / 4) : 1);
    while (itsBands > 1 && count_entries() > 8UL * n)
      set_bands(itsBands / 2);

    // Count the edges in each band and then place them. Horizontal edges are never crossed
    // by the ray, but a point may be on them.
    itsStarts.assign(itsBands + 1, 0);
    auto for_each_entry = [this, n](const std::function<void(std::size_t, int)>& func)
    {
      for (int i = 1; i < n; i++)
      {
        if (itsBands == 1)
          func(0, i);  // also when there are coordinates which are not finite
        else
        {
          const auto range = yrange(i);
          for (auto b = band(range.first); b <= band(range.second); b++)
            func(b, i);
        }
      }
    };

    for_each_entry([this](std::size_t b, int /* i */) { ++itsStarts[b + 1]; });
    for (std::size_t b = 0; b < itsBands; b++)
      itsStarts[b + 1] += itsStarts[b];

    itsEdges.resize(itsStarts[itsBands]);
    auto next = itsStarts;
    for_each_entry([this, &next](std::size_t b, int i) { itsEdges[next[b]++] = i; });
  }

  const OGRLinearRing* itsRing;
  int itsCount = 0;  // number of tests done
  double itsYmin = 0;
  double itsYmax = 0;
  double itsYminExtended = 0;  // the y-range of the edges extended by the rounding errors
  double itsYmaxExtended = 0;
  double itsScale = 0;
  std::size_t itsBands = 1;
  std::vector<std::size_t> itsStarts;  // first edge of each band in itsEdges
  std::vector<int> itsEdges;           // end point indices of the edges
};

// ----------------------------------------------------------------------
/*!
 * \brief Find the polygons whose exterior may contain a point
 *
 * A point cannot be inside a ring if its x-coordinate is outside the range of the ring. The
 * x-axis is divided into strips, and each strip lists the polygons whose exterior overlaps it
 * in the original order. Hence a point is tested only against a few polygons even when a
 * polygon has been cut into a large number of parts.
 */
// ----------------------------------------------------------------------

class PolygonStrips
{
 public:
  // The exterior rings of the polygons, which may be null
  explicit PolygonStrips(const std::vector<const OGRLinearRing*>& exteriors)
  {
    const auto n = exteriors.size();

    // All polygons are candidates when there are only a few
    if (n > max_scanned_polygons)
    {
      itsRanges.reserve(n);
      for (const auto* exterior : exteriors)
      {
        OGREnvelope env;  // empty by default: min is +inf, max is -inf
        if (exterior != nullptr)
          exterior->getEnvelope(&env);
        itsRanges.emplace_back(env.MinX, env.MaxX);
        if (env.MinX <= env.MaxX)
        {
          itsXmin = std::min(itsXmin, env.MinX);
          itsXmax = std::max(itsXmax, env.MaxX);
        }
      }
      // Use fewer strips if wide polygons would make the lists long
      set_strips(std::isfinite(itsXmin) && std::isfinite(itsXmax) ? n : 1);
      while (itsStrips > 1 && count_entries() > 8 * n)
        set_strips(itsStrips / 2);
    }

    if (itsStrips == 1)
    {
      itsRanges.clear();
      itsStarts = {0, n};
      itsPolygons.resize(n);
      for (std::size_t i = 0; i < n; i++)
        itsPolygons[i] = i;
      return;
    }

    // Count the polygons in each strip and then place them
    itsStarts.assign(itsStrips + 1, 0);
    for (const auto& range : itsRanges)
      if (range.first <= range.second)
        for (auto s = strip(range.first); s <= strip(range.second); s++)
          ++itsStarts[s + 1];
    for (std::size_t s = 0; s < itsStrips; s++)
      itsStarts[s + 1] += itsStarts[s];

    itsPolygons.resize(itsStarts[itsStrips]);
    auto next = itsStarts;
    for (std::size_t i = 0; i < n; i++)
      if (itsRanges[i].first <= itsRanges[i].second)
        for (auto s = strip(itsRanges[i].first); s <= strip(itsRanges[i].second); s++)
          itsPolygons[next[s]++] = i;
  }

  // Call the function for the candidate polygons in the original order until it returns true
  template <typename Function>
  bool find(double x, Function&& func) const
  {
    std::size_t s = 0;
    if (itsStrips > 1)
    {
      if (!(x >= itsXmin && x <= itsXmax))
        return false;
      s = strip(x);
    }
    for (auto k = itsStarts[s]; k < itsStarts[s + 1]; k++)
    {
      const auto i = itsPolygons[k];
      if (!itsRanges.empty() && (x < itsRanges[i].first || x > itsRanges[i].second))
        continue;
      if (func(i))
        return true;
    }
    return false;
  }

 private:
  static const std::size_t max_scanned_polygons = 8;

  std::size_t strip(double x) const
  {
    const auto s = static_cast<std::size_t>((x - itsXmin) * itsScale);
    return std::min(s, itsStrips - 1);
  }

  void set_strips(std::size_t strips)
  {
    itsStrips = strips;
    itsScale = (itsXmax > itsXmin ? static_cast<double>(strips) / (itsXmax - itsXmin) : 0.0);
    if (!std::isfinite(itsScale))
      itsScale = 0.0;
  }

  std::size_t count_entries() const
  {
    std::size_t count = 0;
    for (const auto& range : itsRanges)
      if (range.first <= range.second)
        count += strip(range.second) - strip(range.first) + 1;
    return count;
  }

  double itsXmin = std::numeric_limits<double>::infinity();
  double itsXmax = -std::numeric_limits<double>::infinity();
  double itsScale = 0;
  std::size_t itsStrips = 1;
  std::vector<std::pair<double, double>> itsRanges;  // x-range of each exterior, if needed
  // first polygon of each strip, and the polygon numbers strip by strip
  std::vector<std::size_t> itsStarts;
  std::vector<std::size_t> itsPolygons;
};

}  // namespace

// ----------------------------------------------------------------------
/*!
 * \brief Assign holes to the first polygon whose exterior contains the first point of the hole
 *
 * The polygons take ownership of the holes. A hole inside no polygon is discarded.
 */
// ----------------------------------------------------------------------

void assign_holes(std::list<OGRPolygon*>& polygons, std::list<OGRLinearRing*>& holes)
{
  if (holes.empty())
    return;

  if (polygons.size() == 1)
  {
    for (auto* hole : holes)
      polygons.front()->addRingDirectly(hole);
  }
  else
  {
    const std::vector<OGRPolygon*> polys(polygons.begin(), polygons.end());

    std::vector<RingIndex> exteriors;
    std::vector<const OGRLinearRing*> rings;
    exteriors.reserve(polys.size());
    rings.reserve(polys.size());
    for (auto* poly : polys)
    {
      exteriors.emplace_back(poly->getExteriorRing());
      rings.push_back(poly->getExteriorRing());
    }

    const PolygonStrips strips(rings);

    for (auto* hole : holes)
    {
      const double x = hole->getX(0);
      const double y = hole->getY(0);
      const bool assigned = strips.find(x,
                                        [&polys, &exteriors, hole, x, y](std::size_t i)
                                        {
                                          if (!exteriors[i].contains(x, y))
                                            return false;
                                          polys[i]->addRingDirectly(hole);
                                          return true;
                                        });
      if (!assigned)
        delete hole;  // no enclosing polygon found — discard
    }
  }
  holes.clear();
}

// ----------------------------------------------------------------------
/*!
 * \brief Assign holes which may touch the exteriors to the polygons
 *
 * A hole is inside an exterior if the envelope of the exterior contains the envelope of the
 * hole, and the first vertex of the hole which is not on the exterior is inside it. A hole
 * whose vertices are all on the exterior is not inside it. The candidate polygons are found
 * by the x-coordinate of the hole and the points are tested with an index of the edges of the
 * exterior, hence the cost does not grow with the product of the numbers of holes, polygons
 * and vertices. The result is the same as testing all the polygons in order with
 * OGRLinearRing::isPointOnRingBoundary and OGRLinearRing::isPointInRing.
 */
// ----------------------------------------------------------------------

void assign_touching_holes(std::vector<std::unique_ptr<OGRPolygon>>& polygons,
                           std::vector<std::unique_ptr<OGRLinearRing>>& holes)
{
  if (polygons.empty() || holes.empty())
    return;

  if (polygons.size() == 1)
  {
    for (auto& hole : holes)
      polygons.front()->addRingDirectly(hole.release());
    holes.clear();
    return;
  }

  std::vector<RingIndex> indexes;
  std::vector<const OGRLinearRing*> rings;
  std::vector<OGREnvelope> envelopes(polygons.size());
  indexes.reserve(polygons.size());
  rings.reserve(polygons.size());
  for (std::size_t i = 0; i < polygons.size(); i++)
  {
    const auto* exterior = polygons[i]->getExteriorRing();
    indexes.emplace_back(exterior);
    rings.push_back(exterior);
    exterior->getEnvelope(&envelopes[i]);
  }

  const PolygonStrips strips(rings);

  for (auto& hole : holes)
  {
    OGREnvelope env;
    hole->getEnvelope(&env);

    const auto inside = [&](std::size_t i)
    {
      if (!envelopes[i].Contains(env))
        return false;
      auto& index = indexes[i];
      for (int j = 0, n = hole->getNumPoints(); j < n; j++)
      {
        const double x = hole->getX(j);
        const double y = hole->getY(j);
        if (!index.on_boundary(x, y))
          return index.contains(x, y);
      }
      return false;
    };

    strips.find(env.MinX,
                [&](std::size_t i)
                {
                  if (!inside(i))
                    return false;
                  polygons[i]->addRingDirectly(hole.release());
                  return true;
                });
  }
  holes.clear();  // the holes inside no polygon are deleted
}

}  // namespace ClipperTools
}  // namespace Fmi
