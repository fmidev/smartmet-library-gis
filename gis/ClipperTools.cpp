#include "ClipperTools.h"
#include <algorithm>
#include <cmath>
#include <limits>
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
 * \brief Point in ring tests for one ring and many points
 *
 * OGRLinearRing::isPointInRing counts how many edges a ray from the point crosses, and has
 * to study all the edges for each point. Here the edges are first divided into horizontal
 * bands, and only the edges in the band of the point are studied. The test for each edge is
 * a copy of the one in GDAL so that the results are identical, also for points on the ring.
 *
 * Building the index costs about as much as a few plain tests, hence the first tests are
 * done without it.
 */
// ----------------------------------------------------------------------

class RingIndex
{
 public:
  explicit RingIndex(const OGRLinearRing* ring) : itsRing(ring) {}

  bool contains(double x, double y)
  {
    if (itsRing == nullptr)
      return false;

    if (++itsCount <= plain_tests || itsRing->getNumPoints() < min_points)
    {
      OGRPoint point(x, y);
      return itsRing->isPointInRing(&point, 0) != 0;
    }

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
        const double intersection = (x1 * y2 - x2 * y1) / (y2 - y1);
        if (0.0 < intersection)
          crossings++;
      }
    }
    return (crossings % 2) != 0;
  }

 private:
  static const int min_points = 32;  // smaller rings are always tested without the index
  static const int plain_tests = 8;  // number of tests before the index is built

  std::size_t band(double y) const
  {
    const auto b = static_cast<std::size_t>((y - itsYmin) * itsScale);
    return std::min(b, itsBands - 1);
  }

  // The number of band entries the edges would need
  std::size_t count_entries() const
  {
    std::size_t count = 0;
    const int n = itsRing->getNumPoints();
    for (int i = 1; i < n; i++)
    {
      const double ya = itsRing->getY(i - 1);
      const double yb = itsRing->getY(i);
      if (ya != yb)
        count += band(std::max(ya, yb)) - band(std::min(ya, yb)) + 1;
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
    bool finite = true;
    for (int i = 0; i < n; i++)
    {
      const double y = itsRing->getY(i);
      finite = finite && std::isfinite(y);
      itsYmin = std::min(itsYmin, y);
      itsYmax = std::max(itsYmax, y);
    }

    // Long edges belong to many bands. Use fewer bands if the index would otherwise become
    // large, for example the teeth of a comb all cover the same bands.
    set_bands(finite ? std::max(1, n / 4) : 1);
    while (itsBands > 1 && count_entries() > 8UL * n)
      set_bands(itsBands / 2);

    // Count the edges in each band and then place them
    itsStarts.assign(itsBands + 1, 0);
    auto for_each_entry = [this, n](const std::function<void(std::size_t, int)>& func)
    {
      for (int i = 1; i < n; i++)
      {
        const double ya = itsRing->getY(i - 1);
        const double yb = itsRing->getY(i);
        if (ya == yb)
          continue;
        if (itsBands == 1)
          func(0, i);  // also when there are coordinates which are not finite
        else
          for (auto b = band(std::min(ya, yb)); b <= band(std::max(ya, yb)); b++)
            func(b, i);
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
  explicit PolygonStrips(const std::list<OGRPolygon*>& polygons)
  {
    const auto n = polygons.size();

    // All polygons are candidates when there are only a few
    if (n > max_scanned_polygons)
    {
      itsRanges.reserve(n);
      for (const auto* poly : polygons)
      {
        OGREnvelope env;  // empty by default: min is +inf, max is -inf
        if (poly->getExteriorRing() != nullptr)
          poly->getExteriorRing()->getEnvelope(&env);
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
    exteriors.reserve(polys.size());
    for (auto* poly : polys)
      exteriors.emplace_back(poly->getExteriorRing());

    const PolygonStrips strips(polygons);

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

}  // namespace ClipperTools
}  // namespace Fmi
