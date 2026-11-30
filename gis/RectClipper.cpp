#include "RectClipper.h"
#include "Box.h"
#include "GeometryBuilder.h"
#include "OGR.h"
#include <macgyver/Exception.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <list>
#include <memory>
#include <ogr_geometry.h>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{

// ----------------------------------------------------------------------
/*!
 * \brief Build a ring out of the bbox
 */
// ----------------------------------------------------------------------

OGRLinearRing* make_exterior(const Fmi::Box& theBox, double max_length = 0)
{
  try
  {
    auto* ring = new OGRLinearRing;
    ring->addPoint(theBox.xmin(), theBox.ymin());
    ring->addPoint(theBox.xmax(), theBox.ymin());
    ring->addPoint(theBox.xmax(), theBox.ymax());
    ring->addPoint(theBox.xmin(), theBox.ymax());
    ring->addPoint(theBox.xmin(), theBox.ymin());
    if (max_length > 0)
      ring->segmentize(max_length);
    return ring;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Build a hole out of the bbox
 */
// ----------------------------------------------------------------------

OGRLinearRing* make_hole(const Fmi::Box& theBox, double max_length = 0)
{
  try
  {
    auto* ring = new OGRLinearRing;
    ring->addPoint(theBox.xmin(), theBox.ymin());
    ring->addPoint(theBox.xmin(), theBox.ymax());
    ring->addPoint(theBox.xmax(), theBox.ymax());
    ring->addPoint(theBox.xmax(), theBox.ymin());
    ring->addPoint(theBox.xmin(), theBox.ymin());
    if (max_length > 0)
      ring->segmentize(max_length);
    return ring;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Direction of travel along the box edges when connecting lines into rings
 */
// ----------------------------------------------------------------------

bool walk_clockwise(bool keep_inside, bool exterior)
{
  if (keep_inside)
    return !exterior;  // clipping: holes CW, exteriors CCW
  return true;         // cutting: always CW (for both exteriors and holes)
}

// ----------------------------------------------------------------------
/*!
 * \brief Test whether a closed ring is complete, or touches the box at a single point
 *
 * The intersection points of a sliver just outside the box may coincide, and a closed ring
 * may then be formed without travelling along the box edges. When clipping, a ring oriented
 * like the direction of travel is complete, while one oriented against it is a part of a hole
 * touching the box. When cutting, an exterior ring (oriented against the clockwise travel) is
 * complete, while a hole touching the box must be merged with the hole formed by the box. In
 * both cases the box must then be walked around the ring.
 */
// ----------------------------------------------------------------------

bool orientation_complete(const OGRLinearRing& ring, bool cw, bool keep_inside)
{
  return (Fmi::OGR::isClockwise(ring) == cw) == keep_inside;
}

// ----------------------------------------------------------------------
/*!
 * \brief Test whether appending a line would close a ring which is not complete
 *
 * See orientation_complete. The box must then be walked around the ring first.
 */
// ----------------------------------------------------------------------

bool closes_wrong_way(const OGRLineString& line,
                      const OGRLineString& next,
                      bool cw,
                      bool keep_inside)
{
  const int n1 = line.getNumPoints();
  const int n2 = next.getNumPoints();
  if (n1 == 0 || n2 == 0 || next.getX(n2 - 1) != line.getX(0) || next.getY(n2 - 1) != line.getY(0))
    return false;

  OGRLinearRing ring;
  ring.addSubLineString(&line);
  ring.addSubLineString(&next, 1);
  if (ring.getNumPoints() < 4)
    return false;
  return !orientation_complete(ring, cw, keep_inside);
}

// ----------------------------------------------------------------------
/*!
 * \brief The next box corner in the direction of travel
 */
// ----------------------------------------------------------------------

void next_corner(double x1, double y1, bool cw, double& x2, double& y2, const Fmi::Box& box)
{
  if (cw)
  {
    if (y1 == box.ymin() && x1 > box.xmin())
      x2 = box.xmin(), y2 = box.ymin();
    else if (x1 == box.xmin() && y1 < box.ymax())
      x2 = box.xmin(), y2 = box.ymax();
    else if (y1 == box.ymax() && x1 < box.xmax())
      x2 = box.xmax(), y2 = box.ymax();
    else
      x2 = box.xmax(), y2 = box.ymin();
  }
  else
  {
    if (y1 == box.ymin() && x1 < box.xmax())
      x2 = box.xmax(), y2 = box.ymin();
    else if (x1 == box.xmin() && y1 > box.ymin())
      x2 = box.xmin(), y2 = box.ymin();
    else if (y1 == box.ymax() && x1 > box.xmin())
      x2 = box.xmin(), y2 = box.ymax();
    else
      x2 = box.xmax(), y2 = box.ymax();
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Add a line closed by reconnecting as an exterior or interior ring
 *
 * A collapsed sliver with less than 4 points has no area and is discarded.
 */
// ----------------------------------------------------------------------

void add_closed_line(const OGRLineString& line, Fmi::RectClipper& clipper, bool exterior)
{
  if (line.getNumPoints() < 4)
    return;

  auto* ring = new OGRLinearRing;
  ring->addSubLineString(&line, 0, -1);

  if (exterior)
    clipper.addExterior(ring);
  else
    clipper.addInterior(ring);
}

// ----------------------------------------------------------------------
/*!
 * \brief Exact coordinates as a hash table key
 */
// ----------------------------------------------------------------------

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

// A few lines are searched fastest by looking at all of them, the indexes pay off for more
const std::size_t max_scanned_lines = 32;

using Lines = std::vector<OGRLineString*>;

// Remove the used lines from the list, the remaining ones stay in the original order.
// The list must still be in the state from which the vector was created.
void remove_used_lines(std::list<OGRLineString*>& lines, const Lines& all)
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
 * \brief Reconnect disjointed parts
 *
 * When we clip a LinearRing we may get multiple linestrings.
 * Often the first and last ones can be reconnected to simplify
 * output.
 *
 * Sample clip with a rectangle 0,0 --> 10,10 without reconnecting:
 *
 *   Input:   POLYGON ((5 10,0 0,10 0,5 10))
 *   Output:  MULTILINESTRING ((5 10,0 0),(10 0,5 10))
 *   Desired: LINESTRING (10 0,5 10,0 0)
 *
 * Each line in turn is extended with the lines which start from its end point. The
 * candidates are found using a hash table of the start points instead of comparing all
 * lines with each other. The order in which the lines are tried is the order of the list,
 * continuing forward from the line joined last.
 */
// ----------------------------------------------------------------------

void reconnectLines(std::list<OGRLineString*>& lines,
                    Fmi::RectClipper& clipper,
                    bool exterior,
                    bool keep_inside)
{
  // Nothing to reconnect if there aren't at least two lines
  if (lines.size() < 2)
    return;

  // The lines in the original order, a line joined to another one or closed is set to null
  Lines all(lines.begin(), lines.end());

  try
  {
    const bool cw = walk_clockwise(keep_inside, exterior);

    // Lines starting from each point in the original order
    const bool scan = (all.size() <= max_scanned_lines);
    std::unordered_map<PointKey, std::vector<std::size_t>, PointKeyHash> starts;
    if (!scan)
      for (std::size_t i = 0; i < all.size(); i++)
        if (all[i]->getNumPoints() > 0)
          starts[PointKey{all[i]->getX(0), all[i]->getY(0)}].push_back(i);

    // The first line at or after the given position which can be joined to the end of the line.
    // Joining lines into a closed ring which touches the box at a single point and is not
    // complete would for example turn a part of a hole into a separate exterior. Such lines
    // must be connected along the box edges instead.
    auto find_joinable = [&all, &starts, scan, cw, keep_inside](std::size_t i1, std::size_t first)
    {
      const auto& line1 = *all[i1];
      const int n1 = line1.getNumPoints();
      const double x = line1.getX(n1 - 1);
      const double y = line1.getY(n1 - 1);

      auto joinable = [&all, &line1, i1, cw, keep_inside](std::size_t i2)
      {
        return i2 != i1 && all[i2] != nullptr &&
               !closes_wrong_way(line1, *all[i2], cw, keep_inside);
      };

      if (scan)
      {
        for (std::size_t i2 = first; i2 < all.size(); i2++)
          if (all[i2] != nullptr && all[i2]->getNumPoints() > 0 && all[i2]->getX(0) == x &&
              all[i2]->getY(0) == y && joinable(i2))
            return i2;
        return npos;
      }

      const auto pos = starts.find(PointKey{x, y});
      if (pos == starts.end())
        return npos;
      for (auto i2 : pos->second)
        if (i2 >= first && joinable(i2))
          return i2;
      return npos;
    };

    for (std::size_t i1 = 0; i1 < all.size(); i1++)
    {
      auto* line1 = all[i1];
      if (line1 == nullptr || line1->getNumPoints() == 0)  // safety check
        continue;

      std::size_t first = 0;
      while (true)
      {
        const auto i2 = find_joinable(i1, first);
        if (i2 == npos)
          break;

        auto* line2 = all[i2];
        line1->addSubLineString(line2, 1, line2->getNumPoints() - 1);
        delete line2;
        all[i2] = nullptr;
        first = i2 + 1;

        // The merge may have closed a linearring if the intersections
        // have collapsed to a single point. This can happen if there is
        // a tiny sliver polygon just outside the rectangle, and the
        // intersection coordinates will be identical.

        if (line1->get_IsClosed())
        {
          add_closed_line(*line1, clipper, exterior);
          delete line1;
          all[i1] = nullptr;
          break;
        }
      }
    }
    remove_used_lines(lines, all);
  }
  catch (...)
  {
    remove_used_lines(lines, all);
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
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
  RemainingLines(const std::list<OGRLineString*>& lines, const Fmi::Box& box)
      : itsBox(box), itsLines(lines.begin(), lines.end())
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
    if (y == itsBox.ymin())
      update(itsLower, x);
    if (y == itsBox.ymax())
      update(itsTop, x);
    if (x == itsBox.xmin())
      update(itsLeft, y);
    if (x == itsBox.xmax())
      update(itsRight, y);
  }

  // The same searches on a vertical line which is not the right edge of the box. This happens
  // only if the end of the ring is not on the box at all, and then all lines must be studied.
  std::size_t scan_down(double x1, double y1, double& y2) const;
  std::size_t scan_up(double x1, double y1, double& y2) const;

  const Fmi::Box& itsBox;
  Lines itsLines;  // null when connected to a ring
  std::size_t itsFront = 0;
  EdgeStarts itsLower;  // start points on each box edge
  EdgeStarts itsLeft;
  EdgeStarts itsTop;
  EdgeStarts itsRight;
};

std::size_t RemainingLines::scan_down(double x1, double y1, double& y2) const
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

std::size_t RemainingLines::scan_up(double x1, double y1, double& y2) const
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

std::size_t RemainingLines::search_cw(
    const OGRLinearRing& ring, double x1, double y1, double& x2, double& y2)
{
  try
  {
    const double x0 = ring.getX(0);
    const double y0 = ring.getY(0);

    if (y1 == itsBox.ymin() && x1 > itsBox.xmin())
    {
      // On lower edge going left
      x2 = (y0 == y1 && x0 < x1 ? x0 : itsBox.xmin());
      return itsLower.find_max(x2, false, x1, true, Ties::First, x2);
    }
    if (x1 == itsBox.xmin() && y1 < itsBox.ymax())
    {
      // On left edge going up
      y2 = (x0 == x1 && y0 > y1 ? y0 : itsBox.ymax());
      return itsLeft.find_min(y1, false, y2, true, Ties::Last, y2);
    }
    if (y1 == itsBox.ymax() && x1 < itsBox.xmax())
    {
      // On top edge going right
      x2 = (y0 == y1 && x0 > x1 ? x0 : itsBox.xmax());
      return itsTop.find_min(x1, true, x2, true, Ties::Last, x2);
    }

    // On right edge going down
    y2 = (x0 == x1 && y0 < y1 ? y0 : itsBox.ymin());
    if (x1 == itsBox.xmax())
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

std::size_t RemainingLines::search_ccw(
    const OGRLinearRing& ring, double x1, double y1, double& x2, double& y2)
{
  try
  {
    const double x0 = ring.getX(0);
    const double y0 = ring.getY(0);

    if (y1 == itsBox.ymin() && x1 < itsBox.xmax())
    {
      // On lower edge going right
      x2 = (y0 == y1 && x0 > x1 ? x0 : itsBox.xmax());
      return itsLower.find_min(x1, true, x2, false, Ties::First, x2);
    }
    if (x1 == itsBox.xmin() && y1 > itsBox.ymin())
    {
      // On left edge going down
      y2 = (x0 == x1 && y0 < y1 ? y0 : itsBox.ymin());
      return itsLeft.find_max(y2, true, y1, false, Ties::Last, y2);
    }
    if (y1 == itsBox.ymax() && x1 > itsBox.xmin())
    {
      // On top edge going left
      x2 = (y0 == y1 && x0 < x1 ? x0 : itsBox.xmin());
      return itsTop.find_max(x2, true, x1, true, Ties::Last, x2);
    }

    // On right edge going up
    y2 = (x0 == x1 && y0 > y1 ? y0 : itsBox.ymax());
    if (x1 == itsBox.xmax())
      return itsRight.find_min(y1, true, y2, true, Ties::Last, y2);
    return scan_up(x1, y1, y2);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Test whether a ring being built along the box edges is complete
 *
 * See orientation_complete. Otherwise the ring is continued around the box instead of being
 * closed at the touching point.
 */
// ----------------------------------------------------------------------

bool is_complete(const OGRLinearRing& ring, bool cw, bool keep_inside)
{
  if (!ring.get_IsClosed())
    return false;
  if (ring.getNumPoints() < 4)
    return true;
  return orientation_complete(ring, cw, keep_inside);
}

// ----------------------------------------------------------------------
/*!
 * \brief Reconnect lines into polygons along box edges
 */
// ----------------------------------------------------------------------

void connectLines(std::list<OGRLinearRing*>& theRings,
                  std::list<OGRLineString*>& theLines,
                  const Fmi::Box& theBox,
                  double /*max_length*/,
                  bool keep_inside,
                  bool exterior)
{
  if (theLines.empty())
    return;

  RemainingLines remaining(theLines, theBox);

  try
  {
    const bool cw = walk_clockwise(keep_inside, exterior);

    std::unique_ptr<OGRLinearRing> ring;
    int cornerSteps = 0;

    while (true)
    {
      if (!ring)
      {
        const auto first = remaining.front();
        if (first == npos)
          break;

        ring.reset(new OGRLinearRing);
        std::unique_ptr<OGRLineString> line(remaining.release(first));
        ring->addSubLineString(line.get());
        cornerSteps = 0;

        // A line may already be closed if the intersection points of a sliver just outside
        // the box coincide
        if (is_complete(*ring, cw, keep_inside))
        {
          Fmi::OGR::normalize(*ring);
          theRings.push_back(ring.release());
          continue;
        }
      }

      int nr = ring->getNumPoints();
      double x1 = ring->getX(nr - 1);
      double y1 = ring->getY(nr - 1);
      double x2 = x1;
      double y2 = y1;

      auto best = (cw ? remaining.search_cw(*ring, x1, y1, x2, y2)
                      : remaining.search_ccw(*ring, x1, y1, x2, y2));

      if (best != npos && x1 == remaining.line(best).getX(0) &&
          y1 == remaining.line(best).getY(0) &&
          closes_wrong_way(*ring, remaining.line(best), cw, keep_inside))
      {
        // Walk around the box first
        next_corner(x1, y1, cw, x2, y2, theBox);
        best = npos;
      }

      if (best != npos)
      {
        cornerSteps = 0;
        std::unique_ptr<OGRLineString> line(remaining.release(best));
        if (x1 != line->getX(0) || y1 != line->getY(0))
          ring->addSubLineString(line.get());
        else
          ring->addSubLineString(line.get(), 1);
      }
      else
      {
        ++cornerSteps;
        if (cornerSteps > 5)
          throw Fmi::Exception(BCP, "Stuck, discarding ring");

        ring->addPoint(x2, y2);
      }

      if (ring->get_IsClosed())
      {
        Fmi::OGR::normalize(*ring);
        theRings.push_back(ring.release());
        cornerSteps = 0;
      }
    }
    theLines.clear();
  }
  catch (...)
  {
    remove_used_lines(theLines, remaining.lines());
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Test whether a clipped line has no extent or encloses no area
 *
 * A line which leaves the box and returns to the same point, because the intersection
 * points of a sliver just outside the box coincide, is a closed line with less than four
 * distinct points. It has no area, and keeping it would prevent the box from being added.
 * Only polygons discard such parts, lines keep them since they have a length.
 */
// ----------------------------------------------------------------------

bool degenerate(const OGRLineString& line)
{
  const int n = line.getNumPoints();
  if (n < 2)
    return true;
  if (line.getX(0) != line.getX(n - 1) || line.getY(0) != line.getY(n - 1))
    return false;

  // Count the points ignoring consecutive duplicates
  int count = 1;
  for (int i = 1; i < n && count < 4; i++)
    if (line.getX(i) != line.getX(i - 1) || line.getY(i) != line.getY(i - 1))
      ++count;
  return count < 4;
}

// Remove the degenerate lines of a polygon being built
void remove_degenerate(std::list<OGRLineString*>& lines)
{
  for (auto it = lines.begin(); it != lines.end();)
  {
    if (degenerate(**it))
    {
      delete *it;
      it = lines.erase(it);
    }
    else
      ++it;
  }
}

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

}  // namespace

// ----------------------------------------------------------------------
/*!
 * \brief Destructor must delete all objects left behind in case of throw
 *
 * Normally build succeeds and clears the containers
 */
// ----------------------------------------------------------------------

Fmi::RectClipper::~RectClipper()
{
  try
  {
    for (auto* ptr : itsExteriorRings)
      delete ptr;
    for (auto* ptr : itsInteriorRings)
      delete ptr;
    for (auto* ptr : itsExteriorLines)
      delete ptr;
    for (auto* ptr : itsInteriorLines)
      delete ptr;
    for (auto* ptr : itsPolygons)
      delete ptr;
  }
  catch (...)
  {
    Fmi::Exception exception(BCP, "Destructor failed", nullptr);
    exception.printError();
  }
}

void Fmi::RectClipper::reconnect()
{
  try
  {
    reconnectLines(itsExteriorLines, *this, /*exterior=*/true, itsKeepInsideFlag);
    reconnectLines(itsInteriorLines, *this, /*exterior=*/false, itsKeepInsideFlag);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Export parts to another container
 */
// ----------------------------------------------------------------------

void Fmi::RectClipper::release(GeometryBuilder& theBuilder)
{
  try
  {
    for (auto* ptr : itsPolygons)
      theBuilder.add(ptr);
    for (auto* ptr : itsExteriorLines)
      theBuilder.add(ptr);

    clear();
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Clear the parts having transferred ownership elsewhere
 */
// ----------------------------------------------------------------------

void Fmi::RectClipper::clear()
{
  try
  {
    itsExteriorRings.clear();
    itsExteriorLines.clear();
    itsInteriorRings.clear();
    itsInteriorLines.clear();
    itsPolygons.clear();
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Test if there are no parts at all
 */
// ----------------------------------------------------------------------

bool Fmi::RectClipper::empty() const
{
  try
  {
    return itsExteriorRings.empty() && itsExteriorLines.empty() && itsInteriorRings.empty() &&
           itsInteriorLines.empty();
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Add box to the result
 */
// ----------------------------------------------------------------------

void Fmi::RectClipper::addBox()
{
  try
  {
    itsAddBoxFlag = true;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Add intermediate OGR Polygon
 */
// ----------------------------------------------------------------------

void Fmi::RectClipper::addExterior(OGRLinearRing* theRing)
{
  try
  {
    OGR::normalize(*theRing);
    if (Fmi::OGR::isClockwise(*theRing))
      theRing->reversePoints();
    itsExteriorRings.push_back(theRing);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Add intermediate OGR LineString
 */
// ----------------------------------------------------------------------

void Fmi::RectClipper::addExterior(OGRLineString* theLine)
{
  try
  {
    // We may have just touched the exterior at a single point
    if (theLine->getNumPoints() < 2)
      delete theLine;
    else
      itsExteriorLines.push_back(theLine);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Add intermediate OGR Polygon
 */
// ----------------------------------------------------------------------

void Fmi::RectClipper::addInterior(OGRLinearRing* theRing)
{
  try
  {
    OGR::normalize(*theRing);
    if (!Fmi::OGR::isClockwise(*theRing))
      theRing->reversePoints();
    itsInteriorRings.push_back(theRing);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Add intermediate OGR LineString
 */
// ----------------------------------------------------------------------

void Fmi::RectClipper::addInterior(OGRLineString* theLine)
{
  try
  {
    itsInteriorLines.push_back(theLine);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Build polygons from parts left by clipping one
 *
 * 1. Build exterior ring(s) from lines
 * 2. Attach polygons as holes to the exterior ring(s)
 *
 * Building new exterior:
 * 1. Pick first linestring as the beginning of a ring (until there are none left)
 * 2. Proceed outputting the bbox edges in clockwise orientation (clipping, ccw for cutting)
 *    until the ring itself or another linestring is encountered.
 * 3. If the ring became closed by joining the bbox edges, output it and restart at step 1.
 * 4. Attach the new linestring to the ring and jump back to step 2.
 */
// ----------------------------------------------------------------------

void Fmi::RectClipper::reconnectWithBox(double theMaximumSegmentLength)
{
  try
  {
    // Collapsed slivers have no area
    remove_degenerate(itsExteriorLines);
    remove_degenerate(itsInteriorLines);

    // Make exterior box if necessary

    if (itsKeepInsideFlag && itsAddBoxFlag && itsExteriorLines.empty())
    {
      auto* ring = make_exterior(itsBox, theMaximumSegmentLength);
      itsExteriorRings.push_back(ring);
    }

    // Make hole if necessary

    if (!itsKeepInsideFlag && itsAddBoxFlag && itsInteriorLines.empty())
    {
      auto* ring = make_hole(itsBox, theMaximumSegmentLength);
      itsInteriorRings.push_back(ring);
    }

    // Reconnect lines into polygons (exterior or hole)
    // Since clipped holes always become part of the exterior, and cut
    // holes are either part of the interior unless the exterior is also clipped,
    // if we have both lines they must by definition all belong to the exterior.

    if (!itsExteriorLines.empty() && !itsInteriorLines.empty())
    {
      std::move(
          itsInteriorLines.begin(), itsInteriorLines.end(), std::back_inserter(itsExteriorLines));
      itsInteriorLines.clear();
    }

    connectLines(itsExteriorRings,
                 itsExteriorLines,
                 itsBox,
                 theMaximumSegmentLength,
                 itsKeepInsideFlag,
                 /*exterior=*/true);
    connectLines(itsInteriorRings,
                 itsInteriorLines,
                 itsBox,
                 theMaximumSegmentLength,
                 itsKeepInsideFlag,
                 /*exterior=*/false);

    // Build polygons starting from the built exterior rings.
    // Skip degenerate rings with fewer than 4 points — these arise when jump detection
    // produces a tiny stub linestring that reconnectLines closes into a 2–3 point ring.
    // Such rings have zero area and cause allPolygonRingsClosed checks to fail.
    for (auto* exterior : itsExteriorRings)
    {
      if (exterior->getNumPoints() < 4)
      {
        delete exterior;
        continue;
      }
      auto* poly = new OGRPolygon;
      poly->addRingDirectly(exterior);
      itsPolygons.push_back(poly);
    }
    itsExteriorRings.clear();

    // Then assign the holes to them

    assign_holes(itsPolygons, itsInteriorRings);

    // Merge all unjoinable lines to one list of lines

    std::move(
        itsInteriorLines.begin(), itsInteriorLines.end(), std::back_inserter(itsExteriorLines));

    itsInteriorRings.clear();
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Build results without connecting with the box
 */
// ----------------------------------------------------------------------

void Fmi::RectClipper::reconnectWithoutBox()
{
  try
  {
    // std::cerr << "Reconnecting without bbox\n";

    // Make exterior box if necessary

    if (itsKeepInsideFlag && itsAddBoxFlag && itsExteriorLines.empty())
    {
      auto* ring = make_exterior(itsBox);
      itsExteriorRings.push_back(ring);
    }

    // Make hole if necessary

    if (!itsKeepInsideFlag && itsAddBoxFlag && !itsInteriorLines.empty())
    {
      auto* ring = make_hole(itsBox);
      itsInteriorRings.push_back(ring);
    }

    // Build polygons starting from the built exterior rings
    for (auto* exterior : itsExteriorRings)
    {
      auto* poly = new OGRPolygon;
      poly->addRingDirectly(exterior);
      itsPolygons.push_back(poly);
    }
    itsExteriorRings.clear();

    // Then assign the holes to them

    assign_holes(itsPolygons, itsInteriorRings);

    // Merge all unjoinable lines to one list of lines

    std::move(
        itsInteriorLines.begin(), itsInteriorLines.end(), std::back_inserter(itsExteriorLines));

    itsInteriorRings.clear();
    itsInteriorLines.clear();
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}
