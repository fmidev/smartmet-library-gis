# Clipping and Cutting

## Overview

The library provides two complementary operations:

- **clip** — keep what is *inside* a region; discard what is outside.
- **cut** — keep what is *outside* a region; discard what is inside.

Each is available in two flavours:

- **lineclip / linecut** — polygons may break into linestrings along the region boundary.
- **polyclip / polycut** — polygons remain polygons; new edges are added along the boundary.

All functions are in `Fmi::OGR` (`#include <gis/OGR.h>`).

---

## Box-Based Operations

The simplest form clips or cuts to an axis-aligned rectangle defined by a `Fmi::Box`.

```cpp
#include <gis/OGR.h>
#include <gis/Box.h>

Fmi::Box box(xmin, ymin, xmax, ymax);  // identity-pixel box for clipping only

// Lines and polygons → linestrings
OGRGeometry* result = Fmi::OGR::lineclip(*geom, box);
OGRGeometry* result = Fmi::OGR::linecut(*geom, box);

// Lines and polygons → polygons (new edges added along box boundary)
OGRGeometry* result = Fmi::OGR::polyclip(*geom, box);
OGRGeometry* result = Fmi::OGR::polycut(*geom, box);

// Optional maximum segment length along box edges (prevents very long new edges)
OGRGeometry* result = Fmi::OGR::polyclip(*geom, box, maxSegmentLength);
OGRGeometry* result = Fmi::OGR::polycut(*geom, box, maxSegmentLength);
```

The returned pointer is owned by the caller and must be deleted.

### Polygons beyond the box

When a map is clipped to a tile, almost all of its polygons are far from the box. `lineclip`
and `polyclip` with a `Box` therefore begin with one pass over the exterior ring of each
polygon: if all its points are left of the box, or all right of it, all below it or all above
it, nothing of the polygon is in the box, and the polygon is skipped without copying or
analysing its rings. The pass ends at the first point which shows that the exterior is beyond
no side of the box, which for a polygon going through the box is one of its first points.

A point on an edge of the box is not beyond that edge, so a polygon touching the box is clipped
as before and the results are the same with and without the pass. Cutting keeps such polygons
and is not changed, and neither is clipping with a `Shape`.

Measured with the country polygons of Natural Earth (4234 polygons, 548 000 points) and boxes
of a few degrees: about 1 ms instead of 5 ms as polygons and 0.6-1 ms instead of 1.3 ms as
lines. What remains is mostly the pass over the points.

### How polygons are clipped into polygons

`polyclip` and `polycut` with a `Box` or a `Shape_rect`, and the polygon clipping of
`GeometryProjector`, are done by `RectPolygonClipper` (`RectPolygonClipper.h`):

1. Each ring is oriented so that the polygon is on its left hand side (exterior
   counter-clockwise, holes clockwise), and divided into the parts inside the open rectangle
   (clipping) or outside the closed rectangle (cutting). Segments along the rectangle edges are
   dropped, and a ring which touches the boundary is divided at the touching point.
2. The ends of the parts are sorted along the rectangle boundary. Parts which meet the boundary
   at the same point are ordered by their direction.
3. The end of each part is connected to the next start of a part in the direction of travel
   which keeps the result on the left hand side: counter-clockwise when clipping, clockwise when
   cutting. The corners passed on the way are added, and the new edges are divided if a
   maximum segment length was given.
4. A connected ring which passes through the same point twice is divided into separate rings.
   For example a hole touching the rectangle from the inside becomes a hole of the clipped
   polygon again.
5. If nothing goes through the boundary, the rectangle is either inside the polygon (the
   rectangle itself is the clipping result, or a new hole when cutting), inside a hole or
   outside the polygon.
6. Each hole is given to the first new exterior which contains it (its envelope and the first
   vertex of the hole not on the exterior), so a hole may touch its exterior. The candidate
   exteriors are found from strips of x-coordinates and the vertices are tested with an index
   of the edges of the exterior (`ClipperTools::assign_touching_holes`), with the same results
   as `OGRLinearRing::isPointOnRingBoundary` and `isPointInRing`.

