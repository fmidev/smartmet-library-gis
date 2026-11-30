#pragma once

#include "Shape.h"
#include <iosfwd>

namespace Fmi
{
class ShapeClipper;

// Polygons are clipped and cut into polygons with a rectangle by RectPolygonClipper, hence
// the methods of Shape for connecting the parts of rings along the shape are not implemented.

class Shape_rect : public Shape
{
 public:
  Shape_rect(double theX1, double theY1, double theX2, double theY2);
  ~Shape_rect() override;

  double xmin() const { return itsXMin; }
  double ymin() const { return itsYMin; }
  double xmax() const { return itsXMax; }
  double ymax() const { return itsYMax; }

  Shape_rect(const Shape_rect &other) = delete;
  Shape_rect &operator=(const Shape_rect &other) = delete;
  Shape_rect(Shape_rect &&other) = delete;
  Shape_rect &operator=(Shape_rect &&other) = delete;

  int clip(const OGRLineString *theGeom, ShapeClipper &theClipper, bool exterior) const override;
  int cut(const OGRLineString *theGeom, ShapeClipper &theClipper, bool exterior) const override;

  int getPosition(double x, double y) const override;

  bool isInsideRing(const OGRLinearRing &theRing) const override;
  // bool            isOnEdge(double x, double y) const override;
  bool isRingInside(const OGRLinearRing &theRing) const override;

  OGRLinearRing *makeRing(double theMaximumSegmentLength) const override;
  OGRLinearRing *makeHole(double theMaximumSegmentLength) const override;

  void print(std::ostream &stream) override;

 protected:
  void clip_to_edges(double &x1, double &y1, double x2, double y2) const;

  static bool onEdge(int pos);
  static bool onSameEdge(int pos1, int pos2);
  static bool different(double x1, double y1, double x2, double y2);

 private:
  struct LineState;

  void skipOutside(LineState &st) const;
  bool clipOutside(LineState &st, ShapeClipper &theClipper, bool exterior) const;
  bool clipInside(LineState &st, ShapeClipper &theClipper, bool exterior) const;
  bool clipEdge(LineState &st, ShapeClipper &theClipper, bool exterior) const;
  bool cutOutside(LineState &st, ShapeClipper &theClipper, bool exterior) const;
  bool cutInside(LineState &st, ShapeClipper &theClipper, bool exterior) const;
  bool cutEdge(LineState &st, ShapeClipper &theClipper, bool exterior) const;
  double itsX1;  // bottom left coordinates
  double itsY1;
  double itsX2;  // top right coordinates
  double itsY2;

  double itsXMin;  // clipping rectangle
  double itsYMin;
  double itsXMax;
  double itsYMax;
};

}  // namespace Fmi
