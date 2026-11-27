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

#include <memory>

class OGRLineString;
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

// ----------------------------------------------------------------------
/*!
 * \brief Connect the parts of the rings of a polygon already clipped to a rectangle
 *
 * For callers which project the rings themselves, such as GeometryProjector, whose rings
 * may be broken by a projection. A run is a ring, or a part of a ring which begins and ends
 * on the boundary of the rectangle. The polygon must be on the left hand side of the runs:
 * exteriors counter-clockwise and holes clockwise. The parts of the runs inside the
 * rectangle are connected along its boundary like when clipping a polygon.
 */
// ----------------------------------------------------------------------

class RunConnector
{
 public:
  // The ends of the parts of the runs which are within the tolerance of each other on the
  // boundary are taken to be at the same point, since projected coordinates are not exact.
  RunConnector(double theXMin, double theYMin, double theXMax, double theYMax, double theTolerance);
  ~RunConnector();

  RunConnector() = delete;
  RunConnector(const RunConnector& other) = delete;
  RunConnector& operator=(const RunConnector& other) = delete;
  RunConnector(RunConnector&& other) = delete;
  RunConnector& operator=(RunConnector&& other) = delete;

  // A closed run is a ring of the given kind, which may extend outside the rectangle. It is
  // clipped with exact intersections. A ring inside the rectangle is kept as it is whatever
  // its orientation. An open run must begin and end on the boundary of the rectangle or
  // outside it, a part with a loose end inside the rectangle is discarded.
  //
  // Returns false if the run is a ring which does not go into the rectangle. The rectangle
  // may then be inside the ring, which the caller must decide, and call addRectangle if it
  // is inside an exterior.
  bool addRun(const OGRLineString& theRun, bool exterior);

  // The rectangle is inside the exterior ring, which has no parts in the rectangle
  void addRectangle();

  // The exteriors of the result are counter-clockwise and the holes clockwise
  void build(GeometryBuilder& theBuilder, double theMaximumSegmentLength);

 private:
  class Impl;
  std::unique_ptr<Impl> itsImpl;
};

}  // namespace RectPolygonClipper
}  // namespace Fmi