None of the steps compares all parts, rings or vertices with each other: the work grows as
n log n with the number of vertices and parts. The only exception is the reordering of the ends
of projected parts which meet at exactly the same point of the boundary in `GeometryProjector`,
which is quadratic in the number of ends at that one point.

The results are valid polygons whose exteriors are counter-clockwise and holes clockwise,
whatever the orientation of the input. Each ring starts from its lexicographically smallest
vertex. A polygon which is not changed is returned as it is. One case is not handled: if a
hole touches both the exterior and the rectangle boundary, the result should be divided into
two polygons, but is returned as one polygon with a hole touching the exterior twice. The area
covered is still correct.

The algorithm has been compared with the general overlay of GEOS (`OverlayNG`,
`OGRGeometry::Intersection` and `Difference` with the rectangle as an ordinary polygon) in
randomized tests, see `test/OGRTest.cpp` and `test/GeometryProjectorTest.cpp`. Note that the
rectangle clipping of GEOS (`RectangleIntersection`, `GEOSClipByRect`) is derived from the
earlier version of this code and is not an independent reference.

### Numerical robustness

The points where segments cross the box edges are calculated with double-double precision
(`EdgeIntersection.h`) from the original segment end points, so they are practically correctly
rounded. Rounding is monotonic, so the crossings of different segments can coincide but never
swap their order along an edge. A segment starting in a corner region enters the box through the
edge it crosses last; the crossing parameters are compared with double-double precision too. A
swapped exit and entry point would otherwise cause a sliver just outside the box to be
reconnected around the entire box. Crossings which coincide are ordered by the directions of the
segments.

`GeometryProjector` clips rings whose coordinates come from a projection and are therefore not
exact: an edge and a vertex of another ring at the same point of the box edge before the
projection are not quite at the same point after it. It uses `RectPolygonClipper::RunConnector`,
which takes the ends of the parts within a tolerance of each other (`1e-7` of the box size,
at most `1e-4` units, 0.1 mm for metric projections) to be at the same point, and takes two parts which begin and end at the same
point in the same direction to have nothing between them (a ring collapsed into a line by the
projection). A ring which is inside the box is kept as an exterior or a hole as given, whatever
its orientation after the projection.

### Lines

`lineclip` and `linecut`, also when they turn polygons into lines, use the Cohen-Sutherland
style segment classification described at the top of `OGR-clip.cpp` (`Shape_rect.cpp` for
a rectangle shape; circles and spheres split the segments at the exact intersections with
`CirclePolygonClipper::clipLine`). The pieces are collected by `ClipBuilder` (`ShapeClipper` for shapes), which only
joins the pieces whose end points match, for example the first and last piece of a ring which
started inside the box. A line which goes into the box and straight back out (a spike) is kept,
since it has a length. Pieces joined into a closed line with less than four points (a collapsed
sliver) are discarded.

---

## Shape-Based Operations

For non-rectangular regions use a `Shape_sptr` (a `std::shared_ptr<Fmi::Shape>`). The same clip/cut/lineclip/polyclip API applies.

```cpp
#include <gis/OGR.h>
#include <gis/Shape_rect.h>
#include <gis/Shape_circle.h>
#include <gis/Shape_sphere.h>

// Rectangular shape
auto rect = std::make_shared<Fmi::Shape_rect>(x1, y1, x2, y2);

// Circular shape (center x, center y, radius)
auto circle = std::make_shared<Fmi::Shape_circle>(cx, cy, radius);

// Spherical shape (geographic center lon, lat; radius in degrees)
auto sphere = std::make_shared<Fmi::Shape_sphere>(lon, lat, radius);

Fmi::Shape_sptr shape = rect;  // or circle / sphere

OGRGeometry* result = Fmi::OGR::lineclip(*geom, shape);
OGRGeometry* result = Fmi::OGR::linecut(*geom, shape);
OGRGeometry* result = Fmi::OGR::polyclip(*geom, shape, maxSegmentLength);
OGRGeometry* result = Fmi::OGR::polycut(*geom, shape, maxSegmentLength);
```

### Shape_rect

