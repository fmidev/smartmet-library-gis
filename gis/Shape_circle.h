#pragma once

#include "Shape.h"
#include <iosfwd>

namespace Fmi
{
class Shape_circle : public Shape
{
 public:
  Shape_circle(double theX, double theY, double theRadius);
  ~Shape_circle() override;

  Shape_circle(const Shape_circle &other) = delete;
  Shape_circle &operator=(const Shape_circle &other) = delete;
  Shape_circle(Shape_circle &&other) = delete;
  Shape_circle &operator=(Shape_circle &&other) = delete;

  // Clip or cut a polygon into polygons with CirclePolygonClipper
  void clipPolygon(const OGRPolygon &thePolygon,
                   GeometryBuilder &theBuilder,
                   double theMaximumSegmentLength,
                   bool keep_inside) const;

  int clip(const OGRLineString *theGeom, ShapeClipper &theClipper, bool exterior) const override;
  int cut(const OGRLineString *theGeom, ShapeClipper &theClipper, bool exterior) const override;


  int getPosition(double x, double y) const override;

  bool isInsideRing(const OGRLinearRing &theRing) const override;
  bool isRingInside(const OGRLinearRing &theRing) const override;

  OGRLinearRing *makeRing(double theMaximumSegmentLength) const override;
  OGRLinearRing *makeHole(double theMaximumSegmentLength) const override;


  void print(std::ostream &stream) override;

 protected:

  double getAngle(double x, double y) const;
  void getPointByAngle(double angle, double &x, double &y) const;
  bool isOnEdge(double x, double y) const;
  bool isOnEdge(double x, double y, double &angle) const;
  double x() const { return itsX; }
  double y() const { return itsY; }
  double radius() const { return itsRadius; }
  double radius2() const { return itsRadius2; }
  void setBorderStep(double theBorderStep);
  void setRadius(double theRadius);

 private:
  double itsX;  // Center coordinates
  double itsY;
  double itsXDelta;  // Shifted center coordinates (=> positive calculations)
  double itsYDelta;
  double itsRadius;   // radius
  double itsRadius2;  // radius * radius
  double itsXMin;
  double itsYMin;
  double itsXMax;
  double itsYMax;
  double itsBorderStep;
};

}  // namespace Fmi
