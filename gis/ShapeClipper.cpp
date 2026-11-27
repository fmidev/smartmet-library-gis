#include "ShapeClipper.h"
#include "ClipperTools.h"
#include "GeometryBuilder.h"
#include "OGR.h"
#include "Shape_circle.h"
#include "Shape_rect.h"
#include "Shape_sphere.h"
#include <boost/functional/hash.hpp>
#include <boost/math/constants/constants.hpp>
#include <macgyver/Exception.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <memory>
#include <ogr_geometry.h>
#include <set>
#include <string>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Fmi
{
namespace
{
double turn_angle(double angle1, double angle2)
{
  // max turn left > -180 and max turn right < 180
  auto turn = fmod(angle1 - angle2, 360.0);
  if (turn < -180)
    turn += 360;
  else if (turn > 180)
    turn -= 360;
  return turn;
}

using OGRLineStringList = std::list<OGRLineString *>;

// Choose the line to continue with from the lines starting from the end point of the line
std::size_t best_match(const OGRLineString &line1,
                       const std::vector<OGRLineString *> &lines,
                       const std::vector<std::size_t> &matches)
{
  try
  {
    auto pos2 = matches.front();

    if (matches.size() > 1)  // only two matches should be possible though
    {
      using boost::math::double_constants::radian;
      const auto n1 = line1.getNumPoints();
      const auto dy1 = line1.getY(n1 - 1) - line1.getY(n1 - 2);
      const auto dx1 = line1.getX(n1 - 1) - line1.getX(n1 - 2);
      const auto angle1 = atan2(dy1, dx1) * radian;

      // Choose rightmost turn to satisfy OGC rules
      double best_turn = -999;
      for (auto p : matches)
      {
        const auto *line = lines[p];
        const auto dy = line->getY(1) - line->getY(0);
        const auto dx = line->getX(1) - line->getX(0);
        const auto angle2 = atan2(dy, dx) * radian;
        const auto turn = turn_angle(angle1, angle2);

        if (turn > best_turn)
        {
          best_turn = turn;
          pos2 = p;
        }
      }
    }

    return pos2;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

using ClipperTools::remove_used_lines;

// Code for detecting holes touching each other or the exterior shell

using Vertex = std::pair<double, double>;
using VertexCounts = std::unordered_map<Vertex, int, boost::hash<Vertex>>;

void add_vertex_counts(VertexCounts &counts, const OGRLineStringList &lines)
{
  try
  {
    for (auto *line : lines)
    {
      const auto n = line->getNumPoints();
      for (auto i = 1; i < n - 1; i++)
      {
        Vertex vertex(line->getX(i), line->getY(i));
        ++counts[vertex];
      }
    }
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

void remove_singles(VertexCounts &counts)
{
  try
  {
    VertexCounts duplicates;
    for (auto &vertex_count : counts)
      if (vertex_count.second > 1)
        duplicates.insert(vertex_count);
    std::swap(counts, duplicates);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

void removeDoubles(OGRLineString &line)
{
  try
  {
    std::vector<int> removePoints;
    int len = line.getNumPoints();
    for (int t = 1; t < len; t++)
    {
      // Compare with 5 decimals. The values must not be cast to int: large projected
      // coordinates would overflow and all points would look the same.
      if (std::trunc(100000 * line.getX(t - 1)) == std::trunc(100000 * line.getX(t)) &&
          std::trunc(100000 * line.getY(t - 1)) == std::trunc(100000 * line.getY(t)))
      // if (line.getX(t - 1) == line.getX(t) && line.getY(t - 1) == line.getY(t))
      {
        if ((t + 1) < len)
          removePoints.push_back(t - removePoints.size());
        else
          removePoints.push_back(t - 1 - removePoints.size());
      }
    }

    for (auto i : removePoints)
      line.removePoint(i);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

void removeDoubles(const std::list<OGRLineString*>& lines)
{
  try
  {
    for (const auto& line : lines)
      removeDoubles(*line);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// Find the first vertex which occurs again later in the ring, and its next occurrence.
// The last vertex is ignored since it closes the ring.
bool find_repeated_vertex(const OGRLinearRing &ring, int &first, int &second)
{
  const int n = ring.getNumPoints();

  // A few vertices are compared fastest with each other
  if (n <= 64)
  {
    for (int i = 0; i < n - 1; i++)
    {
      const double xi = ring.getX(i);
      const double yi = ring.getY(i);
      for (int j = i + 1; j < n - 1; j++)
        if (ring.getX(j) == xi && ring.getY(j) == yi)
        {
          first = i;
          second = j;
          return true;
        }
    }
    return false;
  }

  // Otherwise collect the first two occurrences of each vertex. Comparing all vertices
  // with each other would take a second for a ring of 100 000 vertices.
  using ClipperTools::PointKey;
  using ClipperTools::PointKeyHash;
  std::unordered_map<PointKey, std::pair<int, int>, PointKeyHash> occurrences;
  occurrences.reserve(n);

  bool found = false;
  for (int i = 0; i < n - 1; i++)
  {
    const auto result =
        occurrences.emplace(PointKey{ring.getX(i), ring.getY(i)}, std::make_pair(i, -1));
    auto &occurrence = result.first->second;
    if (!result.second && occurrence.second < 0)
    {
      occurrence.second = i;
      if (!found || occurrence.first < first)
      {
        found = true;
        first = occurrence.first;
        second = occurrence.second;
      }
    }
  }
  return found;
}

// Split a ring that crosses itself at a single point (figure-8) into two simple rings.
// Returns true if a split was performed and ring1/ring2 are set.
bool split_figure8(OGRLinearRing *ring, OGRLinearRing *&ring1, OGRLinearRing *&ring2)
{
  int i = 0;
  int j = 0;
  if (!find_repeated_vertex(*ring, i, j))
    return false;

  const int n = ring->getNumPoints();

  // Vertex at index i and j is the same: split here.
  // Ring 1 covers indices i..j (already closed since ring[i]=ring[j])
  ring1 = new OGRLinearRing;
  ring1->addSubLineString(ring, i, j);
  ring1->closeRings();

  // Ring 2 covers indices j..n-1, then 1..i
  // (skip index 0 since ring[0]=ring[n-1] which was already added)
  ring2 = new OGRLinearRing;
  ring2->addSubLineString(ring, j, n - 1);
  if (i > 0)
    ring2->addSubLineString(ring, 1, i);
  ring2->closeRings();

  Fmi::OGR::normalize(*ring1);
  Fmi::OGR::normalize(*ring2);
  return true;
}

void split_figure8_rings(std::list<OGRLinearRing *> &rings)
{
  std::list<OGRLinearRing *> queue(rings.begin(), rings.end());
  rings.clear();

  while (!queue.empty())
  {
    auto *ring = queue.front();
    queue.pop_front();

    OGRLinearRing *ring1 = nullptr;
    OGRLinearRing *ring2 = nullptr;
    if (split_figure8(ring, ring1, ring2))
    {
      delete ring;
      queue.push_back(ring1);
      queue.push_back(ring2);
    }
    else
    {
      rings.push_back(ring);
    }
  }
}

void split_touches(const VertexCounts &counts, OGRLineStringList &lines)
{
  // Avoid traversal if there are no touches
  if (counts.empty())
    return;

  OGRLineStringList new_lines;
  for (auto *line : lines)
  {
    const auto n = line->getNumPoints();
    int start = 0;  // where the remaining part of the line starts
    for (auto i = 1; i < n - 1; i++)
    {
      Vertex vertex(line->getX(i), line->getY(i));
      if (counts.find(vertex) != counts.end())
      {
        // Extract from the previous split point to this point
        auto *new_line = new OGRLineString;
        new_line->addSubLineString(line, start, i);
        new_lines.push_back(new_line);
        start = i;
      }
    }

    // Output the remaining line (or all of it if no split occurred)
    if (start == 0)
      new_lines.push_back(line);
    else
    {
      auto *new_line = new OGRLineString;
      new_line->addSubLineString(line, start, -1);
      delete line;
      new_lines.push_back(new_line);
    }
  }

  std::swap(lines, new_lines);
}

// ----------------------------------------------------------------------
/*!
 * \brief Connect two points along the shape edge in the given direction
 */
// ----------------------------------------------------------------------

void connect_points(const Fmi::Shape &shape,
                    OGRLinearRing &ring,
                    bool cw,
                    double x1,
                    double y1,
                    double x2,
                    double y2,
                    double theMaximumSegmentLength)
{
  if (cw)
    shape.connectPoints_cw(ring, x1, y1, x2, y2, theMaximumSegmentLength);
  else
    shape.connectPoints_ccw(ring, x1, y1, x2, y2, theMaximumSegmentLength);
}

// ----------------------------------------------------------------------
/*!
 * \brief The lines not yet connected into rings, searched by the shape itself
 *
 * The shape goes through all the remaining lines to find the next one along its edge.
 */
// ----------------------------------------------------------------------

class ListedLines
{
 public:
  using Handle = OGRLineStringList::iterator;

  ListedLines(const Fmi::Shape &shape, OGRLineStringList &lines) : itsShape(shape), itsLines(lines)
  {
  }

  // Take ownership of the first remaining line, or return null
  OGRLineString *pop_front()
  {
    if (itsLines.empty())
      return nullptr;
    auto *line = itsLines.front();
    itsLines.pop_front();
    return line;
  }

  // x2,y2 is the start point of the ring on input
  Handle search(OGRLinearRing &ring, bool cw, double x1, double y1, double &x2, double &y2)
  {
    return (cw ? itsShape.search_cw(&ring, itsLines, x1, y1, x2, y2)
               : itsShape.search_ccw(&ring, itsLines, x1, y1, x2, y2));
  }

  bool found(Handle handle) const { return handle != itsLines.end(); }
  const OGRLineString &line(Handle handle) const { return **handle; }

  // Take ownership of a line
  OGRLineString *release(Handle handle)
  {
    auto *line = *handle;
    itsLines.erase(handle);
    return line;
  }

 private:
  const Fmi::Shape &itsShape;
  OGRLineStringList &itsLines;
};

// ----------------------------------------------------------------------
/*!
 * \brief The lines not yet connected into rings for a rectangle
 *
 * The start points of the lines are kept sorted along the edges of the rectangle, hence the
 * next line is found without going through all the remaining lines. The result is the same
 * as from the searches of Shape_rect.
 */
// ----------------------------------------------------------------------

class RectangleLines
{
 public:
  using Handle = std::size_t;

  RectangleLines(const Fmi::Shape_rect &rect, const OGRLineStringList &lines)
      : itsLines(lines, rect.xmin(), rect.ymin(), rect.xmax(), rect.ymax())
  {
  }

  OGRLineString *pop_front()
  {
    const auto first = itsLines.front();
    return (first == ClipperTools::npos ? nullptr : itsLines.release(first));
  }

  Handle search(OGRLinearRing &ring, bool cw, double x1, double y1, double &x2, double &y2)
  {
    x2 = x1;
    y2 = y1;
    return (cw ? itsLines.search_cw(ring, x1, y1, x2, y2)
               : itsLines.search_ccw(ring, x1, y1, x2, y2));
  }

  bool found(Handle handle) const { return handle != ClipperTools::npos; }
  const OGRLineString &line(Handle handle) const { return itsLines.line(handle); }
  OGRLineString *release(Handle handle) { return itsLines.release(handle); }

  // All the lines in the original order, null if already used
  const ClipperTools::Lines &lines() const { return itsLines.lines(); }

 private:
  ClipperTools::RemainingLines itsLines;
};

// ----------------------------------------------------------------------
/*!
 * \brief The lines not yet connected into rings for a shape with a round edge
 *
 * The position of a point on the edge of a circle or a sphere is an angle. The next line
 * along the edge is the one whose start point has the smallest angle difference to the end
 * of the ring in the direction of travel, and the first such line in the original order if
 * there are several. The shape searches for it by calculating the difference for all the
 * remaining lines. Here the angles of the start points are kept sorted when there are many
 * lines, and the same line is found from the neighbours of the angle of the end of the ring.
 */
// ----------------------------------------------------------------------

template <typename RoundShape>
class AngleLines
{
 public:
  using Handle = std::size_t;

  AngleLines(const RoundShape &shape, const OGRLineStringList &lines)
      : itsShape(shape),
        itsLines(lines.begin(), lines.end()),
        itsAngles(lines.size(), std::numeric_limits<double>::quiet_NaN()),
        itsSorted(lines.size() > ClipperTools::max_scanned_lines)
  {
    for (std::size_t i = 0; i < itsLines.size(); i++)
    {
      // A line which does not start from the edge is never chosen, and neither is one
      // whose angle is not a number since all comparisons with it fail
      double angle = 0;
      if (itsLines[i]->getNumPoints() > 0 &&
          itsShape.edgeAngle(itsLines[i]->getX(0), itsLines[i]->getY(0), angle) &&
          !std::isnan(angle))
      {
        itsAngles[i] = angle;
        if (itsSorted)
          itsTree.insert({angle, i});
      }
    }
  }

  // Take ownership of the first remaining line, or return null
  OGRLineString *pop_front()
  {
    while (itsFront < itsLines.size() && itsLines[itsFront] == nullptr)
      ++itsFront;
    return (itsFront < itsLines.size() ? release(itsFront) : nullptr);
  }

  // x2,y2 is the start point of the ring on input
  Handle search(OGRLinearRing & /* ring */, bool cw, double x1, double y1, double &x2, double &y2)
  {
    double angle1 = 0;
    if (!itsShape.edgeAngle(x1, y1, angle1) || std::isnan(angle1))
      return ClipperTools::npos;

    const double limit = itsShape.searchLimit(cw, angle1, x2, y2);

    const auto best = (itsSorted ? find_sorted(cw, angle1, limit) : find_scanned(cw, angle1, limit));
    if (best != ClipperTools::npos)
    {
      x2 = itsLines[best]->getX(0);
      y2 = itsLines[best]->getY(0);
    }
    return best;
  }

  bool found(Handle handle) const { return handle != ClipperTools::npos; }
  const OGRLineString &line(Handle handle) const { return *itsLines[handle]; }

  // Take ownership of a line
  OGRLineString *release(Handle handle)
  {
    auto *line = itsLines[handle];
    if (itsSorted && !std::isnan(itsAngles[handle]))
      itsTree.erase({itsAngles[handle], handle});
    itsLines[handle] = nullptr;
    return line;
  }

  // All the lines in the original order, null if already used
  const ClipperTools::Lines &lines() const { return itsLines; }

 private:
  using Entry = std::pair<double, std::size_t>;  // angle and the original position
  using Tree = std::set<Entry>;

  double difference(bool cw, double angle1, double angle2) const
  {
    return RoundShape::angleDifference(cw, angle1, angle2);
  }

  // Study all the remaining lines like the shape does
  std::size_t find_scanned(bool cw, double angle1, double limit) const
  {
    auto best = ClipperTools::npos;
    double best_diff = limit;
    for (std::size_t i = 0; i < itsLines.size(); i++)
    {
      if (itsLines[i] == nullptr || std::isnan(itsAngles[i]))
        continue;
      const double diff = difference(cw, angle1, itsAngles[i]);
      if (diff < best_diff)
      {
        best_diff = diff;
        best = i;
      }
    }
    return best;
  }

  // The angles are in two groups: those met before passing the zero angle, and those met
  // after it. In both groups the difference grows when moving away from angle1 in the
  // direction of travel, hence the smallest difference of a group belongs to the angle
  // nearest to angle1 in that direction. Different angles may still produce the same
  // difference due to rounding, hence all the angles with the smallest difference are
  // studied to find the first line in the original order.
  std::size_t find_sorted(bool cw, double angle1, double limit) const
  {
    if (itsTree.empty())
      return ClipperTools::npos;

    // The best candidate of each group: when going clockwise the largest angle of those at
    // most angle1 and of those above it, when going counter-clockwise the smallest angle of
    // those at least angle1 and of those below it. The second iterator of a group is where
    // going through the group away from the candidate must stop.
    using Iter = Tree::const_iterator;
    std::pair<Iter, Iter> groups[2];
    int ngroups = 0;

    if (cw)
    {
      const auto split = itsTree.upper_bound({angle1, ClipperTools::npos});
      if (split != itsTree.begin())
        groups[ngroups++] = {std::prev(split), itsTree.begin()};
      if (split != itsTree.end())
        groups[ngroups++] = {std::prev(itsTree.end()), split};
    }
    else
    {
      const auto split = itsTree.lower_bound({angle1, 0});
      if (split != itsTree.end())
        groups[ngroups++] = {split, itsTree.end()};
      if (split != itsTree.begin())
        groups[ngroups++] = {itsTree.begin(), split};
    }

    double best_diff = difference(cw, angle1, groups[0].first->first);
    if (ngroups > 1)
      best_diff = std::min(best_diff, difference(cw, angle1, groups[1].first->first));

    if (!(best_diff < limit))
      return ClipperTools::npos;

    auto best = ClipperTools::npos;
    for (int g = 0; g < ngroups; g++)
    {
      auto it = groups[g].first;
      const auto last = groups[g].second;
      while (difference(cw, angle1, it->first) == best_diff)
      {
        best = std::min(best, it->second);
        if (cw)
        {
          if (it == last)
            break;
          --it;
        }
        else
        {
          ++it;
          if (it == last)
            break;
        }
      }
    }
    return best;
  }

  const RoundShape &itsShape;
  ClipperTools::Lines itsLines;    // null when connected to a ring
  std::vector<double> itsAngles;   // NaN if the line can never be chosen
  bool itsSorted;                  // are there enough lines for sorting the angles
  Tree itsTree;                    // the angles of the remaining lines if sorted
  std::size_t itsFront = 0;
};

// ----------------------------------------------------------------------
/*!
 * \brief Extend an open ring to the next line along the shape edge, or close it
 *
 * No linestring to move onto found next - meaning we'd either move to the next
 * corner or close the current ring.
 */
// ----------------------------------------------------------------------

template <typename LineSet>
void extend_ring(const Fmi::Shape &shape,
                 OGRLinearRing &ring,
                 LineSet &theLines,
                 bool cw,
                 double x1,
                 double y1,
                 double x2,
                 double y2,
                 double theMaximumSegmentLength)
{
  const auto best = theLines.search(ring, cw, x1, y1, x2, y2);
  if (theLines.found(best))
  {
    // Found a matching linestring to continue to from the same edge we were studying. Move to
    // it and continue building. The line might continue from the same point, in which case we
    // must skip the first point.

    std::unique_ptr<OGRLineString> line(theLines.release(best));

    if (x1 != line->getX(0) || y1 != line->getY(0))
    {
      connect_points(shape, ring, cw, x1, y1, x2, y2, theMaximumSegmentLength);

      if (x2 != line->getX(0) || y2 != line->getY(0))
        ring.addSubLineString(line.get());
      else
        ring.addSubLineString(line.get(), 1);  // start from 2nd point
    }
    else
    {
      ring.addSubLineString(line.get(), 1);  // start from 2nd point
    }
  }
  else
  {
    if (x1 != x2 || y1 != y2)
      connect_points(shape, ring, cw, x1, y1, x2, y2, theMaximumSegmentLength);

    if (x2 == ring.getX(0) && y2 == ring.getY(0))
      ring.closeRings();
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Connect the lines into rings along the shape edge
 */
// ----------------------------------------------------------------------

template <typename LineSet>
void connect_lines(const Fmi::Shape &shape,
                   std::list<OGRLinearRing *> &theRings,
                   LineSet &theLines,
                   bool cw,
                   double theMaximumSegmentLength)
{
  std::unique_ptr<OGRLinearRing> ring;

  while (true)
  {
    if (!ring)
    {
      std::unique_ptr<OGRLineString> line(theLines.pop_front());
      if (!line)
        break;
      ring.reset(new OGRLinearRing);
      ring->addSubLineString(line.get());
      removeDoubles(*ring);
    }

    // Proceed clockwise until the ring can be closed or the
    // start point of another linestring is encountered.
    // Always make the choice that is next in clockwise order.

    int nr = ring->getNumPoints();
    double x1 = ring->getX(nr - 1);
    double y1 = ring->getY(nr - 1);
    double x2 = ring->getX(0);
    double y2 = ring->getY(0);

    // No linestring to move onto found next - meaning we'd
    // either move to the next corner or close the current ring.

    if (!ring->get_IsClosed())
      extend_ring(shape, *ring, theLines, cw, x1, y1, x2, y2, theMaximumSegmentLength);

    if (ring->get_IsClosed())
    {
      removeDoubles(*ring);
      Fmi::OGR::normalize(*ring);
      theRings.push_back(ring.release());
    }
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Connect the lines into rings along the edge of a circle or a sphere
 */
// ----------------------------------------------------------------------

template <typename RoundShape>
void connect_round_shape(const RoundShape &shape,
                         std::list<OGRLinearRing *> &theRings,
                         OGRLineStringList &theLines,
                         bool cw,
                         double theMaximumSegmentLength)
{
  AngleLines<RoundShape> lines(shape, theLines);
  try
  {
    connect_lines(shape, theRings, lines, cw, theMaximumSegmentLength);
  }
  catch (...)
  {
    // The used lines have been deleted
    remove_used_lines(theLines, lines.lines());
    throw;
  }
}

}  // namespace


ShapeClipper::ShapeClipper(const Shape_sptr &theShape, bool keep_inside)
{
  try
  {
    if (theShape == nullptr)
      throw Fmi::Exception(BCP, "The 'theShape' parameter points to NULL!");

    itsShape = theShape;
    itsKeepInsideFlag = keep_inside;
    itsAddShapeFlag = false;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Destructor must delete all objects left behind in case of throw
 *
 * Normally build succeeds and clears the containers
 */
// ----------------------------------------------------------------------

Fmi::ShapeClipper::~ShapeClipper()
{
  try
  {
    for (auto *ptr : itsExteriorRings)
      delete ptr;
    for (auto *ptr : itsInteriorRings)
      delete ptr;
    for (auto *ptr : itsExteriorLines)
      delete ptr;
    for (auto *ptr : itsInteriorLines)
      delete ptr;
    for (auto *ptr : itsPolygons)
      delete ptr;
  }
  catch (...)
  {
    Fmi::Exception exception(BCP, "Operation failed!", nullptr);
    exception.printError();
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
 */
// ----------------------------------------------------------------------

void Fmi::ShapeClipper::reconnectLines(std::list<OGRLineString *> &lines, bool exterior)
{
  // Nothing to reconnect if there aren't at least two lines
  if (lines.size() < 2)
    return;

  // The lines in the original order, a line joined to another one or closed is set to null
  std::vector<OGRLineString *> all(lines.begin(), lines.end());

  try
  {
    using ClipperTools::PointKey;
    using ClipperTools::PointKeyHash;

    // Lines starting from each point in the original order. A few lines are found fastest
    // by looking at all of them instead.
    const bool scan = (all.size() <= ClipperTools::max_scanned_lines);
    std::unordered_map<PointKey, std::vector<std::size_t>, PointKeyHash> starts;
    if (!scan)
      for (std::size_t i = 0; i < all.size(); i++)
        if (all[i]->getNumPoints() > 0)
          starts[PointKey{all[i]->getX(0), all[i]->getY(0)}].push_back(i);

    // Find matching continuations for a line, if any, in the original order
    std::vector<std::size_t> matches;
    auto find_matches = [&all, &starts, &matches, scan](std::size_t i1)
    {
      matches.clear();
      const auto &line1 = *all[i1];
      const int n1 = line1.getNumPoints();
      if (n1 == 0)
        return;
      const double x = line1.getX(n1 - 1);
      const double y = line1.getY(n1 - 1);

      if (scan)
      {
        for (std::size_t i2 = 0; i2 < all.size(); i2++)
          if (i2 != i1 && all[i2] != nullptr && all[i2]->getNumPoints() > 0 &&
              all[i2]->getX(0) == x && all[i2]->getY(0) == y)
            matches.push_back(i2);
        return;
      }

      const auto pos = starts.find(PointKey{x, y});
      if (pos != starts.end())
        for (auto i2 : pos->second)
          if (i2 != i1 && all[i2] != nullptr)
            matches.push_back(i2);
    };

    for (std::size_t i1 = 0; i1 < all.size(); i1++)
    {
      auto *line1 = all[i1];
      if (line1 == nullptr)
        continue;

      while (true)
      {
        find_matches(i1);
        if (matches.empty())
          break;

        // Join the best match to line1
        const auto i2 = best_match(*line1, all, matches);
        auto *line2 = all[i2];

        line1->addSubLineString(line2, 1, line2->getNumPoints() - 1);
        delete line2;
        all[i2] = nullptr;

        // The merge may have closed a linearring if the intersections
        // have collapsed to a single point. This can happen if there is
        // a tiny sliver polygon just outside the rectangle, and the
        // intersection coordinates will be identical.

        if (line1->get_IsClosed())
        {
          auto *ring = new OGRLinearRing;
          ring->addSubLineString(line1, 0, -1);
          delete line1;
          all[i1] = nullptr;
          if (exterior)
            addExterior(ring);
          else
            addInterior(ring);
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

void Fmi::ShapeClipper::reconnect()
{
  try
  {
#if 0
    std::cout << "Before:\n";
    for (auto *line : itsExteriorLines)
      std::cout << "ext: " << OGR::exportToWkt(*line) << "\n";
    for (auto *line : itsInteriorLines)
      std::cout << "int: " << OGR::exportToWkt(*line) << "\n";

    for (auto *line : itsExteriorRings)
      std::cout << "extRing: " << OGR::exportToWkt(*line) << "\n";
    for (auto *line : itsInteriorRings)
      std::cout << "intRing: " << OGR::exportToWkt(*line) << "\n";

#endif

    // Skip counting internal vertices if there is only one line for better speed
    const auto nlines = itsExteriorLines.size() + itsInteriorLines.size();
    if (nlines > 1)
    {
      // Count how many times points between the end points occur (holes touching the exterior or
      // other holes)
      VertexCounts counts;
      add_vertex_counts(counts, itsExteriorLines);
      add_vertex_counts(counts, itsInteriorLines);

      // Remove single occurrences for hopefully improved speed during the next stages.
      // The usefulness of this has not been profiled, and is just a guesstimate.
      remove_singles(counts);

      // And split the lines at points with count > 1 for doing correct reconnections
      split_touches(counts, itsExteriorLines);
      split_touches(counts, itsInteriorLines);
    }

#if 0
    std::cout << "\nMiddle:\n";
    for (auto *line : itsExteriorLines)
      std::cout << "ext: " << OGR::exportToWkt(*line) << "\n";
    for (auto *line : itsInteriorLines)
      std::cout << "int: " << OGR::exportToWkt(*line) << "\n";
#endif

    // Then reconnect the lines obeying OGC rules (always turn right)
    reconnectLines(itsExteriorLines, true);
    reconnectLines(itsInteriorLines, false);

#if 0
    std::cout << "\nAfter:\n";
    for (auto *line : itsExteriorLines)
      std::cout << "ext: " << OGR::exportToWkt(*line) << "\n";
    for (auto *line : itsInteriorLines)
      std::cout << "int: " << OGR::exportToWkt(*line) << "\n";
#endif

    removeDoubles(itsExteriorLines);
    removeDoubles(itsInteriorLines);

#if 0
    std::cout << "\nFinally:\n";
    for (auto *line : itsExteriorLines)
      std::cout << "ext: " << OGR::exportToWkt(*line) << "\n";
    for (auto *line : itsInteriorLines)
      std::cout << "int: " << OGR::exportToWkt(*line) << "\n";
    for (auto *line : itsExteriorRings)
      std::cout << "extRing: " << OGR::exportToWkt(*line) << "\n";
    for (auto *line : itsInteriorRings)
      std::cout << "intRing: " << OGR::exportToWkt(*line) << "\n";
#endif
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

void Fmi::ShapeClipper::release(GeometryBuilder &theBuilder)
{
  try
  {
    for (auto *ptr : itsPolygons)
      theBuilder.add(ptr);

    for (auto *ptr : itsExteriorLines)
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

void Fmi::ShapeClipper::clear()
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

bool Fmi::ShapeClipper::empty() const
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
 * \brief The number of parts, for testing whether something was added
 */
// ----------------------------------------------------------------------

std::size_t Fmi::ShapeClipper::size() const
{
  return itsExteriorRings.size() + itsExteriorLines.size() + itsInteriorRings.size() +
         itsInteriorLines.size();
}

// ----------------------------------------------------------------------
/*!
 * \brief Add a shape to the result
 */
// ----------------------------------------------------------------------

void Fmi::ShapeClipper::addShape()
{
  try
  {
    itsAddShapeFlag = true;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Add a linestring
 */
// ----------------------------------------------------------------------

void Fmi::ShapeClipper::add(OGRLineString *theLine, bool exterior)
{
  if (exterior)
    addExterior(theLine);
  else
    addInterior(theLine);
}

// ----------------------------------------------------------------------
/*!
 * \brief Add intermediate OGR Polygon
 */
// ----------------------------------------------------------------------

void Fmi::ShapeClipper::addExterior(OGRLinearRing *theRing)
{
  try
  {
    OGR::normalize(*theRing);
    if (!Fmi::OGR::isClockwise(*theRing))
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

void Fmi::ShapeClipper::addExterior(OGRLineString *theLine)
{
  try
  {
    auto n = theLine->getNumPoints();

    // We may have just touched the exterior at a single point
    if (n < 2)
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

void Fmi::ShapeClipper::addInterior(OGRLinearRing *theRing)
{
  try
  {
    OGR::normalize(*theRing);
    if (Fmi::OGR::isClockwise(*theRing))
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

void Fmi::ShapeClipper::addInterior(OGRLineString *theLine)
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
 * \brief Reconnect lines into polygons along box edges
 */
// ----------------------------------------------------------------------

void Fmi::ShapeClipper::connectLines(std::list<OGRLinearRing *> &theRings,
                                     std::list<OGRLineString *> &theLines,
                                     double theMaximumSegmentLength,
                                     bool keep_inside,
                                     bool exterior)
{
  if (theLines.empty())
    return;

  // With RFC-normalized input (exterior CCW, holes CW):
  //   CUT exterior (CCW): cw=true  → CW traversal  → short path
  //   CUT hole    (CW):  cw=false → CCW traversal → short path
  //   CLIP exterior (CCW): cw=false → CCW traversal → short path
  //   CLIP hole    (CW):  cw=true  → CW traversal  → short path
  bool cw = (keep_inside != exterior);

  // A rectangle can find the next line along its edges without studying all the lines
  const auto &shape = *itsShape;
  if (typeid(shape) == typeid(Shape_rect))
  {
    RectangleLines lines(static_cast<const Shape_rect &>(shape), theLines);
    try
    {
      connect_lines(shape, theRings, lines, cw, theMaximumSegmentLength);
    }
    catch (...)
    {
      // The used lines have been deleted
      remove_used_lines(theLines, lines.lines());
      throw;
    }
  }
  else if (typeid(shape) == typeid(Shape_circle))
    connect_round_shape(static_cast<const Shape_circle &>(shape),
                        theRings,
                        theLines,
                        cw,
                        theMaximumSegmentLength);
  else if (typeid(shape) == typeid(Shape_sphere))
    connect_round_shape(static_cast<const Shape_sphere &>(shape),
                        theRings,
                        theLines,
                        cw,
                        theMaximumSegmentLength);
  else
  {
    ListedLines lines(shape, theLines);
    connect_lines(shape, theRings, lines, cw, theMaximumSegmentLength);
  }
  theLines.clear();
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

void Fmi::ShapeClipper::reconnectWithShape(double theMaximumSegmentLength)
{
  try
  {
    // Make exterior ring if necessary

    if (itsKeepInsideFlag && itsAddShapeFlag && itsExteriorLines.empty())
    {
      auto *ring = itsShape->makeRing(theMaximumSegmentLength);
      itsExteriorRings.push_back(ring);
    }

    // Make hole if necessary

    // A hole touching the shape from the outside at the first vertex of the hole is a closed
    // interior line: a complete hole, which does not replace the hole made by the shape.

    if (!itsKeepInsideFlag && itsAddShapeFlag &&
        std::all_of(itsInteriorLines.begin(),
                    itsInteriorLines.end(),
                    [](const OGRLineString *line) { return line->get_IsClosed() != 0; }))
    {
      auto *ring = itsShape->makeHole(theMaximumSegmentLength);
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

    // In cut mode with no exterior lines (exterior surrounds the box), interior lines whose
    // both endpoints land on the same box edge need to be reoriented so that CCW traversal
    // goes around the full box boundary instead of taking the short path along the edge.
    if (!itsKeepInsideFlag && itsExteriorLines.empty())
      itsShape->reorientLines(itsInteriorLines);

    connectLines(
        itsExteriorRings, itsExteriorLines, theMaximumSegmentLength, itsKeepInsideFlag, true);
    split_figure8_rings(itsExteriorRings);
    connectLines(
        itsInteriorRings, itsInteriorLines, theMaximumSegmentLength, itsKeepInsideFlag, false);
    split_figure8_rings(itsInteriorRings);

    // Build polygons starting from the built exterior rings

    for (auto *exterior : itsExteriorRings)
    {
      // Skip degenerate rings with fewer than 4 points, as RectClipper does: a sliver
      // which touches the shape may be reduced to a point or a line
      if (exterior->getNumPoints() < 4)
      {
        delete exterior;
        continue;
      }
      auto *poly = new OGRPolygon;
      poly->addRingDirectly(exterior);
      itsPolygons.push_back(poly);
    }

    itsExteriorRings.clear();

    // Then assign the holes to them

    ClipperTools::assign_holes(itsPolygons, itsInteriorRings);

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
void Fmi::ShapeClipper::reconnectWithoutShape()
{
  try
  {
    // Make exterior circle if necessary

    if (itsKeepInsideFlag && itsAddShapeFlag && itsExteriorLines.empty())
    {
      auto *ring = itsShape->makeRing(0);
      itsExteriorRings.push_back(ring);
    }

    // Make hole if necessary

    if (!itsKeepInsideFlag && itsAddShapeFlag && !itsInteriorLines.empty())
    {
      auto *ring = itsShape->makeHole(0);
      itsInteriorRings.push_back(ring);
    }

    // Build polygons starting from the built exterior rings
    for (auto *exterior : itsExteriorRings)
    {
      // Skip degenerate rings with fewer than 4 points, as RectClipper does: a sliver
      // which touches the shape may be reduced to a point or a line
      if (exterior->getNumPoints() < 4)
      {
        delete exterior;
        continue;
      }
      auto *poly = new OGRPolygon;
      poly->addRingDirectly(exterior);
      itsPolygons.push_back(poly);
    }
    itsExteriorRings.clear();

    // Then assign the holes to them

    ClipperTools::assign_holes(itsPolygons, itsInteriorRings);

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

}  // namespace Fmi