A rectangle given as a shape. Lines are clipped with Cohen-Sutherland style clipping, which handles all nine position cases for line segments (in-in, in-edge, in-out, edge-in, edge-edge, edge-out, out-in, out-edge, out-out). Polygons are clipped into polygons by `RectPolygonClipper` exactly like with a `Box`, see above.

```cpp
auto shape = std::make_shared<Fmi::Shape_rect>(x1, y1, x2, y2);
```

### Shape_circle

Angle-parametrised circular region in projected coordinates. Uses distance from centre for inside/outside tests. The border step (default π/180 radians) is the largest angle of a chord added along the circle boundary when a polygon is clipped; a positive maximum segment length limits the chords further.

Polygons are clipped by `CirclePolygonClipper`, which works like `RectPolygonClipper` with the angle as the position along the boundary: the rings are split at the exact intersections, at their vertices on the circle and at the points where an edge touches the circle tangentially; the parts inside (clipping) or outside (cutting) are sorted by angle, ties at the same point by their direction, and the end of each part is connected along the circle to the next start, counter-clockwise when clipping and clockwise when cutting. Rings touching themselves are split, so the results are valid: for example a hole touching the circle from the inside at two points divides the clipped circle into two polygons. Exteriors are counter-clockwise and holes clockwise. Tested in `OGRTest` (`poly*_shape_circle_randomized`, `poly*_shape_sphere_randomized`, `lineclip_shape_circle_randomized`) against `OverlayNG` with the circle as a polygon of 3600 vertices, on lattice polygons with vertices on the circle, tangents and holes crossing it.

```cpp
auto shape = std::make_shared<Fmi::Shape_circle>(centerX, centerY, radius);
```

### Shape_sphere

Geographic circle defined by a centre in WGS84 lon/lat and a radius in metres. Internally works in the azimuthal equidistant projection centred at the centre, where the shape is a planar circle: the vertices are projected, clipped with `CirclePolygonClipper` (arcs in steps of 0.5 degrees), and the results projected back to geographic coordinates. The maximum segment length is in degrees, the units of the input and the result, like the maximum segment length of a `Box` or a `Shape_rect` is in the units of the clipped coordinates: if it is positive, the arcs are divided so that none of their segments is longer than that in longitude/latitude after the projection back (never coarser than the 0.5 degree steps). Input edges are not divided by it.

Input edges are straight lines in longitude/latitude (as administrative borders are often drawn), not in the projection, where they are generally curved. So before clipping points are added along the edges, interpolated linearly in longitude and latitude, where an edge may cross the circle: an edge part is halved until its projected chord deviates from the projected true edge (checked at the midpoint and the quarter points) by at most a tenth of the deviation of the 0.5 degree arcs from the circle (about 1e-6 of the radius), unless it stays entirely inside or outside the circle even allowing for twice that deviation. Parts away from the circle get no points. The added points stay in the result, so the result has points near the intersections which are not in the input; they lie on the input edges, so the result is also correct when read as straight lines in longitude/latitude. An edge whose longitudes differ by more than 180 degrees goes over the antimeridian (the short way), as the straight line between the projected end points did before.

```cpp
// Centre at Helsinki (25°E, 60°N), radius 50 km ≈ 0.45° of latitude
auto shape = std::make_shared<Fmi::Shape_sphere>(25.0, 60.0, 50000);
```

Use `Shape_sphere` instead of `Shape_circle` when the input geometries are in geographic (lat/lon) coordinates, because a circle in projected space is not a circle on the sphere.

---

## GeometryBuilder

`#include <gis/GeometryBuilder.h>`

Accumulates polygons, linestrings and points and builds a minimal well-typed OGR geometry from them. Useful when assembling clip/cut results piece by piece.

```cpp
Fmi::GeometryBuilder builder;
builder.add(polygon);     // takes ownership
builder.add(linestring);
builder.add(point);

OGRGeometry* result = builder.build();  // returns minimal geometry; caller owns it
```

The output type is:
- `OGRPolygon` or `OGRMultiPolygon` if only polygons were added.
- `OGRLineString` or `OGRMultiLineString` if only linestrings were added.
- `OGRPoint` or `OGRMultiPoint` if only points were added.
- `OGRGeometryCollection` for mixed types.

