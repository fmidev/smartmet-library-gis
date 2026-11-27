// ======================================================================
/*!
 * \brief Clip or cut a polygon with a rectangle into polygons
 *
 * The parts of the rings inside (clipping) or outside (cutting) the
 * rectangle are connected along the rectangle edges into new rings.
 * The end points of the parts are sorted along the rectangle boundary,
 * and the end of a part is connected to the next start of a part in the
 * direction of travel which keeps the result on the left hand side:
 * counter-clockwise when clipping, clockwise when cutting. Parts which
 * meet the boundary at the same point are ordered by their direction.
 */
// ======================================================================

#pragma once

class OGRPolygon;

namespace Fmi
{
class GeometryBuilder;

namespace RectPolygonClipper
{
// keep_inside = true clips the polygon to the rectangle, false cuts the rectangle out of it.
// A positive maximum segment length limits the length of the new edges along the rectangle.
// The exteriors of the result are counter-clockwise and the holes clockwise. A polygon which
// is not changed is returned as it is.

void clip(const OGRPolygon& thePolygon,
          GeometryBuilder& theBuilder,
          double theXMin,
          double theYMin,
          double theXMax,
          double theYMax,
          double theMaximumSegmentLength,
          bool keep_inside);

}  // namespace RectPolygonClipper
}  // namespace Fmi
