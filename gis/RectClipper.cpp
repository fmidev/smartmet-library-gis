#include "RectClipper.h"
#include "Box.h"
#include "ClipperTools.h"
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

using Fmi::ClipperTools::assign_holes;
using Fmi::ClipperTools::Lines;
using Fmi::ClipperTools::max_scanned_lines;
using Fmi::ClipperTools::npos;
using Fmi::ClipperTools::PointKey;
using Fmi::ClipperTools::PointKeyHash;
using Fmi::ClipperTools::RemainingLines;
using Fmi::ClipperTools::remove_used_lines;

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

// Add intermediate points when moving along the box boundary from the end of the ring to
// the given point so that no new edge is longer than the given maximum. The end point
// itself is not added.

void add_boundary_points(OGRLinearRing &ring, double x2, double y2, double max_length)
{
  if (max_length <= 0)
    return;

  const int nr = ring.getNumPoints();
  if (nr == 0)
    return;

  const double x1 = ring.getX(nr - 1);
  const double y1 = ring.getY(nr - 1);
  const double length = std::hypot(x2 - x1, y2 - y1);
  if (!(length > max_length))
    return;

  const int n = static_cast<int>(std::ceil(length / max_length));
  for (int i = 1; i < n; i++)
    ring.addPoint(x1 + (x2 - x1) * i / n, y1 + (y2 - y1) * i / n);
}

void connectLines(std::list<OGRLinearRing*>& theRings,
                  std::list<OGRLineString*>& theLines,
                  const Fmi::Box& theBox,
                  double max_length,
                  bool keep_inside,
                  bool exterior)
{
  if (theLines.empty())
    return;

  RemainingLines remaining(theLines, theBox.xmin(), theBox.ymin(), theBox.xmax(), theBox.ymax());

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
        {
          add_boundary_points(*ring, line->getX(0), line->getY(0), max_length);
          ring->addSubLineString(line.get());
        }
        else
          ring->addSubLineString(line.get(), 1);
      }
      else
      {
        ++cornerSteps;
        if (cornerSteps > 5)
          throw Fmi::Exception(BCP, "Stuck, discarding ring");

        add_boundary_points(*ring, x2, y2, max_length);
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

    // A hole may cross the box edge exactly at its vertices, in which case its parts inside
    // the box have been stored as interior lines. When the exterior surrounds the box, an
    // open interior line cuts the box, and is thus a part of the new exterior. Otherwise it
    // would be closed along the box edge into a hole sharing an edge with the exterior.

    if (itsKeepInsideFlag && itsAddBoxFlag && itsExteriorLines.empty() &&
        std::any_of(itsInteriorLines.begin(),
                    itsInteriorLines.end(),
                    [](const OGRLineString* line) { return line->get_IsClosed() == 0; }))
    {
      std::move(
          itsInteriorLines.begin(), itsInteriorLines.end(), std::back_inserter(itsExteriorLines));
      itsInteriorLines.clear();
    }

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
