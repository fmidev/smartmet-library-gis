#include "RectClipper.h"
#include "Box.h"
#include "GeometryBuilder.h"
#include "OGR.h"
#include <macgyver/Exception.h>
#include <algorithm>
#include <iterator>
#include <ogr_geometry.h>
#include <string>

namespace
{

// ----------------------------------------------------------------------
/*!
 * \brief Build a ring out of the bbox
 */
// ----------------------------------------------------------------------

OGRLinearRing *make_exterior(const Fmi::Box &theBox, double max_length = 0)
{
  try
  {
    auto *ring = new OGRLinearRing;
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

OGRLinearRing *make_hole(const Fmi::Box &theBox, double max_length = 0)
{
  try
  {
    auto *ring = new OGRLinearRing;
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
 * \brief Test whether the end of a line can be joined to the start of the next one
 *
 * Joining lines into a closed ring which touches the box at a single point and is not
 * complete would for example turn a part of a hole into a separate exterior. Such lines
 * must be connected along the box edges instead.
 */
// ----------------------------------------------------------------------

bool joinable(const OGRLineString& line1,
              const OGRLineString& line2,
              bool exterior,
              bool keep_inside)
{
  const int n1 = line1.getNumPoints();
  if (line1.getX(n1 - 1) != line2.getX(0) || line1.getY(n1 - 1) != line2.getY(0))
    return false;
  return !closes_wrong_way(line1, line2, walk_clockwise(keep_inside, exterior), keep_inside);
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

void reconnectLines(std::list<OGRLineString *> &lines,
                    Fmi::RectClipper &clipper,
                    bool exterior,
                    bool keep_inside)
{
  try
  {
    // std::cerr << "Reconnecting " << lines.size() << " lines\n";

    // Nothing to reconnect if there aren't at least two lines
    if (lines.size() < 2)
      return;

    for (auto pos1 = lines.begin(); pos1 != lines.end();)
    {
      auto *line1 = *pos1;
      int n1 = line1->getNumPoints();

      if (n1 == 0)  // safety check
      {
        ++pos1;
        continue;
      }

      for (auto pos2 = lines.begin(); pos2 != lines.end();)
      {
        auto *line2 = *pos2;
        const int n2 = line2->getNumPoints();

        // Continue if the ends do not match or the lines may not be joined
        if (pos1 == pos2 || n2 == 0 || !joinable(*line1, *line2, exterior, keep_inside))
        {
          ++pos2;
          continue;
        }

        // The lines are joinable

        line1->addSubLineString(line2, 1, n2 - 1);
        n1 = line1->getNumPoints();
        delete line2;
        line2 = nullptr;
        pos2 = lines.erase(pos2);

        // The merge may have closed a linearring if the intersections
        // have collapsed to a single point. This can happen if there is
        // a tiny sliver polygon just outside the rectangle, and the
        // intersection coordinates will be identical.

        if (line1->get_IsClosed())
        {
          add_closed_line(*line1, clipper, exterior);

          delete line1;

          pos1 = lines.erase(pos1);
          if (pos1 == lines.end())
            return;

          line1 = *pos1;
          n1 = line1->getNumPoints();
          pos2 = lines.begin();  // safety measure
        }
      }

      if (pos1 != lines.end())
        ++pos1;
    }
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// cw search along the lower edge
std::list<OGRLineString *>::iterator cw_lower_edge(OGRLinearRing *ring,
                                                   std::list<OGRLineString *> &lines,
                                                   double x1,
                                                   double y1,
                                                   double &x2,
                                                   double &y2,
                                                   const Fmi::Box &box)
{
  auto best = lines.end();

  // On lower edge going left, worst we can do is left corner, closing might be better

  if (ring->getY(0) == y1 && ring->getX(0) < x1)
    x2 = ring->getX(0);
  else
    x2 = box.xmin();

  // Look for a better match from the remaining linestrings.

  for (auto iter = lines.begin(); iter != lines.end(); ++iter)
  {
    double x = (*iter)->getX(0);
    double y = (*iter)->getY(0);
    if (y == y1 && x > x2 && x <= x1)  // if not to the right and better than previous best
    {
      x2 = x;
      best = iter;
    }
  }
  return best;
}

// cw search along the left edge
std::list<OGRLineString *>::iterator cw_left_edge(OGRLinearRing *ring,
                                                  std::list<OGRLineString *> &lines,
                                                  double x1,
                                                  double y1,
                                                  double &x2,
                                                  double &y2,
                                                  const Fmi::Box &box)
{
  auto best = lines.end();

  // On left edge going up, worst we can do is upper corner, closing might be better

  if (ring->getX(0) == x1 && ring->getY(0) > y1)
    y2 = ring->getY(0);
  else
    y2 = box.ymax();

  for (auto iter = lines.begin(); iter != lines.end(); ++iter)
  {
    double x = (*iter)->getX(0);
    double y = (*iter)->getY(0);
    if (x == x1 && y > y1 && y <= y2)
    {
      y2 = y;
      best = iter;
    }
  }
  return best;
}

// cw search along the top edge
std::list<OGRLineString *>::iterator cw_top_edge(OGRLinearRing *ring,
                                                 std::list<OGRLineString *> &lines,
                                                 double x1,
                                                 double y1,
                                                 double &x2,
                                                 double &y2,
                                                 const Fmi::Box &box)
{
  auto best = lines.end();

  // On top edge going right, worst we can do is right corner, closing might be better

  if (ring->getY(0) == y1 && ring->getX(0) > x1)
    x2 = ring->getX(0);
  else
    x2 = box.xmax();

  for (auto iter = lines.begin(); iter != lines.end(); ++iter)
  {
    double x = (*iter)->getX(0);
    double y = (*iter)->getY(0);

    if (y == y1 && x >= x1 && x <= x2)
    {
      x2 = x;
      best = iter;
    }
  }
  return best;
}

// cw search along the right edge
std::list<OGRLineString *>::iterator cw_right_edge(OGRLinearRing *ring,
                                                   std::list<OGRLineString *> &lines,
                                                   double x1,
                                                   double y1,
                                                   double &x2,
                                                   double &y2,
                                                   const Fmi::Box &box)
{
  auto best = lines.end();

  // On right edge going down, worst we can do is bottom corner, closing might be better

  if (ring->getX(0) == x1 && ring->getY(0) < y1)
    y2 = ring->getY(0);
  else
    y2 = box.ymin();

  for (auto iter = lines.begin(); iter != lines.end(); ++iter)
  {
    double x = (*iter)->getX(0);
    double y = (*iter)->getY(0);

    if (x == x2 && y <= y1 && y >= y2)
    {
      y2 = y;
      best = iter;
    }
  }
  return best;
}

// ccw search along the lower edge
std::list<OGRLineString *>::iterator ccw_lower_edge(OGRLinearRing *ring,
                                                    std::list<OGRLineString *> &lines,
                                                    double x1,
                                                    double y1,
                                                    double &x2,
                                                    double &y2,
                                                    const Fmi::Box &box)
{
  auto best = lines.end();

  // On lower edge going right, worst we can do is right corner, closing might be better

  if (ring->getY(0) == y1 && ring->getX(0) > x1)
    x2 = ring->getX(0);
  else
    x2 = box.xmax();

  // Look for a better match from the remaining linestrings.

  for (auto iter = lines.begin(); iter != lines.end(); ++iter)
  {
    double x = (*iter)->getX(0);
    double y = (*iter)->getY(0);
    if (y == y1 && x < x2 && x >= x1)  // if not to the left and better than previous best
    {
      x2 = x;
      best = iter;
    }
  }
  return best;
}

// ccw search along the left edge
std::list<OGRLineString *>::iterator ccw_left_edge(OGRLinearRing *ring,
                                                   std::list<OGRLineString *> &lines,
                                                   double x1,
                                                   double y1,
                                                   double &x2,
                                                   double &y2,
                                                   const Fmi::Box &box)
{
  auto best = lines.end();

  // On left edge going down, worst we can do is lower corner, closing might be better

  if (ring->getX(0) == x1 && ring->getY(0) < y1)
    y2 = ring->getY(0);
  else
    y2 = box.ymin();

  for (auto iter = lines.begin(); iter != lines.end(); ++iter)
  {
    double x = (*iter)->getX(0);
    double y = (*iter)->getY(0);
    if (x == x1 && y < y1 && y >= y2)
    {
      y2 = y;
      best = iter;
    }
  }
  return best;
}

// ccw search along the top edge
std::list<OGRLineString *>::iterator ccw_top_edge(OGRLinearRing *ring,
                                                  std::list<OGRLineString *> &lines,
                                                  double x1,
                                                  double y1,
                                                  double &x2,
                                                  double &y2,
                                                  const Fmi::Box &box)
{
  auto best = lines.end();

  // On top edge going left, worst we can do is right corner, closing might be better

  if (ring->getY(0) == y1 && ring->getX(0) < x1)
    x2 = ring->getX(0);
  else
    x2 = box.xmin();

  for (auto iter = lines.begin(); iter != lines.end(); ++iter)
  {
    double x = (*iter)->getX(0);
    double y = (*iter)->getY(0);

    if (y == y1 && x <= x1 && x >= x2)
    {
      x2 = x;
      best = iter;
    }
  }
  return best;
}

// ccw search along the right edge
std::list<OGRLineString *>::iterator ccw_right_edge(OGRLinearRing *ring,
                                                    std::list<OGRLineString *> &lines,
                                                    double x1,
                                                    double y1,
                                                    double &x2,
                                                    double &y2,
                                                    const Fmi::Box &box)
{
  auto best = lines.end();

  // On right edge going up, worst we can do is upper corner, closing might be better

  if (ring->getX(0) == x1 && ring->getY(0) > y1)
    y2 = ring->getY(0);
  else
    y2 = box.ymax();

  for (auto iter = lines.begin(); iter != lines.end(); ++iter)
  {
    double x = (*iter)->getX(0);
    double y = (*iter)->getY(0);

    if (x == x2 && y >= y1 && y <= y2)
    {
      y2 = y;
      best = iter;
    }
  }
  return best;
}

// ----------------------------------------------------------------------
/*!
 * \brief Search for matching line segment clockwise (cutting)
 */
// ----------------------------------------------------------------------

std::list<OGRLineString *>::iterator search_cw(OGRLinearRing *ring,
                                               std::list<OGRLineString *> &lines,
                                               double x1,
                                               double y1,
                                               double &x2,
                                               double &y2,
                                               const Fmi::Box &box)
{
  try
  {
    // std::cerr << "Searching cw\n";
    if (y1 == box.ymin() && x1 > box.xmin())
      return cw_lower_edge(ring, lines, x1, y1, x2, y2, box);
    if (x1 == box.xmin() && y1 < box.ymax())
      return cw_left_edge(ring, lines, x1, y1, x2, y2, box);
    if (y1 == box.ymax() && x1 < box.xmax())
      return cw_top_edge(ring, lines, x1, y1, x2, y2, box);
    return cw_right_edge(ring, lines, x1, y1, x2, y2, box);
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

std::list<OGRLineString *>::iterator search_ccw(OGRLinearRing *ring,
                                                std::list<OGRLineString *> &lines,
                                                double x1,
                                                double y1,
                                                double &x2,
                                                double &y2,
                                                const Fmi::Box &box)
{
  try
  {
    // std::cerr << "Searching ccw\n";

    if (y1 == box.ymin() && x1 < box.xmax())
      return ccw_lower_edge(ring, lines, x1, y1, x2, y2, box);
    if (x1 == box.xmin() && y1 > box.ymin())
      return ccw_left_edge(ring, lines, x1, y1, x2, y2, box);
    if (y1 == box.ymax() && x1 > box.xmin())
      return ccw_top_edge(ring, lines, x1, y1, x2, y2, box);
    return ccw_right_edge(ring, lines, x1, y1, x2, y2, box);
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

void connectLines(std::list<OGRLinearRing *> &theRings,
                  std::list<OGRLineString *> &theLines,
                  const Fmi::Box &theBox,
                  double /*max_length*/,
                  bool keep_inside,
                  bool exterior)
{
  try
  {
    if (theLines.empty())
      return;

    const bool cw = walk_clockwise(keep_inside, exterior);

    OGRLinearRing *ring = nullptr;
    int cornerSteps = 0;

    while (!theLines.empty() || ring != nullptr)
    {
      if (ring == nullptr)
      {
        ring = new OGRLinearRing;
        auto *line = theLines.front();
        theLines.pop_front();
        ring->addSubLineString(line);
        delete line;
        cornerSteps = 0;

        // A line may already be closed if the intersection points of a sliver just outside
        // the box coincide
        if (is_complete(*ring, cw, keep_inside))
        {
          Fmi::OGR::normalize(*ring);
          theRings.push_back(ring);
          ring = nullptr;
          continue;
        }
      }

      int nr = ring->getNumPoints();
      double x1 = ring->getX(nr - 1);
      double y1 = ring->getY(nr - 1);
      double x2 = x1;
      double y2 = y1;

      auto best = (cw ? search_cw(ring, theLines, x1, y1, x2, y2, theBox)
                      : search_ccw(ring, theLines, x1, y1, x2, y2, theBox));

      if (best != theLines.end() && x1 == (*best)->getX(0) && y1 == (*best)->getY(0) &&
          closes_wrong_way(*ring, **best, cw, keep_inside))
      {
        // Walk around the box first
        next_corner(x1, y1, cw, x2, y2, theBox);
        best = theLines.end();
      }

      if (best != theLines.end())
      {
        cornerSteps = 0;
        if (x1 != (*best)->getX(0) || y1 != (*best)->getY(0))
          ring->addSubLineString(*best);
        else
          ring->addSubLineString(*best, 1);
        delete *best;
        theLines.erase(best);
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
        theRings.push_back(ring);
        ring = nullptr;
        cornerSteps = 0;
      }
    }
    theLines.clear();
  }
  catch (...)
  {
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

bool degenerate(const OGRLineString &line)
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

void Fmi::RectClipper::release(GeometryBuilder &theBuilder)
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

void Fmi::RectClipper::addExterior(OGRLinearRing *theRing)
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

void Fmi::RectClipper::addExterior(OGRLineString *theLine)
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

void Fmi::RectClipper::addInterior(OGRLinearRing *theRing)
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

void Fmi::RectClipper::addInterior(OGRLineString *theLine)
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
      auto *ring = make_exterior(itsBox, theMaximumSegmentLength);
      itsExteriorRings.push_back(ring);
    }

    // Make hole if necessary

    if (!itsKeepInsideFlag && itsAddBoxFlag && itsInteriorLines.empty())
    {
      auto *ring = make_hole(itsBox, theMaximumSegmentLength);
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
    for (auto *exterior : itsExteriorRings)
    {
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

    for (auto *hole : itsInteriorRings)
    {
      if (itsPolygons.size() == 1)
      {
        // addRingDirectly transfers ownership — no delete needed
        itsPolygons.front()->addRingDirectly(hole);
      }
      else
      {
        OGRPoint point;
        hole->getPoint(0, &point);
        bool assigned = false;
        for (auto *poly : itsPolygons)
        {
          auto *ext = poly->getExteriorRing();
          if (ext != nullptr && ext->isPointInRing(&point, 0) != 0)
          {
            poly->addRingDirectly(hole);
            assigned = true;
            break;
          }
        }
        if (!assigned)
          delete hole;  // no enclosing polygon found — discard
      }
    }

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
      auto *ring = make_exterior(itsBox);
      itsExteriorRings.push_back(ring);
    }

    // Make hole if necessary

    if (!itsKeepInsideFlag && itsAddBoxFlag && !itsInteriorLines.empty())
    {
      auto *ring = make_hole(itsBox);
      itsInteriorRings.push_back(ring);
    }

    // Build polygons starting from the built exterior rings
    for (auto *exterior : itsExteriorRings)
    {
      auto *poly = new OGRPolygon;
      poly->addRingDirectly(exterior);
      itsPolygons.push_back(poly);
    }
    itsExteriorRings.clear();

    // Then assign the holes to them

    for (auto *hole : itsInteriorRings)
    {
      if (itsPolygons.size() == 1)
      {
        // addRing copies — we keep ownership and must delete
        itsPolygons.front()->addRing(hole);
        delete hole;
      }
      else
      {
        OGRPoint point;
        hole->getPoint(0, &point);
        bool assigned = false;
        for (auto *poly : itsPolygons)
        {
          auto *ext = poly->getExteriorRing();
          if (ext != nullptr && ext->isPointInRing(&point, 0) != 0)
          {
            // addRingDirectly transfers ownership — do not delete
            poly->addRingDirectly(hole);
            assigned = true;
            break;
          }
        }
        if (!assigned)
          delete hole;  // no enclosing polygon found — discard
      }
    }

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
