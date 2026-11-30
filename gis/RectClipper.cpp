#include "RectClipper.h"
#include "ClipperTools.h"
#include "GeometryBuilder.h"
#include "OGR.h"
#include <macgyver/Exception.h>
#include <ogr_geometry.h>
#include <unordered_map>
#include <vector>

namespace
{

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
 * \brief Add a line closed by reconnecting as a ring
 *
 * A collapsed sliver with less than 4 points has no area and is discarded.
 */
// ----------------------------------------------------------------------

void add_closed_line(const OGRLineString& line, Fmi::RectClipper& clipper)
{
  if (line.getNumPoints() < 4)
    return;

  auto* ring = new OGRLinearRing;
  ring->addSubLineString(&line, 0, -1);

  clipper.addExterior(ring);
}

using Fmi::ClipperTools::Lines;
using Fmi::ClipperTools::max_scanned_lines;
using Fmi::ClipperTools::npos;
using Fmi::ClipperTools::PointKey;
using Fmi::ClipperTools::PointKeyHash;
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

void reconnectLines(std::list<OGRLineString*>& lines, Fmi::RectClipper& clipper, bool keep_inside)
{
  // Nothing to reconnect if there aren't at least two lines
  if (lines.size() < 2)
    return;

  // The lines in the original order, a line joined to another one or closed is set to null
  Lines all(lines.begin(), lines.end());

  try
  {
    // The direction of travel along the box edges would be counter-clockwise when clipping
    // and clockwise when cutting
    const bool cw = !keep_inside;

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
          add_closed_line(*line1, clipper);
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
    for (auto *ptr : itsExteriorLines)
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
    reconnectLines(itsExteriorLines, *this, itsKeepInsideFlag);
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
    return itsExteriorRings.empty() && itsExteriorLines.empty();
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
    // We may have just touched the exterior at a single point. A line which leaves the box
    // and returns to the same point is kept, since it has a length.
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
 * \brief Build the results: the rings closed by reconnecting become polygons
 */
// ----------------------------------------------------------------------

void Fmi::RectClipper::reconnectWithoutBox()
{
  try
  {
    for (auto *exterior : itsExteriorRings)
    {
      auto *poly = new OGRPolygon;
      poly->addRingDirectly(exterior);
      itsPolygons.push_back(poly);
    }
    itsExteriorRings.clear();
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}
