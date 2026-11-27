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
double angleDistance_cw(double a, double b)
{
  try
  {
    if (b <= a)
      return (a - b);

    return (PI2 - (b - a));
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

double angleDistance_ccw(double a, double b)
{
  try
  {
    if (a <= b)
      return (b - a);

    return (PI2 - (a - b));
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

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

// The angle difference for connecting the end points of the current line, or the given
// default if the difference is not positive
double end_connection_angle_diff(double angle1, double angle2, double defaultDiff)
{
  double angleDiff = angle1 - angle2;

  if (angleDiff > PI && angle2 < angle1)
    angleDiff = PI2 - angleDiff;

  if (angleDiff < -PI)
    angleDiff = PI2 + angleDiff;

  if (angleDiff > 0)
    return angleDiff;
  return defaultDiff;
}

// Test whether both segment end points are beyond the same side of the bounding box
bool both_beyond_bbox(
    double aX, double aY, double bX, double bY, double xmin, double ymin, double xmax, double ymax)
{
  return ((aX < xmin && bX < xmin) || (aX > xmax && bX > xmax) || (aY < ymin && bY < ymin) ||
          (aY > ymax && bY > ymax));
}

// Test whether the intersection points are both outside the bounding box of the segment
bool intersections_outside_segment(double aX,
                                   double aY,
                                   double bX,
                                   double bY,
                                   double pX1,
                                   double pY1,
                                   double pX2,
                                   double pY2)
{
  return (std::max(aX, bX) < std::min(pX1, pX2) || std::max(aY, bY) < std::min(pY1, pY2) ||
          std::min(aX, bX) > std::max(pX1, pX2) || std::min(aY, bY) > std::max(pY1, pY2));
}

// Replace the first intersection point by the second one if it is nearer to the given point
void select_nearer_intersection(
    double x, double y, double &pX1, double &pY1, double pX2, double pY2)
{
  double px1 = pX1 - x;
  double py1 = pY1 - y;
  double px2 = pX2 - x;
  double py2 = pY2 - y;
  double dp1 = px1 * px1 + py1 * py1;
  double dp2 = px2 * px2 + py2 * py2;

  if (dp2 < dp1)
  {
    pX1 = pX2;
    pY1 = pY2;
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

int Shape_sphere::getLineIntersectionPoints(double aX,
                                            double aY,
                                            double bX,
                                            double bY,
                                            double& pX1,
                                            double& pY1,
                                            double& pX2,
                                            double& pY2) const
{
  try
  {
    // printf("Intersection %f,%f,%f,%f   %f,%f r=%f\n", aX, aY, bX, bY, centerX, centerY, radius);

    // Fast checks before more detailed x calculations. Checking if the both
    // end points on the same side of the ring (=> No intersection)

    if (both_beyond_bbox(aX, aY, bX, bY, itsXXMin, itsYYMin, itsXXMax, itsYYMax))
      return 0;

    // Shifting coordinates so that they are all positive numbers, because
    // formulas does not necessary work if there are positive and negative
    // coordinates. Making better formulas might make this faster.

    aX = aX + DELTA;
    aY = aY + DELTA;
    bX = bX + DELTA;
    bY = bY + DELTA;

    double baX = bX - aX;
    double baY = bY - aY;

    if (baX > -0.0001 && baX < 0.0001 && baY > -0.0001 && baY < 0.0001)
    {
      // Both end points are almost the same (=> same point, not a line). If the end points
      // are on different sides of the edge the line must still enter or exit: use the outside
      // point moved onto the edge as the intersection point.
      const double adx = aX - itsXXDelta;
      const double ady = aY - itsYYDelta;
      const double bdx = bX - itsXXDelta;
      const double bdy = bY - itsYYDelta;
      const bool aInside = (adx * adx + ady * ady <= itsRadius2);
      const bool bInside = (bdx * bdx + bdy * bdy <= itsRadius2);
      if (aInside == bInside)
        return 5;

      const double ox = (aInside ? bdx : adx);
      const double oy = (aInside ? bdy : ady);
      const double scale = itsRadius / sqrt(ox * ox + oy * oy);
      pX1 = itsXX + ox * scale;
      pY1 = itsYY + oy * scale;
      return (aInside ? 2 : 3);
    }

    double caX = itsXXDelta - aX;
    double caY = itsYYDelta - aY;
    double cbX = itsXXDelta - bX;
    double cbY = itsYYDelta - bY;

    double ar2 = (caX * caX) + (caY * caY);
    double br2 = (cbX * cbX) + (cbY * cbY);

    // Both endpoint are inside the sphere
    if (ar2 <= itsRadius2 && br2 <= itsRadius2)
      return 1;

    double abDist2 = baX * baX + baY * baY;
    double bBy2 = baX * caX + baY * caY;
    double c = ar2 - itsRadius2;
    double pBy2 = bBy2 / abDist2;
    double q = c / abDist2;
    double d = pBy2 * pBy2 - q;

    if (d < 0)  // No intersection points
      return 0;

    if (d == 0)  // One intersection point (= tangent). We can ignore it.
      return 0;

    double tmpSqrt = sqrt(d);
    double abScalingFactor1 = -pBy2 + tmpSqrt;
    double abScalingFactor2 = -pBy2 - tmpSqrt;

    // Intersection points:

    pX1 = aX - baX * abScalingFactor1;
    pY1 = aY - baY * abScalingFactor1;
    pX2 = aX - baX * abScalingFactor2;
    pY2 = aY - baY * abScalingFactor2;

    if (std::isnan(pX1) || std::isnan(pY1) || std::isnan(pX2) || std::isnan(pY2))
      return 0;

    if (intersections_outside_segment(aX, aY, bX, bY, pX1, pY1, pX2, pY2))
      return 0;

    if (ar2 <= itsRadius2 && br2 > itsRadius2)
    {
      // The first endpoint is inside the circle

      select_nearer_intersection(bX, bY, pX1, pY1, pX2, pY2);
      pX1 = pX1 - DELTA;
      pY1 = pY1 - DELTA;
      return 2;
    }

    if (ar2 > itsRadius2 && br2 <= itsRadius2)
    {
      // The second endpoint is inside the circle

      select_nearer_intersection(aX, aY, pX1, pY1, pX2, pY2);
      pX1 = pX1 - DELTA;
      pY1 = pY1 - DELTA;
      return 3;
    }

    double distX = pX1 - pX2;
    double distY = pY1 - pY2;

    double dd = (distX) * (distX) + (distY) * (distY);
    if (dd > abDist2)
    {
      // Both points are on the same side of the sphere
      // printf("Same side %f %f\n",dd,a);
      return 6;
    }

    if (dd < 0.0001)
    {
      // Both intersection points are so close that they are in practice the same point
      return 7;
    }

    if ((pX1 < pX2 && aX > bX) || (pX1 == pX2 && pY1 < pY2 && aY > bY))
    {
      double tX = pX1;
      double tY = pY1;
      pX1 = pX2 - DELTA;
      pY1 = pY2 - DELTA;
      pX2 = tX - DELTA;
      pY2 = tY - DELTA;

      return 4;
    }

    pX1 = pX1 - DELTA;
    pY1 = pY1 - DELTA;
    pX2 = pX2 - DELTA;
    pY2 = pY2 - DELTA;

    return 4;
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

int Shape_sphere::cut(const OGRLineString* theGeom, ShapeClipper& theClipper, bool exterior) const
{
  try
  {
    if (theGeom == nullptr)
      return 0;

    int n = theGeom->getNumPoints();
    if (n < 1)
      return 0;

    std::vector<OGRLineString*> lines;

    const OGRLineString& g = *theGeom;
    auto* line = new OGRLineString();
    double xA = g.getX(0);
    double yA = g.getY(0);
    double xxA = xA;
    double yyA = xA;

    getMetricCoordinates(xA, yA, xxA, yyA);

    auto posA = getPositionByMetricCoordinates(xxA, yyA);
    auto position = posA;

    if (posA == Position::Outside)
      line->addPoint(xA, yA);

    for (int i = 1; i < n; i++)
    {
      double xB = g.getX(i);
      double yB = g.getY(i);
      double xxB = xB;
      double yyB = yB;
      getMetricCoordinates(xB, yB, xxB, yyB);

      auto posB = getPositionByMetricCoordinates(xxB, yyB);
      position |= posB;

      double pX1 = 0;
      double pY1 = 0;
      double pX2 = 0;
      double pY2 = 0;
      int res = getLineIntersectionPoints(xxA, yyA, xxB, yyB, pX1, pY1, pX2, pY2);
      // printf("getLineIntersectionPoints(%f,%f,%f,%f  %f,%f,%f,%f  %f,%f,%f,%f) = %d\n",xA, yA,
      // xB, yB, xxA, yyA, xxB, yyB, pX1, pY1, pX2, pY2,res);

      switch (res)
      {
        case 0:  // Both points are outside
          line->addPoint(xB, yB);
          break;

        case 2:  // The first point is inside, the second point is outside
          if (round(pX1) != round(xxB) || round(pY1) != round(yyB))
          {
            getLatLonCoordinates(pX1, pY1, pX1, pY1);
            line->addPoint(pX1, pY1);
          }

          line->addPoint(xB, yB);
          break;

        case 3:  // The first point is outside, the second point is inside
          getLatLonCoordinates(pX1, pY1, pX1, pY1);
          line->addPoint(pX1, pY1);
          lines.push_back(line);
          // theClipper.add(line, exterior);

          line = new OGRLineString();
          break;

        case 4:  // Both end point are outside, but the line intersects with the sphere
          position |= Position::Outside | Position::Inside;
          getLatLonCoordinates(pX1, pY1, pX1, pY1);
          line->addPoint(pX1, pY1);
          lines.push_back(line);
          // theClipper.add(line, exterior);

          line = new OGRLineString();
          getLatLonCoordinates(pX2, pY2, pX2, pY2);
          line->addPoint(pX2, pY2);
          if (pX2 != xB || pY2 != yB)
            line->addPoint(xB, yB);
          break;
        default:
          break;
      }

      xxA = xxB;
      yyA = yyB;
    }

    if (line->getNumPoints() > 0)
    {
      lines.push_back(line);
      // theClipper.add(line, exterior);
    }
    else
    {
      delete line;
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
    if (theGeom == nullptr)
      return 0;

    int n = theGeom->getNumPoints();
    if (n < 1)
      return 0;

    std::vector<OGRLineString*> lines;
    const OGRLineString& g = *theGeom;
    auto* line = new OGRLineString();
    double xA = g.getX(0);
    double yA = g.getY(0);
    double xxA = xA;
    double yyA = xA;

    getMetricCoordinates(xA, yA, xxA, yyA);

    auto posA = getPositionByMetricCoordinates(xxA, yyA);
    auto position = posA;

    if (posA == Position::Inside)
      line->addPoint(xA, yA);

    for (int i = 1; i < n; i++)
    {
      // Establish initial position

      double xB = g.getX(i);
      double yB = g.getY(i);
      double xxB = xB;
      double yyB = yB;
      getMetricCoordinates(xB, yB, xxB, yyB);

      auto posB = getPositionByMetricCoordinates(xxB, yyB);

      position |= posB;

      double pX1 = 0;
      double pY1 = 0;
      double pX2 = 0;
      double pY2 = 0;
      int res = getLineIntersectionPoints(xxA, yyA, xxB, yyB, pX1, pY1, pX2, pY2);
      // printf("getLineIntersectionPoints(%f,%f,%f,%f  %f,%f,%f,%f  %f,%f,%f,%f) = %d\n",xA, yA,
      // xB, yB, xxA, yyA, xxB, yyB, pX1, pY1, pX2, pY2,res);

      switch (res)
      {
        case 1:  // Both points are inside
          line->addPoint(xB, yB);
          break;

        case 2:  // The first point is inside, the second point is outside
          getLatLonCoordinates(pX1, pY1, pX1, pY1);
          line->addPoint(pX1, pY1);
          lines.push_back(line);
          // theClipper.add(line, exterior);
          line = new OGRLineString();
          break;

        case 3:  // The first point is outside, the second point is inside
          getLatLonCoordinates(pX1, pY1, pX1, pY1);
          if (pX1 != xB || pY1 != yB)
            line->addPoint(pX1, pY1);

          line->addPoint(xB, yB);
          break;

        case 4:  // Both end point are outside, but the line intersects with the sphere
          position |= Position::Outside | Position::Inside;
          getLatLonCoordinates(pX1, pY1, pX1, pY1);
          getLatLonCoordinates(pX2, pY2, pX2, pY2);
          line->addPoint(pX1, pY1);
          line->addPoint(pX2, pY2);
          lines.push_back(line);
          // theClipper.add(line, exterior);
          line = new OGRLineString();
          break;
        default:
          break;
      }

      xxA = xxB;
      yyA = yyB;
    }

    if (line->getNumPoints() > 0)
    {
      lines.push_back(line);
      // theClipper.add(line, exterior);
    }
    else
    {
      delete line;
    }

    if (!exterior && Shape::all_only_inside(position))
    {
      if (theClipper.getKeepInsideFlag())
      {
        // This is a hole and it is inside the clipping area. The current
        // hole is added later (i.e. if we add it here then we have two holes).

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
 * \brief The angle of a point on the edge of the shape, false if the point is not on the edge
 *
 * The functions edgeAngle, searchLimit and angleDifference define how the next line along
 * the edge is searched for. ShapeClipper uses them to find the line from sorted angles
 * when there are many lines, the result must be the same as from search_cw and search_ccw.
 */
// ----------------------------------------------------------------------

bool Shape_sphere::edgeAngle(double x, double y, double &angle) const
{
  double xx = x;
  double yy = y;
  getMetricCoordinates(x, y, xx, yy);
  return isOnEdge(xx, yy, angle);
}

// ----------------------------------------------------------------------
/*!
 * \brief The angle difference a line must be below to be chosen
 *
 * Sometimes the best option is to connect the end points of the current line, which
 * starts from x2,y2 and ends at angle1.
 */
// ----------------------------------------------------------------------

double Shape_sphere::searchLimit(bool cw, double angle1, double x2, double y2) const
{
  double bestAngleDiff = 1000;
  double angle2 = 0;

  if (!edgeAngle(x2, y2, angle2))
    return bestAngleDiff;

  if (cw)
    return end_connection_angle_diff(angle1, angle2, bestAngleDiff);

  double angleDiff = angle2 - angle1;
  if (angleDiff > PI && angle2 < angle1)
    angleDiff = PI2 - angleDiff;

  if (angleDiff < -PI)
    angleDiff = PI2 + angleDiff;

  return angleDiff;
}

// ----------------------------------------------------------------------
/*!
 * \brief The angle to travel along the edge from angle1 to angle2 in the given direction
 */
// ----------------------------------------------------------------------

double Shape_sphere::angleDifference(bool cw, double angle1, double angle2)
{
  if (cw)
  {
    if (angle2 > angle1)
      return PI2 - (angle2 - angle1);
    return angle1 - angle2;
  }
  if (angle2 < angle1)
    return PI2 - (angle1 - angle2);
  return angle2 - angle1;
}

// ----------------------------------------------------------------------
/*!
 * \brief Search for the next line in the given direction by studying all the lines
 */
// ----------------------------------------------------------------------

LineIterator Shape_sphere::search(bool cw,
                                  std::list<OGRLineString *> &lines,
                                  double x1,
                                  double y1,
                                  double &x2,
                                  double &y2) const
{
  try
  {
    auto best = lines.end();
    double angle1 = 0;

    if (!edgeAngle(x1, y1, angle1))
      return best;

    double bestAngleDiff = searchLimit(cw, angle1, x2, y2);

    for (auto iter = lines.begin(); iter != lines.end(); ++iter)
    {
      const double x = (*iter)->getX(0);
      const double y = (*iter)->getY(0);
      double angle2 = 0;

      if (edgeAngle(x, y, angle2))
      {
        const double angleDiff = angleDifference(cw, angle1, angle2);
        if (angleDiff < bestAngleDiff)
        {
          x2 = x;
          y2 = y;
          best = iter;
          bestAngleDiff = angleDiff;
        }
      }
    }
    return best;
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

LineIterator Shape_sphere::search_cw(OGRLinearRing * /* ring */,
                                     std::list<OGRLineString *> &lines,
                                     double x1,
                                     double y1,
                                     double &x2,
                                     double &y2) const
{
  return search(true, lines, x1, y1, x2, y2);
}

// ----------------------------------------------------------------------
/*!
 * \brief Search for matching line segment counter-clockwise (cutting)
 */
// ----------------------------------------------------------------------

LineIterator Shape_sphere::search_ccw(OGRLinearRing * /* ring */,
                                      std::list<OGRLineString *> &lines,
                                      double x1,
                                      double y1,
                                      double &x2,
                                      double &y2) const
{
  return search(false, lines, x1, y1, x2, y2);
}

bool Shape_sphere::connectPoints_cw(OGRLinearRing& ring,
                                    double x1,
                                    double y1,
                                    double x2,
                                    double y2,
                                    double /*theMaximumSegmentLength*/) const
{
  try
  {
    double xx1 = x1;
    double yy1 = y1;
    double xx2 = x2;
    double yy2 = y2;
    getMetricCoordinates(x1, y1, xx1, yy1);
    getMetricCoordinates(x2, y2, xx2, yy2);

    double angle1 = 0;
    double angle2 = 0;

    // printf(" ++ connect points %f,%f => %f,%f\n",x1,y1,x2,y2);
    if (!isOnEdge(xx1, yy1, angle1) || !isOnEdge(xx2, yy2, angle2))
      return false;  // The end points are not on the edge of the sphere

    double xd = distance(xx1, xx2);
    double yd = distance(yy1, yy2);
    double dist = sqrt(xd * xd + yd * yd);
    if (dist < itsBorderStep)
      return false;

    // printf(" ++ angles %f  %f  dist=%f\n",angle1,angle2,dist);
    Shape_sphere outerCircle(itsX, itsY, itsRadius + 0.0001);

    double angleDiff = 0;
    angleDiff = -angleDistance_cw(angle1, angle2);

    // The arc may be longer than half a circle, only the direction is fixed

    double xx = 0;
    double yy = 0;
    outerCircle.getMetricPointByAngle(angle1, xx, yy);

    double x = xx;
    double y = yy;
    getLatLonCoordinates(xx, yy, x, y);

    ring.addPoint(x1, y1);
    ring.addPoint(x, y);
    ring.addPoint(x1, y1);

    uint points = dist / itsBorderStep;
    double ad = angleDiff / points;
    for (uint t = 0; t < points; t++)
    {
      getMetricPointByAngle(angle1, xx, yy);
      // printf("++ getPoint %f   %f,%f\n", angle1, xx, yy);
      getLatLonCoordinates(xx, yy, x, y);
      ring.addPoint(x, y);
      angle1 = angle1 + ad;
    }
    return true;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

bool Shape_sphere::connectPoints_ccw(OGRLinearRing& ring,
                                     double x1,
                                     double y1,
                                     double x2,
                                     double y2,
                                     double /*theMaximumSegmentLength*/) const
{
  try
  {
    double xx1 = x1;
    double yy1 = y1;
    double xx2 = x2;
    double yy2 = y2;
    getMetricCoordinates(x1, y1, xx1, yy1);
    getMetricCoordinates(x2, y2, xx2, yy2);

    double angle1 = 0;
    double angle2 = 0;

    // printf(" -- connect points ccw %f,%f => %f,%f\n",x1,y1,x2,y2);
    if (!isOnEdge(xx1, yy1, angle1) || !isOnEdge(xx2, yy2, angle2))
      return false;  // The end points are not on the edge of the sphere

    double xd = distance(xx1, xx2);
    double yd = distance(yy1, yy2);
    double dist = sqrt(xd * xd + yd * yd);

    // printf(" -- angles %f  %f  dist=%f\n",angle1,angle2,dist);
    if (dist < itsBorderStep)
      return false;

    Shape_sphere innerCircle(itsX, itsY, itsRadius - 0.0001);

    double angleDiff = 0;
    angleDiff = angleDistance_ccw(angle1, angle2);
    // printf("ANGLEDIFF %f %f = %f\n",angle1, angle2,angleDiff);

    // The arc may be longer than half a circle, only the direction is fixed

    // printf("** ANGLEDIFF %f %f = %f\n",angle1, angle2,angleDiff);

    double xx = 0;
    double yy = 0;
    innerCircle.getMetricPointByAngle(angle1, xx, yy);

    double x = xx;
    double y = yy;
    getLatLonCoordinates(xx, yy, x, y);

    ring.addPoint(x1, y1);
    ring.addPoint(x, y);
    ring.addPoint(x1, y1);

    uint points = dist / itsBorderStep;
    // printf("POINTS %u  = %f / %f\n",points,dist,itsBorderStep);
    double ad = angleDiff / points;
    for (uint t = 0; t < points; t++)
    {
      getMetricPointByAngle(angle1, xx, yy);
      // printf("-- getPoint %f   %f,%f\n", angle1, xx, yy);
      getLatLonCoordinates(xx, yy, x, y);
      // printf("-- add %f,%f\n",x,y);
      ring.addPoint(x, y);
      angle1 = angle1 + ad;
    }

    // printf("-- add %f,%f\n",x2,y2);
    ring.addPoint(x2, y2);

    return true;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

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

// The arcs are added in the projection with the angle step of makeRing. The maximum segment
// length is not used, as it was not by the earlier connection of the arcs.
void Shape_sphere::clipPolygon(const OGRPolygon& thePolygon,
                               GeometryBuilder& theBuilder,
                               double /* theMaximumSegmentLength */,
                               bool keep_inside) const
{
  try
  {
    std::unique_ptr<OGRPolygon> projected(thePolygon.clone());
    if (projected->transform(transformation) != OGRERR_NONE)
      throw Fmi::Exception(BCP, "Failed to project the polygon to be clipped by a sphere");

    GeometryBuilder builder;
    CirclePolygonClipper::clip(
        *projected, builder, itsXX, itsYY, itsRadius, itsBorderAngleStep, 0, keep_inside);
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
