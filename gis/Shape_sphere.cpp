#include "Shape_sphere.h"
#include "CirclePolygonClipper.h"
#include "GeometryBuilder.h"
#include "OGR.h"
#include "ShapeClipper.h"
#include <macgyver/Exception.h>
#include <sys/types.h>
#include <algorithm>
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

  void project(double t, double& x, double& y) const
  {
    x = lon1 + t * dlon;
    y = lat1 + t * dlat;
    if (transformation->Transform(1, &x, &y) == 0)
      throw Fmi::Exception(BCP, "Failed to project a point to be clipped by a sphere");
  }

  // Add the points strictly between t0 and t1 needed near the circle for the projected edge to
  // follow the true edge within the tolerance. The deviation is estimated at the midpoint and the
  // quarter points, since the projected edge may also be S-shaped (for example through the
  // centre); a part which stays inside or outside the circle even when allowing for twice that
  // deviation is not split.
  void densify(double t0, double x0, double y0, double t1, double x1, double y1, int depth) const
  {
    if (depth > 40)
      return;
    double deviation = 0;
    for (double f : {0.25, 0.75})
    {
      double x = 0;
      double y = 0;
      project(t0 + f * (t1 - t0), x, y);
      deviation = std::max(deviation, segment_distance(x, y, x0, y0, x1, y1));
    }
    const double tm = 0.5 * (t0 + t1);
    double xm = 0;
    double ym = 0;
    project(tm, xm, ym);
    deviation = std::max(deviation, segment_distance(xm, ym, x0, y0, x1, y1));
    // Only a part which may cross the circle is split: the intersections are what the clipper
    // needs, the parts entirely inside or outside are kept or dropped as they are.
    const double farthest = std::max(std::hypot(x0 - cx, y0 - cy), std::hypot(x1 - cx, y1 - cy));
    if (deviation <= tolerance || farthest + 2 * deviation < radius ||
        segment_distance(cx, cy, x0, y0, x1, y1) - 2 * deviation > radius)
      return;
    densify(t0, x0, y0, tm, xm, ym, depth + 1);
    result->addPoint(xm, ym);
    densify(tm, xm, ym, t1, x1, y1, depth + 1);
  }
};
}  // namespace

// Project a line given in longitude/latitude to the azimuthal equidistant plane of the sphere.
// The edges are straight lines in longitude/latitude, so points are added along them where
// needed for the projected edges to follow them (an edge whose longitudes differ by over 180
// degrees goes over the antimeridian, as a straight line in the plane does).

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

  double x0 = 0;
  double y0 = 0;
  densifier.lon1 = theLine.getX(0);
  densifier.lat1 = theLine.getY(0);
  densifier.project(0, x0, y0);
  theResult->addPoint(x0, y0);

  for (int i = 1; i < n; i++)
  {
    densifier.lon1 = theLine.getX(i - 1);
    densifier.lat1 = theLine.getY(i - 1);
    densifier.dlon = theLine.getX(i) - densifier.lon1;
    densifier.dlat = theLine.getY(i) - densifier.lat1;
    if (densifier.dlon > 180)
      densifier.dlon -= 360;
    else if (densifier.dlon < -180)
      densifier.dlon += 360;
    double x1 = theLine.getX(i);
    double y1 = theLine.getY(i);
    if (transformation->Transform(1, &x1, &y1) == 0)
      throw Fmi::Exception(BCP, "Failed to project a point to be clipped by a sphere");
    densifier.densify(0, x0, y0, 1, x1, y1, 0);
    theResult->addPoint(x1, y1);
    x0 = x1;
    y0 = y1;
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