You can pass a `GeometryBuilder` directly to the builder-accepting overloads:

```cpp
Fmi::GeometryBuilder builder;
Fmi::OGR::polyclip(builder, *geom, shape, maxSegmentLength);
Fmi::OGR::polycut(builder, *geom, shape, maxSegmentLength);
OGRGeometry* result = builder.build();
```

---

## Utility Functions

### despeckle

Removes small polygons below an area threshold. Useful after clipping to discard tiny slivers.

```cpp
OGRGeometry* clean = Fmi::OGR::despeckle(*geom, areaLimit);
```

### normalize / normalizeWindingOrder

```cpp
// Normalize ring vertices to lexicographic order (deterministic for testing)
Fmi::OGR::normalize(polygon);
Fmi::OGR::normalize(ring);

// Set winding order to RFC 7946 (exterior CCW, holes CW)
Fmi::OGR::normalizeWindingOrder(geom);

// Orientation from the signed area. OGRLinearRing::isClockwise() looks only at the turn at
// the lowest vertex and fails if that vertex is the tip of a needle-like spike.
bool cw = Fmi::OGR::isClockwise(ring);
```

### inside

Point-in-polygon test.

```cpp
bool hit = Fmi::OGR::inside(*geom, x, y);
bool hit = Fmi::OGR::inside(polygon, x, y);
```

### constructGeometry

Build an OGR geometry from a list of coordinates.

```cpp
using CoordinatePoints = std::list<std::pair<double, double>>;
CoordinatePoints pts = {{25.0, 60.0}, {26.0, 61.0}};

// wkbPoint, wkbLineString, wkbLinearRing, wkbPolygon
OGRGeometry* line = Fmi::OGR::constructGeometry(pts, wkbLineString, 4326);
```

### expandGeometry

Buffer a geometry outward by a distance in metres.

```cpp
OGRGeometry* buffered = Fmi::OGR::expandGeometry(geom, 1000.0);  // 1 km buffer
```

### Geometry I/O

```cpp
// WKT export
std::string wkt = Fmi::OGR::exportToWkt(*geom);
std::string wkt = Fmi::OGR::exportToWkt(*geom, 6);  // 6 decimal places
std::string wkt = Fmi::OGR::exportToWkt(srs);        // from spatial reference
std::string proj = Fmi::OGR::exportToProj(srs);      // PROJ string

// SVG export (maps geometry to box pixel coordinates)
std::string svg = Fmi::OGR::exportToSvg(*geom, box, precision);

// WKT import
OGRGeometry* geom = Fmi::OGR::createFromWkt(wktString);
OGRGeometry* geom = Fmi::OGR::createFromWkt(wktString, 4326);  // with EPSG

// Geometry translation (shift by dx, dy)
Fmi::OGR::translate(*geom, dx, dy);

// Transform to pixel coordinates using Box
Fmi::OGR::transform(*geom, box);

// Import from GEOS
OGRGeometry* ogr = Fmi::OGR::importFromGeos(*geosGeom, srs);
```

---

## GeometrySmoother

`#include <gis/GeometrySmoother.h>`

Applies a weighted moving-average smoothing filter to geometries. Designed for smoothing isolines and isoband boundaries before rendering.

```cpp
Fmi::GeometrySmoother smoother;
smoother.type(Fmi::GeometrySmoother::Type::Gaussian);
smoother.radius(3.0);       // in pixels
smoother.iterations(2);     // number of passes
smoother.bbox(box);         // optional: constrain output to box

std::vector<OGRGeometryPtr> geoms = { ... };
smoother.apply(geoms, /*preserve_topology=*/true);
```

### Smoothing Types

| Type | Weight Function |
|------|----------------|
| `None` | No smoothing |
| `Average` | 1 (uniform) |
| `Linear` | 1 / (1 + distance) |
| `Gaussian` | Gaussian, σ derived from radius |
| `Tukey` | (1 − (d/r)²)² biweight |

