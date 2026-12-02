#include "Shape_sphere.h"
#include "CirclePolygonClipper.h"
#include "GeometryBuilder.h"
#include "OGR.h"
#include "ShapeClipper.h"
#include <macgyver/Exception.h>
#include <sys/types.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <list>
#include <memory>
#include <ogr_geometry.h>
#include <ostream>
#include <string>
#include <vector>

namespace Fmi
{
constexpr double PI = 3.14159265358979323846;
constexpr double PI2 = 6.28318530718;
constexpr long DELTA = 1000000000;

namespace
{
// The number of points projected for clipping, for the tests only
std::atomic<std::size_t> projected_points{0};

double distance(double a, double b)
{
  try
  {
    return fabs((a + DELTA) - (b + DELTA));
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

}  // namespace

Shape_sphere::Shape_sphere(double theX, double theY, double theRadius)
{
  try
  {
    itsX = theX;
    itsY = theY;
    itsRadius = theRadius;
    itsRadius2 = theRadius * theRadius;
    itsXDelta = theX + DELTA;
    itsYDelta = theY + DELTA;
    itsBorderStep = 10000;
    itsBorderAngleStep = PI / 360;

    sr_latlon.importFromEPSG(4326);
    sr_latlon.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);

    sr.SetAE(itsY, itsX, 0, 0);  // latitude first
    sr.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    /*
    // Mercator
    sr.importFromEPSG(3395);
    sr.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
*/

    transformation = OGRCreateCoordinateTransformation(&sr_latlon, &sr);
    reverseTransformation = OGRCreateCoordinateTransformation(&sr, &sr_latlon);

    getMetricCoordinates(itsX, itsY, itsXX, itsYY);
    /*
        double xx = 0;
        double yy = 0;
        getLatLonCoordinates(itsXX,itsYY,xx,yy);
        if (itsX != xx  || itsY != yy )
        {
          printf("REVERSE FAILED %f,%f => %f,%f  (%f,%f)\n",itsXX,itsYY,xx,yy,itsX,itsY);
          exit(1);
        }
    */
    itsXXMin = itsXX - itsRadius;
    itsYYMin = itsYY - itsRadius;
    itsXXMax = itsXX + itsRadius;
    itsYYMax = itsYY + itsRadius;
    itsXXDelta = itsXX + DELTA;
    itsYYDelta = itsYY + DELTA;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

std::size_t Shape_sphere::projectedPoints()
{
  return projected_points.load(std::memory_order_relaxed);
}

Shape_sphere::~Shape_sphere()
{
  try
  {
    if (transformation != nullptr)
      OCTDestroyCoordinateTransformation(transformation);

    if (reverseTransformation != nullptr)
      OCTDestroyCoordinateTransformation(reverseTransformation);
  }
  catch (...)
  {
    Fmi::Exception exception(BCP, "Destructor failed", nullptr);
    exception.printError();
  }
}

int Shape_sphere::getPosition(double x, double y) const
{
  try
  {
    getMetricCoordinates(x, y, x, y);
    return getPositionByMetricCoordinates(x, y);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

int Shape_sphere::getPositionByMetricCoordinates(double x, double y) const
{
  try
  {
    double dx = distance(x + DELTA, itsXXDelta);
    double dy = distance(y + DELTA, itsYYDelta);
    double r2 = (dx * dx) + (dy * dy);

    if (r2 <= itsRadius2)
      return Inside;

    return Outside;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

void Shape_sphere::getLatLonPointByAngle(double angle, double& x, double& y) const
{
  try
  {
    x = itsXX + cos(angle) * itsRadius;
    y = itsYY + sin(angle) * itsRadius;

    getLatLonCoordinates(x, y, x, y);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

void Shape_sphere::getMetricPointByAngle(double angle, double& x, double& y) const
{
  try
  {
    x = itsXX + cos(angle) * itsRadius;
    y = itsYY + sin(angle) * itsRadius;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

void Shape_sphere::setBorderStep(double theBorderStep)
{
  try
  {
    itsBorderStep = theBorderStep;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

void Shape_sphere::setRadius(double theRadius)
{
  try
  {
    itsRadius = theRadius;
    itsRadius2 = theRadius * theRadius;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

double Shape_sphere::getAngle(double x, double y) const
{
  try
  {
    double dx = distance(x + DELTA, itsX + DELTA);
    double dy = distance(y + DELTA, itsY + DELTA);

    double r = sqrt((dx * dx) + (dy * dy));

    if (x >= itsX && y >= itsY)
      return asin(dy / r);

    if (x < itsX && y >= itsY)
      return (PI - asin(dy / r));

    if (x < itsX && y < itsY)
      return (PI + asin(dy / r));

    if (x >= itsX && y < itsY)
      return (PI2 - asin(dy / r));

    return 0;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

bool Shape_sphere::isOnEdge(double xx, double yy, double& angle) const
{
  try
  {
    double dx = distance(xx + DELTA, itsXXDelta);
    double dy = distance(yy + DELTA, itsYYDelta);

    double r2 = (dx * dx) + (dy * dy);
    double dist = distance(r2, itsRadius2);
    // printf(" -- OnEdge %f,%f (%f,%f)  %f %f   %f\n", xx, yy, itsXXDelta, itsYYDelta, r2,
    // itsRadius2, dist);

    if (dist < 10.0)
    {
      if (xx >= itsXX && yy >= itsYY)
      {
        angle = asin(dy / itsRadius);
        return true;
      }

      if (xx < itsXX && yy >= itsYY)
      {
        angle = PI - asin(dy / itsRadius);
        return true;
      }

      if (xx < itsXX && yy < itsYY)
      {
        angle = PI + asin(dy / itsRadius);
        return true;
      }

      if (xx >= itsXX && yy < itsYY)
      {
        angle = PI2 - asin(dy / itsRadius);
        return true;
      }
    }

    return false;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

bool Shape_sphere::isOnEdge(double xx, double yy) const
{
  try
  {
    double dx = distance(xx + DELTA, itsXXDelta);
    double dy = distance(yy + DELTA, itsYYDelta);

    double r2 = (dx * dx) + (dy * dy);
    double dist = distance(r2, itsRadius2);
    // printf(" -- OnEdge %f,%f (%f,%f)  %f %f   %f\n", xx, yy, itsXXDelta, itsYYDelta, r2,
    // itsRadius2, dist);

    return (dist < 10.0);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRLinearRing* Shape_sphere::makeRing(double theMaximumSegmentLength) const
{
  try
  {
    auto* ring = new OGRLinearRing;
    double xx = 0;
    double yy = 0;
    getLatLonPointByAngle(0, xx, yy);
    ring->addPoint(xx, yy);

    double angle = PI2 - itsBorderAngleStep;
    while (angle > 0)
    {
      xx = 0;
      yy = 0;
      getLatLonPointByAngle(angle, xx, yy);
      ring->addPoint(xx, yy);
      angle = angle - itsBorderAngleStep;
    }

    getLatLonPointByAngle(0, xx, yy);
    ring->addPoint(xx, yy);

    if (theMaximumSegmentLength > 0)
      ring->segmentize(theMaximumSegmentLength);

    return ring;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRLineString* Shape_sphere::makeLineRing(double theMaximumSegmentLength) const
{
  try
  {
    auto* ring = new OGRLineString;

    double xx = 0;
    double yy = 0;
    getLatLonPointByAngle(0, xx, yy);
    ring->addPoint(xx, yy);

    double angle = PI2 - itsBorderAngleStep;
    while (angle > 0)
    {
      xx = 0;
      yy = 0;
      getLatLonPointByAngle(angle, xx, yy);
      ring->addPoint(xx, yy);
      angle = angle - itsBorderAngleStep;
    }

    if (theMaximumSegmentLength > 0)
      ring->segmentize(theMaximumSegmentLength);

    getLatLonPointByAngle(0, xx, yy);
    ring->addPoint(xx, yy);

    return ring;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRLinearRing* Shape_sphere::makeHole(double theMaximumSegmentLength) const
{
  try
  {
    OGRLinearRing* ring = makeRing(theMaximumSegmentLength);
    ring->reversePoints();
    return ring;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

namespace
{
// Distance of point p from the segment a-b
double segment_distance(double px, double py, double ax, double ay, double bx, double by)
{
  const double dx = bx - ax;
  const double dy = by - ay;
  const double len2 = dx * dx + dy * dy;
  double t = 0;
  if (len2 > 0)
    t = std::max(0.0, std::min(1.0, ((px - ax) * dx + (py - ay) * dy) / len2));
  return std::hypot(px - ax - t * dx, py - ay - t * dy);
}

// Project points in place in one call, failing if any of them fails
void project_points(OGRCoordinateTransformation* transformation,
                    std::vector<double>& x,
                    std::vector<double>& y)
{
  if (x.empty())
    return;
  projected_points.fetch_add(x.size(), std::memory_order_relaxed);
  std::vector<int> success(x.size(), 0);
  if (transformation->Transform(x.size(), x.data(), y.data(), nullptr, success.data()) == 0 ||
      std::find(success.begin(), success.end(), 0) != success.end())
    throw Fmi::Exception(BCP, "Failed to project a point to be clipped by a sphere");
}

// A point of an edge at parameter t, projected to the plane
struct Sample
{
  double x;
  double y;
};

struct EdgeDensifier
{
  OGRCoordinateTransformation* transformation;
  double cx;  // centre of the circle in the plane
  double cy;
  double radius;     // radius of the circle in the plane
  double tolerance;  // allowed deviation of a projected edge from the true edge
  double lon1;       // edge start and extent in longitude/latitude
  double lat1;
  double dlon;
  double dlat;
  OGRLineString* result;

  // Add the points strictly between t0 and t1 needed near the circle for the projected edge to
  // follow the true edge within the tolerance. The deviation is estimated at the midpoint and the
  // quarter points (q1, m, q3, projected by the caller), since the projected edge may also be
  // S-shaped (for example through the centre); a part which stays inside or outside the circle
  // even when allowing for twice that deviation is not split. The halves reuse the quarter points
  // as their midpoints, so a split projects only their four new quarter points, in one call.
  void densify(double t0,
               const Sample& p0,
               double t1,
               const Sample& p1,
               const Sample& q1,
               const Sample& m,
               const Sample& q3,
               int depth) const
  {
    double deviation = 0;
    for (const auto& q : {q1, q3})
      deviation = std::max(deviation, segment_distance(q.x, q.y, p0.x, p0.y, p1.x, p1.y));
    deviation = std::max(deviation, segment_distance(m.x, m.y, p0.x, p0.y, p1.x, p1.y));
    // Only a part which may cross the circle is split: the intersections are what the clipper
    // needs, the parts entirely inside or outside are kept or dropped as they are.
    const double farthest =
        std::max(std::hypot(p0.x - cx, p0.y - cy), std::hypot(p1.x - cx, p1.y - cy));
    if (deviation <= tolerance || farthest + 2 * deviation < radius ||
        segment_distance(cx, cy, p0.x, p0.y, p1.x, p1.y) - 2 * deviation > radius)
      return;

    const double tm = 0.5 * (t0 + t1);
    // The halves would not be divided further
    if (depth + 1 > 40)
    {
      result->addPoint(m.x, m.y);
      return;
    }

    std::vector<double> x;
    std::vector<double> y;
    for (double t : {t0 + 0.25 * (tm - t0),
                     t0 + 0.75 * (tm - t0),
                     tm + 0.25 * (t1 - tm),
                     tm + 0.75 * (t1 - tm)})
    {
      x.push_back(lon1 + t * dlon);
      y.push_back(lat1 + t * dlat);
    }
    project_points(transformation, x, y);

    densify(t0, p0, tm, m, Sample{x[0], y[0]}, q1, Sample{x[1], y[1]}, depth + 1);
    result->addPoint(m.x, m.y);
    densify(tm, m, t1, p1, Sample{x[2], y[2]}, q3, Sample{x[3], y[3]}, depth + 1);
  }
};
}  // namespace

// Whether EdgeDensifier::densify may add points to a projected edge from p0 to p1, which is a
// straight line of the given extent in longitude/latitude (degrees). densify adds none if the
// sampled deviation d of the curve from the edge satisfies farthest + 2d < radius or
// distance(centre, edge) - 2d > radius. Every point of the curve is within S/2 of an end point,
// where S is the length of the curve in the plane, so d <= S/2, and the edge needs no samples if
// those conditions hold with S in place of 2d. S is bounded above by the length on the ellipsoid
// (at most 6400 km per radian of the extent) times the largest scale of the projection along
// the curve. The azimuthal equidistant projection keeps the distances from the centre, its scale
// is at most rho / (R sin(rho / R)) at distance rho, and the curve is at most its length on the
// ellipsoid farther than its start. A 10% margin covers the ellipsoid; near the antipode the
// edge is always sampled.

namespace
{
bool may_need_points(double cx,
                     double cy,
                     double radius,
                     double x0,
                     double y0,
                     double x1,
                     double y1,
                     double dlon,
                     double dlat)
{
  const double geodesic = 6400000 * std::hypot(dlon, dlat) * PI / 180;
  const double rho = std::max(std::hypot(x0 - cx, y0 - cy), std::hypot(x1 - cx, y1 - cy));
  const double angle = (rho + geodesic) / 6356752;  // the polar radius gives the largest angle
  if (angle > 2.5)
    return true;
  const double scale = (angle < 1e-6 ? 1 : angle / sin(angle));
  const double length = 1.1 * scale * geodesic;
  const double edge_distance = segment_distance(cx, cy, x0, y0, x1, y1);
  return !(rho + length < radius || edge_distance - length > radius);
}
}  // namespace

// Project a line given in longitude/latitude to the azimuthal equidistant plane of the sphere.
// The edges are straight lines in longitude/latitude, so points are added along them where
// needed for the projected edges to follow them (an edge whose longitudes differ by over 180
// degrees goes over the antimeridian, as a straight line in the plane does). The vertices are
// projected in one call, then the first samples of the edges which may need points in another.

OGRLineString* Shape_sphere::project(const OGRLineString& theLine, OGRLineString* theResult) const
{
  const int n = theLine.getNumPoints();
  if (n == 0)
    return theResult;

  EdgeDensifier densifier{transformation,
                          itsXX,
                          itsYY,
                          itsRadius,
                          itsRadius * (1 - cos(itsBorderAngleStep / 2)) / 10,
                          0,
                          0,
                          0,
                          0,
                          theResult};

  // The longitude extents of the edges, going over the antimeridian if shorter
  auto dlon = [&theLine](int i)
  {
    double d = theLine.getX(i) - theLine.getX(i - 1);
    if (d > 180)
      d -= 360;
    else if (d < -180)
      d += 360;
    return d;
  };

  // The vertices in one call
  std::vector<double> x(n);
  std::vector<double> y(n);
  for (int i = 0; i < n; i++)
  {
    x[i] = theLine.getX(i);
    y[i] = theLine.getY(i);
  }
  project_points(transformation, x, y);

  // The quarter points and the midpoints of the edges which may need points added, in one call.
  // An edge needs none if it stays inside or outside the circle by its own projected length,
  // see may_need_points.
  std::vector<int> first_sample(n, -1);
  std::vector<double> sx;
  std::vector<double> sy;
  for (int i = 1; i < n; i++)
  {
    const double lon1 = theLine.getX(i - 1);
    const double lat1 = theLine.getY(i - 1);
    const double d = dlon(i);
    const double dlat = theLine.getY(i) - lat1;
    if (!may_need_points(itsXX, itsYY, itsRadius, x[i - 1], y[i - 1], x[i], y[i], d, dlat))
      continue;
    first_sample[i] = static_cast<int>(sx.size());
    for (double t : {0.25, 0.5, 0.75})
    {
      sx.push_back(lon1 + t * d);
      sy.push_back(lat1 + t * dlat);
    }
  }
  project_points(transformation, sx, sy);

  theResult->addPoint(x[0], y[0]);

  for (int i = 1; i < n; i++)
  {
    const int k = first_sample[i];
    if (k >= 0)
    {
      densifier.lon1 = theLine.getX(i - 1);
      densifier.lat1 = theLine.getY(i - 1);
      densifier.dlon = dlon(i);
      densifier.dlat = theLine.getY(i) - densifier.lat1;
      densifier.densify(0,
                        Sample{x[i - 1], y[i - 1]},
                        1,
                        Sample{x[i], y[i]},
                        Sample{sx[k], sy[k]},
                        Sample{sx[k + 1], sy[k + 1]},
                        Sample{sx[k + 2], sy[k + 2]},
                        0);
    }
    theResult->addPoint(x[i], y[i]);
  }
  return theResult;
}

OGRPolygon* Shape_sphere::project(const OGRPolygon& thePolygon) const
{
  std::unique_ptr<OGRPolygon> ret(new OGRPolygon);
  for (int i = 0, n = thePolygon.getNumInteriorRings() + 1; i < n; i++)
  {
    const auto* ring = (i == 0 ? thePolygon.getExteriorRing() : thePolygon.getInteriorRing(i - 1));
    if (ring == nullptr)
      continue;
    ret->addRingDirectly(static_cast<OGRLinearRing*>(project(*ring, new OGRLinearRing)));
  }
  return ret.release();
}

int Shape_sphere::cut(const OGRLineString* theGeom, ShapeClipper& theClipper, bool exterior) const
{
  try
  {
    if (theGeom == nullptr || theGeom->getNumPoints() < 1)
      return 0;

    std::vector<OGRLineString*> lines;
    // Clip in the azimuthal equidistant projection, where the shape is a planar circle
    std::unique_ptr<OGRLineString> projected(project(*theGeom, new OGRLineString));
    const int position =
        CirclePolygonClipper::clipLine(*projected, itsXX, itsYY, itsRadius, false, lines);
    for (auto* li : lines)
      if (li->transform(reverseTransformation) != OGRERR_NONE)
      {
        for (auto* l : lines)
          delete l;
        throw Fmi::Exception(BCP, "Failed to project the line clipped by a sphere");
      }

    if (exterior && Shape::all_only_outside(position))
    {
      if (!theClipper.getKeepInsideFlag())
      {
        for (auto* li : lines)
          delete li;
        return position;
      }
    }

    for (auto* li : lines)
      theClipper.add(li, exterior);

    return position;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

int Shape_sphere::clip(const OGRLineString* theGeom, ShapeClipper& theClipper, bool exterior) const
{
  try
  {
    if (theGeom == nullptr || theGeom->getNumPoints() < 1)
      return 0;

    std::vector<OGRLineString*> lines;
    // Clip in the azimuthal equidistant projection, where the shape is a planar circle
    std::unique_ptr<OGRLineString> projected(project(*theGeom, new OGRLineString));
    const int position =
        CirclePolygonClipper::clipLine(*projected, itsXX, itsYY, itsRadius, true, lines);
    for (auto* li : lines)
      if (li->transform(reverseTransformation) != OGRERR_NONE)
      {
        for (auto* l : lines)
          delete l;
        throw Fmi::Exception(BCP, "Failed to project the line clipped by a sphere");
      }

    if (!exterior && Shape::all_only_inside(position))
    {
      if (theClipper.getKeepInsideFlag())
      {
        for (auto* li : lines)
          delete li;
        return position;
      }
    }

    for (auto* li : lines)
      theClipper.add(li, exterior);

    return position;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

bool Shape_sphere::isInsideRing(const OGRLinearRing& theRing) const
{
  try
  {
    Shape_sphere sphere(itsX, itsY, itsRadius - 0.0001);

    uint points = 36;
    double step = 2 * PI / (double)points;
    double angle = 0;
    for (uint t = 0; t < points; t++)
    {
      double xx = 0;
      double yy = 0;
      sphere.getLatLonPointByAngle(angle, xx, yy);
      if (!OGR::inside(theRing, xx, yy))
        return false;

      angle = angle + step;
    }
    return true;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

bool Shape_sphere::isRingInside(const OGRLinearRing& theRing) const
{
  try
  {
    int n = theRing.getNumPoints();
    if (n < 1)
      return false;

    for (int i = 0; i < n; ++i)
    {
      double x = theRing.getX(i);
      double y = theRing.getY(i);

      auto pos = getPosition(x, y);

      if (pos == Position::Outside)
        return false;

      if (pos == Position::Inside)
        return true;
    }

    return false;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Search for matching line segment clockwise (clipping)
 */
// ----------------------------------------------------------------------

// ----------------------------------------------------------------------
/*!
 * \brief Search for matching line segment counter-clockwise (cutting)
 */
// ----------------------------------------------------------------------

void Shape_sphere::getMetricCoordinates(double lon, double lat, double& x, double& y) const
{
  try
  {
    x = lon;
    y = lat;
    transformation->Transform(1, &x, &y);
    // printf("** COORD %f,%f => %f,%f\n",lon,lat,x,y);
  }
  catch (...)
  {
    throw Fmi::Exception(BCP, "Operation failed!", nullptr);
  }
}

void Shape_sphere::getLatLonCoordinates(double x, double y, double& lon, double& lat) const
{
  try
  {
    lon = x;
    lat = y;
    reverseTransformation->Transform(1, &lon, &lat);
    // printf("LATCOORD %f,%f => %f,%f\n",x,y,lon,lat);
  }
  catch (...)
  {
    throw Fmi::Exception(BCP, "Operation failed!", nullptr);
  }
}

void Shape_sphere::print(std::ostream& stream)
{
  try
  {
    stream << "Shape_cirle\n";
    stream << "- itsX           = " << itsX << "\n";
    stream << "- itsY           = " << itsY << "\n";
    stream << "- itsRadius      = " << itsRadius << "\n";
    stream << "- itsXXMin       = " << itsXXMin << "\n";
    stream << "- itsYYMin       = " << itsYYMin << "\n";
    stream << "- itsXXMax       = " << itsXXMax << "\n";
    stream << "- itsXYMax       = " << itsYYMax << "\n";
    stream << "- itsBorderStep  = " << itsBorderStep << "\n";
  }
  catch (...)
  {
    throw Fmi::Exception(BCP, "Operation failed!", nullptr);
  }
}

// The arcs are added in the projection with the angle step of makeRing, or a smaller one if a
// maximum segment length is given: it is in degrees, the units of the input and the result, and
// the arc segments must be at most that long in longitude/latitude after the projection back.
// The input edges are straight in longitude/latitude, see project().
void Shape_sphere::clipPolygon(const OGRPolygon& thePolygon,
                               GeometryBuilder& theBuilder,
                               double theMaximumSegmentLength,
                               bool keep_inside) const
{
  try
  {
    std::unique_ptr<OGRPolygon> projected(project(thePolygon));

    double step = itsBorderAngleStep;
    if (theMaximumSegmentLength > 0)
    {
      // The largest length in longitude/latitude of the circle per radian, sampled at the
      // default step. A chord is at most as long as its arc, which is at most this rate times
      // the angle; the rate changes little within a step, so a 10% margin covers sampling.
      const int n = static_cast<int>(std::lround(2 * PI / itsBorderAngleStep));
      std::vector<double> x(n + 1);
      std::vector<double> y(n + 1);
      for (int i = 0; i <= n; i++)
      {
        x[i] = itsXX + itsRadius * cos(2 * PI * i / n);
        y[i] = itsYY + itsRadius * sin(2 * PI * i / n);
      }
      if (reverseTransformation->Transform(n + 1, x.data(), y.data()) == 0)
        throw Fmi::Exception(BCP, "Failed to project the sphere back to longitude/latitude");
      double rate = 0;
      for (int i = 0; i < n; i++)
      {
        double dx = std::abs(x[i + 1] - x[i]);
        if (dx > 180)
          dx = 360 - dx;
        rate = std::max(rate, std::hypot(dx, y[i + 1] - y[i]) / (2 * PI / n));
      }
      if (rate > 0)
        step = std::min(step, 0.9 * theMaximumSegmentLength / rate);
    }

    GeometryBuilder builder;
    CirclePolygonClipper::clip(*projected, builder, itsXX, itsYY, itsRadius, step, 0, keep_inside);
    std::unique_ptr<OGRGeometry> result(builder.build());
    if (result == nullptr || result->IsEmpty() != 0)
      return;
    if (result->transform(reverseTransformation) != OGRERR_NONE)
      throw Fmi::Exception(BCP, "Failed to project the polygon clipped by a sphere");

    if (const auto* poly = dynamic_cast<const OGRPolygon*>(result.get()))
      theBuilder.add(poly->clone());
    else if (auto* coll = dynamic_cast<OGRGeometryCollection*>(result.get()))
    {
      for (int i = 0, n = coll->getNumGeometries(); i < n; i++)
        if (const auto* p = dynamic_cast<const OGRPolygon*>(coll->getGeometryRef(i)))
          theBuilder.add(p->clone());
    }
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

}  // namespace Fmi
