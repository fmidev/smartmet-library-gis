// ======================================================================
/*!
 * \brief Clip or cut a polygon with a circle into polygons
 *
 * The same method as in RectPolygonClipper with the angle as the position
 * along the boundary: the parts of the rings inside (clipping) or outside
 * (cutting) the circle are cut at the circle, their end points are sorted
 * by angle, and the end of a part is connected along the circle to the next
 * start of a part in the direction of travel which keeps the result on the
 * left hand side: counter-clockwise when clipping, clockwise when cutting.
 * Parts which meet the circle at the same point are ordered by their direction.
 */
// ======================================================================

#pragma once

#include <vector>

class OGRLineString;
class OGRPolygon;

namespace Fmi
{
class GeometryBuilder;

namespace CirclePolygonClipper
{
// keep_inside = true clips the polygon to the circle, false cuts the circle out of it.
// The arcs added along the circle are approximated by chords spanning at most the given
// angle (radians), and if the maximum segment length is positive, at most that long.
// The exteriors of the result are counter-clockwise and the holes clockwise. A polygon
// which is not changed is returned as it is.
void clip(const OGRPolygon& thePolygon,
          GeometryBuilder& theBuilder,
          double theX,
          double theY,
          double theRadius,
          double theAngleStep,
          double theMaximumSegmentLength,
          bool keep_inside);

// The parts of a line inside (keep_inside = true) or outside the circle, split at the exact
// intersections. Returns the Shape::Position flags Inside and/or Outside telling where the
// line runs (a point on the circle counts as inside).
int clipLine(const OGRLineString& theLine,
             double theX,
             double theY,
             double theRadius,
             bool keep_inside,
             std::vector<OGRLineString*>& theParts);

}  // namespace CirclePolygonClipper
}  // namespace Fmi