`preserve_topology` prevents self-intersections from being introduced during smoothing.

### Related: Bezier curve fitting

For applications that need cubic Bezier output rather than polylines (e.g. SVG isobands rendered with smooth curves), the SmartMet WMS plugin (`smartmet-plugin-wms`) carries a `BezierFit` module that fits a polyline to a sequence of cubic Bezier curves within a configurable accuracy.  It is a C++ port of [Raph Levien](https://raphlinus.github.io/)'s moment-matching algorithm from the Rust [`kurbo`](https://github.com/linebender/kurbo) library, which itself implements ideas from his 2009 UC Berkeley PhD thesis [*From Spiral to Spline: Optimal Techniques in Interactive Curve Design*](https://www.levien.com/phd/thesis.pdf).  The algorithm computes the signed area and first moment of the source segment and solves a quartic polynomial for cubic control points whose moments match.  The original Rust implementation is dual-licensed Apache-2.0 / MIT.

This module may eventually move into `smartmet-library-gis` so that other plugins can produce Bezier output without depending on the WMS plugin.

---

## GeometrySimplifier

`#include <gis/GeometrySimplifier.h>`

Reduces vertex count in isolines, isoband boundaries and polygon outlines using the Visvalingam-Whyatt algorithm with optional cross-feature topology preservation. Designed for post-processing contour output before rendering and for thinning PostGIS map layers.

```cpp
Fmi::GeometrySimplifier simplifier;
simplifier.type(Fmi::GeometrySimplifier::Type::VisvalingamWhyatt);
simplifier.tolerance(2.0);   // pixels (converted to coordinate units via bbox)
simplifier.bbox(box);        // converts pixel tolerance to coordinate tolerance

std::vector<OGRGeometryPtr> geoms = { ... };
simplifier.apply(geoms, /*preserve_topology=*/true);
```

### Algorithm

| Type | Tolerance meaning | Method |
|------|-------------------|--------|
| `None` | — | No simplification |
| `VisvalingamWhyatt` | Triangle area threshold (in pixel² before `bbox()` conversion) | Iteratively removes the vertex forming the smallest triangle with its neighbours, with a monotonicity rule that prevents cascade removal of dependent points. |

Earlier versions also supported Douglas-Peucker (`Type::DouglasPeucker`); it was removed because its kept-furthest-from-chord rule produces visibly spiky/saw-toothed output on natural coastlines, and its synthetic-anchor selection on closed rings without topology preservation is O(n²) — both unacceptable for production map rendering. Visvalingam-Whyatt is preferred everywhere; it preserves the overall shape character of natural features and is O(n log n).

### Topology preservation

When `preserve_topology` is true, the simplifier first counts vertex usage across all geometries. Shared vertices (corners where four geometries meet) and unshared edge endpoints are treated as anchors that cannot be removed. Simplification runs independently on each segment between anchors. Shared edges are canonicalised to a consistent direction so that adjacent geometries produce identical simplified boundaries.

When `preserve_topology` is false, each geometry is simplified independently without regard to shared edges.

### Tolerance and bbox

The tolerance is initially specified in pixel units. Calling `bbox(box)` converts it to CRS coordinate units squared (Visvalingam-Whyatt uses an area threshold) using the box's inverse transform. Typical values are 1–3 pixels.

---

## GeometryAmalgamator

`#include <gis/GeometryAmalgamator.h>`

Merges nearby polygons by filling narrow gaps between them. Useful for joining archipelago islands, small isoband fragments, or other clusters of nearby polygons into larger connected regions.

The algorithm uses constrained Delaunay triangulation (CDT) to triangulate the gaps between polygon boundaries, then accepts gap triangles whose edges are all shorter than a length limit. Accepted triangles are unioned with the original polygons to bridge the gaps.

```cpp
Fmi::GeometryAmalgamator amalgamator;
amalgamator.lengthLimit(50.0);  // max gap triangle edge length (coordinate units)
amalgamator.areaLimit(100.0);   // discard polygons smaller than this area

std::vector<OGRGeometryPtr> geoms = { ... };
amalgamator.apply(geoms);
```

### Parameters

| Parameter | Effect |
|-----------|--------|
| `lengthLimit` | Maximum edge length for gap triangles. Only gap triangles with all three edges within this limit are used to bridge polygons. Set to 0 to disable amalgamation (area filtering only). |
| `areaLimit` | Minimum polygon area to keep in the result. Polygons smaller than this are discarded after amalgamation. Set to 0 to keep all polygons. |

### Algorithm steps

1. Extract all polygon vertices and edges, densifying long edges to half the length limit
2. Build a constrained Delaunay triangulation over all vertices with polygon edges as constraints
3. Classify triangles by depth: odd depth = inside a polygon (accept), depth 0 = gap triangle (accept if all edges are short enough), even depth > 0 = hole interior (reject)
4. Union all accepted triangles into merged polygons
5. Decompose the result into individual polygons and filter by area limit

---

## The Shape Abstraction

`#include <gis/Shape.h>`

All clip/cut shapes inherit from `Fmi::Shape`. The key virtual methods are:

```cpp
// Clip/cut a linestring, appending results to theClipper
int clip(const OGRLineString*, ShapeClipper&, bool exterior) const;
int cut(const OGRLineString*, ShapeClipper&, bool exterior) const;

// Position of a point relative to the shape
int getPosition(double x, double y) const;

// Ring containment tests
bool isInsideRing(const OGRLinearRing&) const;
bool isRingInside(const OGRLinearRing&) const;

// Geometry factories used when a shape-boundary ring is needed
OGRLinearRing* makeRing(double maxSegLen) const;
OGRLinearRing* makeHole(double maxSegLen) const;
```

These are used for lines only. Polygons are clipped by an algorithm of each shape, chosen in `OGR-shapeClip.cpp`: `RectPolygonClipper` for `Shape_rect`, `CirclePolygonClipper` for `Shape_circle` and `Shape_sphere` (`clipPolygon`). A custom shape can clip lines with these methods, but `polyclip`/`polycut` throw for it unless a polygon algorithm is added there.

Position constants mirror those in `Box`:

```
Shape::Inside, Outside, Left, Top, Right, Bottom,
TopLeft, TopRight, BottomLeft, BottomRight
```

---

## VertexCounter

`#include <gis/VertexCounter.h>`

Counts how many times each vertex coordinate appears across a set of geometries. Useful for detecting shared vertices in topology operations.

```cpp
Fmi::VertexCounter counter;
counter.add(geom1);
counter.add(geom2);

OGRPoint pt;
pt.setX(25.0); pt.setY(60.0);
int n = counter.getCount(pt);  // 0 if not present
```

---

## GEOS Namespace

`#include <gis/GEOS.h>`

Exports GEOS geometries (from `geos::geom::Geometry`) to WKB or SVG.

```cpp
std::string wkb = Fmi::GEOS::exportToWkb(*geosGeom);
std::string svg = Fmi::GEOS::exportToSvg(*geosGeom, /*precision=*/6);
```

Use `Fmi::OGR::importFromGeos` to convert a GEOS geometry to an OGR geometry.

---

## Internal: Ring Reconnection

Three classes connect the pieces left by clipping:

| Class | Used for | What it does |
|---|---|---|
| `RectPolygonClipper` | `polyclip`/`polycut` with a `Box` or `Shape_rect`, `GeometryProjector` | Clips the rings itself and connects the parts along the rectangle boundary into valid polygons, see above |
| `ClipBuilder` | `lineclip`/`linecut` with a `Box` | Collects the clipped lines and joins those whose end points match; a line closed this way becomes a ring. Does not walk the box edges |
| `CirclePolygonClipper` | `polyclip`/`polycut` with `Shape_circle` and `Shape_sphere` | Like `RectPolygonClipper` with the angle as the position on the circle, see Shape_circle |
| `ShapeClipper` | `lineclip`/`linecut` with any shape | Collects rings and open linestrings separately and joins lines whose end points match. Does not walk the shape boundary |

`GeometryBuilder` then assembles the output of each into the minimal output type. This is transparent to the caller but important to understand when debugging unexpected geometry types in output.
