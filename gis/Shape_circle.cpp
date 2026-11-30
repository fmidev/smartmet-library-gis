#include "Shape_circle.h"
#include "CirclePolygonClipper.h"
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
// The tolerance for the squared distance from the center of a point on the circle. The
// coordinates of intersection points are accurate to about 1e-7 only, which gives an error
// proportional to the radius in the squared distance.
double edge_tolerance(double radius)
{
  return std::max(0.0001, 2e-6 * radius);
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

}  // namespace

Shape_circle::Shape_circle(double theX, double theY, double theRadius)
{
  try
  {
    itsX = theX;
    itsY = theY;
    itsRadius = theRadius;
    itsRadius2 = theRadius * theRadius;
    itsXDelta = theX + DELTA;
    itsYDelta = theY + DELTA;
    itsXMin = itsX - itsRadius;
    itsYMin = itsY - itsRadius;
    itsXMax = itsX + itsRadius;
    itsYMax = itsY + itsRadius;
    itsBorderStep = 3.1415926535898 / 180;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

Shape_circle::~Shape_circle() = default;

int Shape_circle::getPosition(double x, double y) const
{
  try
  {
    double dx = distance(x + DELTA, itsXDelta);
    double dy = distance(y + DELTA, itsYDelta);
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

void Shape_circle::getPointByAngle(double angle, double &x, double &y) const
{
  try
  {
    x = itsX + cos(angle) * itsRadius;
    y = itsY + sin(angle) * itsRadius;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

void Shape_circle::setBorderStep(double theBorderStep)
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

void Shape_circle::setRadius(double theRadius)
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

double Shape_circle::getAngle(double x, double y) const
{
  try
  {
    double dx = distance(x + DELTA, itsXDelta);
    double dy = distance(y + DELTA, itsYDelta);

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

bool Shape_circle::isOnEdge(double x, double y, double &angle) const
{
  try
  {
    double dx = distance(x + DELTA, itsXDelta);
    double dy = distance(y + DELTA, itsYDelta);

    double r2 = (dx * dx) + (dy * dy);
    double dist = distance(r2, itsRadius2);
    // printf("OnEdge %f,%f  %f %f   %f\n", x, y, r2, itsRadius2, dist);

    if (dist < edge_tolerance(itsRadius))
    {
      // Rounding may put dy slightly above the radius
      dy = std::min(dy, itsRadius);

      if (x >= itsX && y >= itsY)
      {
        angle = asin(dy / itsRadius);
        return true;
      }

      if (x < itsX && y >= itsY)
      {
        angle = PI - asin(dy / itsRadius);
        return true;
      }

      if (x < itsX && y < itsY)
      {
        angle = PI + asin(dy / itsRadius);
        return true;
      }

      if (x >= itsX && y < itsY)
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

bool Shape_circle::isOnEdge(double x, double y) const
{
  try
  {
    double dx = distance(x + DELTA, itsXDelta);
    double dy = distance(y + DELTA, itsYDelta);

    double r2 = (dx * dx) + (dy * dy);
    double dist = distance(r2, itsRadius2);

    return (dist < edge_tolerance(itsRadius));
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRLinearRing *Shape_circle::makeRing(double theMaximumSegmentLength) const
{
  try
  {
    auto *ring = new OGRLinearRing;
    double xx = 0;
    double yy = 0;
    getPointByAngle(0, xx, yy);
    ring->addPoint(xx, yy);

    double angle = PI2 - itsBorderStep;
    while (angle > 0)
    {
      getPointByAngle(angle, xx, yy);
      ring->addPoint(xx, yy);
      angle = angle - itsBorderStep;
    }

    if (theMaximumSegmentLength > 0)
      ring->segmentize(theMaximumSegmentLength);

    getPointByAngle(0, xx, yy);
    ring->addPoint(xx, yy);

    return ring;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

OGRLinearRing *Shape_circle::makeHole(double theMaximumSegmentLength) const
{
  try
  {
    OGRLinearRing *ring = makeRing(theMaximumSegmentLength);
    ring->reversePoints();
    return ring;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

int Shape_circle::cut(const OGRLineString *theGeom, ShapeClipper &theClipper, bool exterior) const
{
  try
  {
    if (theGeom == nullptr || theGeom->getNumPoints() < 1)
      return 0;

    std::vector<OGRLineString *> lines;
    const int position =
        CirclePolygonClipper::clipLine(*theGeom, itsX, itsY, itsRadius, false, lines);

    if (exterior && Shape::all_only_outside(position))
    {
      if (!theClipper.getKeepInsideFlag())
      {
        for (auto *li : lines)
          delete li;
        return position;
      }
    }

    for (auto *li : lines)
      theClipper.add(li, exterior);

    return position;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

int Shape_circle::clip(const OGRLineString *theGeom, ShapeClipper &theClipper, bool exterior) const
{
  try
  {
    if (theGeom == nullptr || theGeom->getNumPoints() < 1)
      return 0;

    std::vector<OGRLineString *> lines;
    const int position =
        CirclePolygonClipper::clipLine(*theGeom, itsX, itsY, itsRadius, true, lines);

    if (!exterior && Shape::all_only_inside(position))
    {
      if (theClipper.getKeepInsideFlag())
      {
        for (auto *li : lines)
          delete li;
        return position;
      }
    }

    for (auto *li : lines)
      theClipper.add(li, exterior);

    return position;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

bool Shape_circle::isInsideRing(const OGRLinearRing &theRing) const
{
  try
  {
    Shape_circle circle(itsX, itsY, itsRadius - 0.0001);

    uint points = 36;
    double step = 2 * PI / (double)points;
    double angle = 0;
    for (uint t = 0; t < points; t++)
    {
      double xx = 0;
      double yy = 0;
      circle.getPointByAngle(angle, xx, yy);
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

bool Shape_circle::isRingInside(const OGRLinearRing &theRing) const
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

void Shape_circle::print(std::ostream &stream)
{
  try
  {
    stream << "Shape_cirle\n";
    stream << "- itsX           = " << itsX << "\n";
    stream << "- itsY           = " << itsY << "\n";
    stream << "- itsRadius      = " << itsRadius << "\n";
    stream << "- itsXMin        = " << itsXMin << "\n";
    stream << "- itsYMin        = " << itsYMin << "\n";
    stream << "- itsXMax        = " << itsXMax << "\n";
    stream << "- itsYMax        = " << itsYMax << "\n";
    stream << "- itsBorderStep  = " << itsBorderStep << "\n";
  }
  catch (...)
  {
    throw Fmi::Exception(BCP, "Operation failed!", nullptr);
  }
}

void Shape_circle::clipPolygon(const OGRPolygon &thePolygon,
                               GeometryBuilder &theBuilder,
                               double theMaximumSegmentLength,
                               bool keep_inside) const
{
  CirclePolygonClipper::clip(thePolygon,
                             theBuilder,
                             itsX,
                             itsY,
                             itsRadius,
                             itsBorderStep,
                             theMaximumSegmentLength,
                             keep_inside);
}

}  // namespace Fmi
