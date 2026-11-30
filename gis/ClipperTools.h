// ======================================================================
/*!
 * \brief Tools shared by the clippers which reconnect the parts of clipped polygons
 *
 * For internal use by RectClipper and ShapeClipper.
 */
// ======================================================================

#pragma once

#include <macgyver/Exception.h>
#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <limits>
#include <list>
#include <ogr_geometry.h>
#include <set>
#include <utility>
#include <vector>

namespace Fmi
{
namespace ClipperTools
{
// A few lines are searched fastest by looking at all of them, indexes pay off for more
const std::size_t max_scanned_lines = 32;

// Exact coordinates as a hash table key
struct PointKey
{
  double x = 0;
  double y = 0;
  bool operator==(const PointKey& other) const { return x == other.x && y == other.y; }
};

struct PointKeyHash
{
  std::size_t operator()(const PointKey& p) const
  {
    // Adding zero makes negative zero hash like zero, since they are equal
    const std::size_t h1 = std::hash<double>()(p.x + 0.0);
    const std::size_t h2 = std::hash<double>()(p.y + 0.0);
    return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
  }
};

const std::size_t npos = std::numeric_limits<std::size_t>::max();

using Lines = std::vector<OGRLineString*>;

// Remove the used lines from the list, the remaining ones stay in the original order.
// The list must still be in the state from which the vector was created.
inline void remove_used_lines(std::list<OGRLineString*>& lines, const Lines& all)
{
  auto it = lines.begin();
  for (const auto* line : all)
  {
    if (line == nullptr)
      it = lines.erase(it);
    else
      ++it;
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Start points of lines on one box edge
 *
 * Each point is stored as the position along the edge and the original position of the line.
 * The points are kept sorted if there are many lines, otherwise all of them are studied in
 * each search.
 *
 * Several lines may start from the same point if slivers have collapsed. The original search
 * went through the lines in list order with comparisons which made either the first or the
 * last such line win depending on the edge and the direction of travel. That behaviour is
 * preserved exactly, since it has been tuned with a large number of tests.
 */
// ----------------------------------------------------------------------

class EdgeStarts
{
 public:
  enum class Ties
  {
    First,  // the first line in the original order wins
    Last    // the last line in the original order wins
  };

  void sorted(bool flag) { itsSorted = flag; }

  void insert(double pos, std::size_t i)
  {
    if (itsSorted)
      itsTree.insert({pos, i});
    else
      itsList.emplace_back(pos, i);
  }

  void erase(double pos, std::size_t i)
  {
    if (itsSorted)
      itsTree.erase({pos, i});
    else
    {
      const auto it = std::find(itsList.begin(), itsList.end(), Entry{pos, i});
      if (it != itsList.end())
      {
        *it = itsList.back();
        itsList.pop_back();
      }
    }
  }

  // The line with the largest position in the range, or npos
  std::size_t find_max(
      double lo, bool lo_inclusive, double hi, bool hi_inclusive, Ties ties, double& pos) const
  {
    auto in_range = [lo, lo_inclusive, hi, hi_inclusive](double value)
    {
      return (lo_inclusive ? value >= lo : value > lo) && (hi_inclusive ? value <= hi : value < hi);
    };

    if (!itsSorted)
    {
      const Entry* best = nullptr;
      for (const auto& entry : itsList)
        if (in_range(entry.first) &&
            (best == nullptr || entry.first > best->first ||
             (entry.first == best->first && wins(entry.second, best->second, ties))))
          best = &entry;
      if (best == nullptr)
        return npos;
      pos = best->first;
      return best->second;
    }

    auto it = (hi_inclusive ? itsTree.upper_bound({hi, npos}) : itsTree.lower_bound({hi, 0}));
    if (it == itsTree.begin())
      return npos;
    --it;
    const double best = it->first;
    if (!in_range(best))
      return npos;
    if (ties == Ties::First)
      it = itsTree.lower_bound({best, 0});
    pos = best;
    return it->second;
  }

  // The line with the smallest position in the range, or npos
  std::size_t find_min(
      double lo, bool lo_inclusive, double hi, bool hi_inclusive, Ties ties, double& pos) const
  {
    auto in_range = [lo, lo_inclusive, hi, hi_inclusive](double value)
    {
      return (lo_inclusive ? value >= lo : value > lo) && (hi_inclusive ? value <= hi : value < hi);
    };

    if (!itsSorted)
    {
      const Entry* best = nullptr;
      for (const auto& entry : itsList)
        if (in_range(entry.first) &&
            (best == nullptr || entry.first < best->first ||
             (entry.first == best->first && wins(entry.second, best->second, ties))))
          best = &entry;
      if (best == nullptr)
        return npos;
      pos = best->first;
      return best->second;
    }

    auto it = (lo_inclusive ? itsTree.lower_bound({lo, 0}) : itsTree.upper_bound({lo, npos}));
    if (it == itsTree.end())
      return npos;
    const double best = it->first;
    if (!in_range(best))
      return npos;
    if (ties == Ties::Last)
      it = std::prev(itsTree.upper_bound({best, npos}));
    pos = best;
    return it->second;
  }

 private:
  using Entry = std::pair<double, std::size_t>;

  static bool wins(std::size_t i, std::size_t best, Ties ties)
  {
    return (ties == Ties::First ? i < best : i > best);
  }

  bool itsSorted = false;
  std::vector<Entry> itsList;  // used when not sorted
  std::set<Entry> itsTree;     // used when sorted
};

// ----------------------------------------------------------------------
/*!
 * \brief Lines not yet connected into rings, indexed by their start points on the box edges
 *
 * When a ring is being built along the box edges, the next line to be connected is the one
 * whose start point is met first on the current edge.
 */
// ----------------------------------------------------------------------

class RemainingLines
{
 public:
  RemainingLines(
      const std::list<OGRLineString*>& lines, double xmin, double ymin, double xmax, double ymax)
      : itsXmin(xmin),
        itsYmin(ymin),
        itsXmax(xmax),
        itsYmax(ymax),
        itsLines(lines.begin(), lines.end())
  {
    const bool sorted = (itsLines.size() > max_scanned_lines);
    itsLower.sorted(sorted);
    itsLeft.sorted(sorted);
    itsTop.sorted(sorted);
    itsRight.sorted(sorted);
    for (std::size_t i = 0; i < itsLines.size(); i++)
      if (itsLines[i]->getNumPoints() > 0)
        update_edges(i, /*insert=*/true);
  }

  const Lines& lines() const { return itsLines; }

  // The first remaining line in the original order
  std::size_t front()
  {
    while (itsFront < itsLines.size() && itsLines[itsFront] == nullptr)
      ++itsFront;
    return (itsFront < itsLines.size() ? itsFront : npos);
  }

  // Take ownership of a line
  OGRLineString* release(std::size_t i)
  {
    auto* line = itsLines[i];
    if (line->getNumPoints() > 0)
      update_edges(i, /*insert=*/false);
    itsLines[i] = nullptr;
    return line;
  }

  const OGRLineString& line(std::size_t i) const { return *itsLines[i]; }

  std::size_t search_cw(const OGRLinearRing& ring, double x1, double y1, double& x2, double& y2);
  std::size_t search_ccw(const OGRLinearRing& ring, double x1, double y1, double& x2, double& y2);

 private:
  using Ties = EdgeStarts::Ties;

  void update_edges(std::size_t i, bool insert)
  {
    const double x = itsLines[i]->getX(0);
    const double y = itsLines[i]->getY(0);
    auto update = [i, insert](EdgeStarts& starts, double pos)
    {
      if (insert)
        starts.insert(pos, i);
      else
        starts.erase(pos, i);
    };
    if (y == itsYmin)
      update(itsLower, x);
    if (y == itsYmax)
      update(itsTop, x);
    if (x == itsXmin)
      update(itsLeft, y);
    if (x == itsXmax)
      update(itsRight, y);
  }

  // The same searches on a vertical line which is not the right edge of the box. This happens
  // only if the end of the ring is not on the box at all, and then all lines must be studied.
  std::size_t scan_down(double x1, double y1, double& y2) const;
  std::size_t scan_up(double x1, double y1, double& y2) const;

  double itsXmin;
  double itsYmin;
  double itsXmax;
  double itsYmax;
  Lines itsLines;  // null when connected to a ring
  std::size_t itsFront = 0;
  EdgeStarts itsLower;  // start points on each box edge
  EdgeStarts itsLeft;
  EdgeStarts itsTop;
  EdgeStarts itsRight;
};

inline std::size_t RemainingLines::scan_down(double x1, double y1, double& y2) const
{
  auto best = npos;
  for (std::size_t i = 0; i < itsLines.size(); i++)
  {
    if (itsLines[i] == nullptr)
      continue;
    const double x = itsLines[i]->getX(0);
    const double y = itsLines[i]->getY(0);
    if (x == x1 && y <= y1 && y >= y2)
    {
      y2 = y;
      best = i;
    }
  }
  return best;
}

inline std::size_t RemainingLines::scan_up(double x1, double y1, double& y2) const
{
  auto best = npos;
  for (std::size_t i = 0; i < itsLines.size(); i++)
  {
    if (itsLines[i] == nullptr)
      continue;
    const double x = itsLines[i]->getX(0);
    const double y = itsLines[i]->getY(0);
    if (x == x1 && y >= y1 && y <= y2)
    {
      y2 = y;
      best = i;
    }
  }
  return best;
}

// ----------------------------------------------------------------------
/*!
 * \brief Search for matching line segment clockwise (cutting)
 *
 * The worst we can do on each edge is to reach the next corner, closing the ring might be
 * better, and a line starting before either of those is the best.
 */
// ----------------------------------------------------------------------

inline std::size_t RemainingLines::search_cw(
    const OGRLinearRing& ring, double x1, double y1, double& x2, double& y2)
{
  try
  {
    const double x0 = ring.getX(0);
    const double y0 = ring.getY(0);

    if (y1 == itsYmin && x1 > itsXmin)
    {
      // On lower edge going left
      x2 = (y0 == y1 && x0 < x1 ? x0 : itsXmin);
      return itsLower.find_max(x2, false, x1, true, Ties::First, x2);
    }
    if (x1 == itsXmin && y1 < itsYmax)
    {
      // On left edge going up
      y2 = (x0 == x1 && y0 > y1 ? y0 : itsYmax);
      return itsLeft.find_min(y1, false, y2, true, Ties::Last, y2);
    }
    if (y1 == itsYmax && x1 < itsXmax)
    {
      // On top edge going right
      x2 = (y0 == y1 && x0 > x1 ? x0 : itsXmax);
      return itsTop.find_min(x1, true, x2, true, Ties::Last, x2);
    }

    // On right edge going down
    y2 = (x0 == x1 && y0 < y1 ? y0 : itsYmin);
    if (x1 == itsXmax)
      return itsRight.find_max(y2, true, y1, true, Ties::Last, y2);
    return scan_down(x1, y1, y2);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Search for matching line segment counter-clockwise (clipping)
 */
// ----------------------------------------------------------------------

inline std::size_t RemainingLines::search_ccw(
    const OGRLinearRing& ring, double x1, double y1, double& x2, double& y2)
{
  try
  {
    const double x0 = ring.getX(0);
    const double y0 = ring.getY(0);

    if (y1 == itsYmin && x1 < itsXmax)
    {
      // On lower edge going right
      x2 = (y0 == y1 && x0 > x1 ? x0 : itsXmax);
      return itsLower.find_min(x1, true, x2, false, Ties::First, x2);
    }
    if (x1 == itsXmin && y1 > itsYmin)
    {
      // On left edge going down
      y2 = (x0 == x1 && y0 < y1 ? y0 : itsYmin);
      return itsLeft.find_max(y2, true, y1, false, Ties::Last, y2);
    }
    if (y1 == itsYmax && x1 > itsXmin)
    {
      // On top edge going left
      x2 = (y0 == y1 && x0 < x1 ? x0 : itsXmin);
      return itsTop.find_max(x2, true, x1, true, Ties::Last, x2);
    }

    // On right edge going up
    y2 = (x0 == x1 && y0 > y1 ? y0 : itsYmax);
    if (x1 == itsXmax)
      return itsRight.find_min(y1, true, y2, true, Ties::Last, y2);
    return scan_up(x1, y1, y2);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// Assign holes to the first polygon whose exterior contains the first point of the hole.
// The polygons take ownership of the holes. A hole inside no polygon is deleted.
// The list of holes is cleared.
void assign_holes(std::list<OGRPolygon*>& polygons, std::list<OGRLinearRing*>& holes);

}  // namespace ClipperTools
}  // namespace Fmi
