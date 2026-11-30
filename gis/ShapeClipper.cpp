#include "ShapeClipper.h"
#include "ClipperTools.h"
#include "GeometryBuilder.h"
#include "OGR.h"
#include <boost/functional/hash.hpp>
#include <boost/math/constants/constants.hpp>
#include <macgyver/Exception.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>
#include <ogr_geometry.h>
#include <string>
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

}  // namespace

ShapeClipper::ShapeClipper(const Shape_sptr &theShape, bool keep_inside)
{
  try
  {
    if (theShape == nullptr)
      throw Fmi::Exception(BCP, "The 'theShape' parameter points to NULL!");

    itsShape = theShape;
    itsKeepInsideFlag = keep_inside;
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
 * \brief Build results without connecting with the box
 */
// ----------------------------------------------------------------------
void Fmi::ShapeClipper::reconnectWithoutShape()
{
  try
  {
    // Build polygons starting from the built exterior rings
    for (auto *exterior : itsExteriorRings)
    {
      // Skip degenerate rings with fewer than 4 points, as ClipBuilder does: a sliver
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
