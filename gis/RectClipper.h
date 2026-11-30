/*
 * \brief Utility container for the lines formed by clipping lines or polygons into lines
 *
 * Polygons are clipped into polygons by RectPolygonClipper.
 */

#pragma once

#include <list>

class OGRLineString;
class OGRLinearRing;
class OGRPolygon;

namespace Fmi
{
class GeometryBuilder;

class RectClipper
{
 public:
  RectClipper() = delete;
  explicit RectClipper(bool keep_inside) : itsKeepInsideFlag(keep_inside) {}

  ~RectClipper();

  RectClipper(const RectClipper &other) = delete;
  RectClipper &operator=(const RectClipper &other) = delete;
  RectClipper(RectClipper &&other) = delete;
  RectClipper &operator=(RectClipper &&other) = delete;

  void addExterior(OGRLinearRing *theRing);
  void addExterior(OGRLineString *theLine);

  void reconnectWithoutBox();
  void release(GeometryBuilder &theBuilder);
  void clear();

  bool empty() const;
  void reconnect();

 private:
  bool itsKeepInsideFlag = false;

  std::list<OGRLinearRing *> itsExteriorRings;
  std::list<OGRLineString *> itsExteriorLines;

  // Result from build()
  std::list<OGRPolygon *> itsPolygons;
};

}  // namespace Fmi
