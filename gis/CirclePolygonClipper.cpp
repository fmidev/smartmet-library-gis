#include "CirclePolygonClipper.h"
#include "GeometryBuilder.h"
#include "OGR.h"
#include "Shape.h"
#include <macgyver/Exception.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <ogr_geometry.h>
#include <utility>
#include <vector>

namespace Fmi
{
namespace
{
using Points = std::vector<OGRRawPoint>;

const double PI2 = 2 * M_PI;

// The circle in coordinates relative to its centre, which keeps the intersections accurate
struct Circle
{
  double x;       // centre
  double y;       // centre
  double r;       // radius
  double eps;     // points closer than this to the circle are on it
  bool ccw;       // the direction of travel along the circle: counter-clockwise when clipping
  bool inside;    // the parts inside the circle are kept
  double step;    // maximum angle of a chord
  double maxlen;  // maximum length of a chord if positive
};

enum class Side
{
  In,
  On,
  Out
};

Side side(const Circle& c, const OGRRawPoint& p)
{
  const double d = std::hypot(p.x, p.y);
  if (std::abs(d - c.r) <= c.eps)
    return Side::On;
  return (d < c.r ? Side::In : Side::Out);
}

// Is the segment between two points of the ring kept? Its interior is either inside or outside
// the circle once the ring has been split at the intersections and the tangent points.
bool kept(const Circle& c, const OGRRawPoint& p, const OGRRawPoint& q)
{
  const double mx = 0.5 * (p.x + q.x);
  const double my = 0.5 * (p.y + q.y);
  const bool in = (std::hypot(mx, my) < c.r - c.eps);
  return in == c.inside;
}

// The intersections of a segment with the circle strictly between its end points, in order
void intersections(const Circle& c, const OGRRawPoint& p, const OGRRawPoint& q, Points& out)
{
  const double dx = q.x - p.x;
  const double dy = q.y - p.y;
  const double a = dx * dx + dy * dy;
  if (a == 0)
    return;
  const double b = p.x * dx + p.y * dy;
  const double len = std::sqrt(a);

  // A segment touching the circle tangentially gets the point where it touches as a vertex
  // on the circle: the ring may touch the circle or itself there
  const double t0 = -b / a;
  const double fx = p.x + t0 * dx;
  const double fy = p.y + t0 * dy;
  const double fd = std::hypot(fx, fy);
  if (std::abs(fd - c.r) <= c.eps)
  {
    if (t0 * len > c.eps && (1 - t0) * len > c.eps && fd > 0)
      out.push_back(OGRRawPoint{fx * c.r / fd, fy * c.r / fd});
    return;
  }

  const double cc = (p.x * p.x + p.y * p.y) - c.r * c.r;
  const double disc = b * b - a * cc;
  if (disc <= 0)
    return;
  const double s = std::sqrt(disc);
  // Numerically stable roots
  const double qq = -(b + std::copysign(s, b));
  double t1 = qq / a;
  double t2 = (qq != 0 ? cc / qq : t1);
  if (t1 > t2)
    std::swap(t1, t2);

  for (double t : {t1, t2})
  {
    if (t <= 0 || t >= 1)
      continue;
    // Not at the end points, which are handled as vertices
    if (t * len <= c.eps || (1 - t) * len <= c.eps)
      continue;
    // Move the point exactly onto the circle
    const double x = p.x + t * dx;
    const double y = p.y + t * dy;
    const double scale = c.r / std::hypot(x, y);
    out.push_back(OGRRawPoint{x * scale, y * scale});
  }
}

// The ring relative to the circle centre, closed, in the given orientation
Points ring_points(const OGRLinearRing& ring, const Circle& c, bool clockwise)
{
  Points pts;
  const int n = ring.getNumPoints();
  pts.reserve(n);
  for (int i = 0; i < n; i++)
  {
    OGRRawPoint p{ring.getX(i) - c.x, ring.getY(i) - c.y};
    if (pts.empty() || p.x != pts.back().x || p.y != pts.back().y)
      pts.push_back(p);
  }
  if (pts.size() < 4)
    return {};
  if (pts.front().x != pts.back().x || pts.front().y != pts.back().y)
    pts.push_back(pts.front());
  if ((ring.isClockwise() != 0) != clockwise)
    std::reverse(pts.begin(), pts.end());
  return pts;
}

// Twice the signed area, positive for counter-clockwise rings
double signed_area(const Points& pts)
{
  double sum = 0;
  if (pts.empty())
    return sum;
  const double x0 = pts[0].x;
  const double y0 = pts[0].y;
  for (std::size_t i = 1; i < pts.size(); i++)
    sum += (pts[i - 1].x - x0) * (pts[i].y - y0) - (pts[i].x - x0) * (pts[i - 1].y - y0);
  return sum;
}

// For a point which is not on the ring
bool point_inside(const Points& pts, double x, double y)
{
  bool inside = false;
  for (std::size_t i = 1; i < pts.size(); i++)
  {
    const auto& p = pts[i - 1];
    const auto& q = pts[i];
    if ((p.y > y) != (q.y > y) && x < p.x + (q.x - p.x) * (y - p.y) / (q.y - p.y))
      inside = !inside;
  }
  return inside;
}

// A ring which does not cross the circle surrounds it if the centre is inside it. The ring
// cannot pass through the centre, since it is then inside the circle and the question is not
// asked.
bool center_inside(const Points& pts)
{
  return point_inside(pts, 0, 0);
}

// A part of a ring inside (clipping) or outside (cutting) the circle with both ends on it
struct Piece
{
  Points pts;
};

// An end or a start of a piece on the circle, sorted along the direction of travel
struct Item
{
  double s;    // position along the circle in the direction of travel, 0...2pi
  double phi;  // direction of the piece at the same position, 0...pi
  std::size_t piece;
  bool start;
};

bool operator<(const Item& a, const Item& b)
{
  if (a.s != b.s)
    return a.s < b.s;
  return a.phi < b.phi;
}

double angle(const OGRRawPoint& p)
{
  double a = std::atan2(p.y, p.x);
  if (a < 0)
    a += PI2;
  return a;
}

// The position along the circle in the direction of travel
double position(const Circle& c, double theta)
{
  if (c.ccw)
    return theta;
  return (theta == 0 ? 0 : PI2 - theta);
}

// The order of pieces meeting at the same point: imagine the point expanded into a short arc
// travelled in the direction of travel. The directions u of the pieces from the point point to
// the kept side of the circle; the one closest to the backward tangent comes first.
Item make_item(
    const Circle& c, const OGRRawPoint& p, const OGRRawPoint& next, std::size_t piece, bool start)
{
  const double theta = angle(p);
  // Unit tangent in the direction of travel and the normal to the kept side
  double tx = -std::sin(theta);
  double ty = std::cos(theta);
  if (!c.ccw)
  {
    tx = -tx;
    ty = -ty;
  }
  double nx = -std::cos(theta);
  double ny = -std::sin(theta);
  if (!c.inside)
  {
    nx = -nx;
    ny = -ny;
  }
  const double ux = next.x - p.x;
  const double uy = next.y - p.y;
  const double along = ux * tx + uy * ty;
  const double across = ux * nx + uy * ny;
  // A piece along the tangent may be on the wrong side by a rounding error
  return Item{position(c, theta), std::atan2(std::max(across, 0.0), -along), piece, start};
}

// Split a ring into pieces. Returns Parts, Whole (all kept, not touching the circle) or
// NoParts (nothing kept).
//
// A piece ends at every point of the ring on the circle, also where the ring only touches the
// circle: the ring is then on the same side of the circle at both pieces, and the sorting of
// the ends decides how the parts of the result meet there. For example a hole touching the
// circle from the inside at two points divides the clipped circle into two polygons, and an
// exterior touching it from the outside is either connected to the whole circle (cutting a
// circle inside the exterior) or left as it is.
enum class RingStatus
{
  Parts,
  Whole,
  NoParts
};

RingStatus make_pieces(const Circle& c, const Points& ring, std::vector<Piece>& pieces)
{
  // Insert the intersections
  Points pts;
  pts.reserve(ring.size() + 8);
  std::vector<bool> on;
  for (std::size_t i = 0; i + 1 < ring.size(); i++)
  {
    pts.push_back(ring[i]);
    on.push_back(side(c, ring[i]) == Side::On);
    Points xs;
    intersections(c, ring[i], ring[i + 1], xs);
    for (const auto& p : xs)
    {
      pts.push_back(p);
      on.push_back(true);
    }
  }
  const std::size_t n = pts.size();

  // Is the segment from pts[i] to pts[i+1] kept
  std::vector<bool> keep(n);
  bool any_kept = false;
  bool any_on = false;
  for (std::size_t i = 0; i < n; i++)
  {
    keep[i] = kept(c, pts[i], pts[(i + 1) % n]);
    any_kept |= keep[i];
    any_on |= on[i];
  }

  if (!any_kept)
    return RingStatus::NoParts;
  if (!any_on)
    return RingStatus::Whole;  // all kept, since the kept side changes only on the circle

  for (std::size_t i = 0; i < n; i++)
  {
    if (!keep[i] || !on[i])
      continue;
    // A piece begins at vertex i on the circle and ends at the next one
    Piece piece;
    std::size_t j = i;
    piece.pts.push_back(pts[j]);
    do
    {
      j = (j + 1) % n;
      piece.pts.push_back(pts[j]);
    } while (!on[j]);
    pieces.push_back(std::move(piece));
  }
  return RingStatus::Parts;
}

// Add the points along the circle from the end of a piece to the start of the next one,
// excluding both, at the given position from the end point
void add_arc(const Circle& c, Points& pts, const OGRRawPoint& from, double span)
{
  const double s0 = position(c, angle(from));

  int n = static_cast<int>(std::ceil(span / c.step));
  if (c.maxlen > 0)
    n = std::max(n, static_cast<int>(std::ceil(span * c.r / c.maxlen)));

  // Points practically at the ends are dropped
  const double tiny = c.eps / c.r;
  for (int i = 1; i < n; i++)
  {
    const double offset = span * i / n;
    if (offset <= tiny || offset >= span - tiny)
      continue;
    const double theta = (c.ccw ? s0 + offset : PI2 - s0 - offset);
    pts.push_back(OGRRawPoint{c.r * std::cos(theta), c.r * std::sin(theta)});
  }
}

using RingPtr = std::unique_ptr<OGRLinearRing>;

bool less_point(const OGRRawPoint& a, const OGRRawPoint& b)
{
  return (a.x != b.x ? a.x < b.x : a.y < b.y);
}

// The rings found: exteriors are counter-clockwise and holes clockwise
struct Rings
{
  explicit Rings(const Circle& circle) : c(circle) {}

  void add(Points pts)
  {
    if (pts.size() < 4)
      return;
    const double area = signed_area(pts);
    if (area == 0)
      return;

    // Start from the smallest point in lexicographic order like OGR::normalize does to keep
    // the results stable
    const auto smallest = std::min_element(pts.begin(), pts.end() - 1, less_point);
    if (smallest != pts.begin())
    {
      std::rotate(pts.begin(), smallest, pts.end() - 1);
      pts.back() = pts.front();
    }

    for (auto& p : pts)
    {
      p.x += c.x;
      p.y += c.y;
    }

    RingPtr ring(new OGRLinearRing);
    ring->setPoints(static_cast<int>(pts.size()), pts.data());
    if (area > 0)
      exteriors.push_back(std::move(ring));
    else
      holes.push_back(std::move(ring));
  }

  // A ring which may touch itself: the loops between repeated points are separate rings
  void add_connected(const Points& pts)
  {
    Points stack;
    std::map<std::pair<double, double>, std::size_t> seen;  // the points in the stack

    for (std::size_t i = 0; i + 1 < pts.size(); i++)
    {
      const auto& p = pts[i];
      const auto key = std::make_pair(p.x, p.y);
      const auto pos = seen.find(key);
      if (pos == seen.end())
      {
        seen.emplace(key, stack.size());
        stack.push_back(p);
        continue;
      }
      // A loop from the earlier visit to this one
      const std::size_t first = pos->second;
      Points loop(stack.begin() + static_cast<std::ptrdiff_t>(first), stack.end());
      loop.push_back(p);
      add(loop);
      for (std::size_t j = first + 1; j < stack.size(); j++)
        seen.erase(std::make_pair(stack[j].x, stack[j].y));
      stack.resize(first + 1);
    }
    if (stack.empty())
      return;
    stack.push_back(stack.front());
    add(stack);
  }

  const Circle& c;
  std::vector<RingPtr> exteriors;
  std::vector<RingPtr> holes;
};

// Connect the pieces along the circle into rings
void connect(const Circle& c, std::vector<Piece>& pieces, Rings& rings)
{
  std::vector<Item> items;
  for (std::size_t i = 0; i < pieces.size(); i++)
  {
    const auto& pts = pieces[i].pts;
    items.push_back(make_item(c, pts.front(), pts[1], i, true));
    items.push_back(make_item(c, pts.back(), pts[pts.size() - 2], i, false));
  }
  std::sort(items.begin(), items.end());

  // The next start after each item in the direction of travel, found by going backwards
  // twice around the circle instead of scanning forward from each end, which would be
  // quadratic when many ends follow each other (possible only for invalid rings)
  const std::size_t m = items.size();
  std::vector<std::size_t> next_start(m);
  std::size_t following = 0;
  for (std::size_t k = 2 * m; k-- > 0;)
  {
    const std::size_t i = k % m;
    if (k < m)
      next_start[i] = following;
    if (items[i].start)
      following = i;
  }

  // The next start after the end of each piece, and the arc length to it
  std::vector<std::size_t> next(pieces.size());
  std::vector<double> span(pieces.size());
  for (std::size_t k = 0; k < m; k++)
  {
    if (items[k].start)
      continue;
    const std::size_t j = next_start[k];
    next[items[k].piece] = items[j].piece;
    double d = items[j].s - items[k].s;
    if (d < 0 || (d == 0 && j <= k))
      d += PI2;
    span[items[k].piece] = d;
  }

  std::vector<bool> used(pieces.size(), false);
  for (std::size_t i = 0; i < pieces.size(); i++)
  {
    if (used[i])
      continue;
    Points pts;
    std::size_t p = i;
    while (!used[p])
    {
      used[p] = true;
      const auto& piece = pieces[p].pts;
      for (const auto& pt : piece)
        if (pts.empty() || pt.x != pts.back().x || pt.y != pts.back().y)
          pts.push_back(pt);
      add_arc(c, pts, piece.back(), span[p]);
      p = next[p];
    }
    pts.push_back(pts.front());
    rings.add_connected(pts);
  }
}

// The whole circle in the direction of travel
Points circle_points(const Circle& c)
{
  Points pts;
  pts.push_back(OGRRawPoint{c.r, 0});
  add_arc(c, pts, pts.front(), PI2);
  pts.push_back(pts.front());
  return pts;
}

bool hole_inside(const OGRLinearRing& hole, const OGRLinearRing& exterior)
{
  OGREnvelope env1;
  OGREnvelope env2;
  hole.getEnvelope(&env1);
  exterior.getEnvelope(&env2);
  if (!env2.Contains(env1))
    return false;

  OGRPoint point;
  for (int i = 0, n = hole.getNumPoints(); i < n; i++)
  {
    hole.getPoint(i, &point);
    if (exterior.isPointOnRingBoundary(&point, 0) == 0)
      return exterior.isPointInRing(&point, 0) != 0;
  }
  return false;
}

void build(GeometryBuilder& builder, Rings& rings)
{
  std::vector<std::unique_ptr<OGRPolygon>> polygons;
  for (auto& exterior : rings.exteriors)
  {
    polygons.emplace_back(new OGRPolygon);
    polygons.back()->addRingDirectly(exterior.release());
  }

  if (polygons.empty())
    return;

  for (auto& hole : rings.holes)
  {
    if (polygons.size() == 1)
    {
      polygons.front()->addRingDirectly(hole.release());
      continue;
    }
    for (auto& poly : polygons)
      if (hole_inside(*hole, *poly->getExteriorRing()))
      {
        poly->addRingDirectly(hole.release());
        break;
      }
  }

  for (auto& poly : polygons)
    builder.add(poly.release());
}

}  // namespace

void CirclePolygonClipper::clip(const OGRPolygon& thePolygon,
                                GeometryBuilder& theBuilder,
                                double theX,
                                double theY,
                                double theRadius,
                                double theAngleStep,
                                double theMaximumSegmentLength,
                                bool keep_inside)
{
  try
  {
    if (thePolygon.IsEmpty() != 0)
      return;

    // A circle without an area contains nothing
    if (!(theRadius > 0))
    {
      if (!keep_inside)
        theBuilder.add(thePolygon.clone());
      return;
    }

    const Circle c{theX,
                   theY,
                   theRadius,
                   1e-11 * theRadius,
                   keep_inside,
                   keep_inside,
                   (theAngleStep > 0 ? std::min(theAngleStep, M_PI / 4) : M_PI / 180),
                   theMaximumSegmentLength};

    // The polygon is on the left hand side of the rings when the exterior is counter-clockwise
    // and the holes are clockwise

    const Points exterior = ring_points(*thePolygon.getExteriorRing(), c, false);
    if (exterior.size() < 4)
      return;

    if (std::none_of(exterior.begin(),
                     exterior.end(),
                     [&c](const OGRRawPoint& p) { return side(c, p) == Side::Out; }))
    {
      // The polygon is inside the circle
      if (keep_inside)
      {
        auto* poly = thePolygon.clone();
        OGR::normalize(*poly);
        theBuilder.add(poly);
      }
      return;
    }

    std::vector<Piece> pieces;
    Rings rings(c);

    const auto status = make_pieces(c, exterior, pieces);
    const bool exterior_parts = (status == RingStatus::Parts);

    if (!exterior_parts)
    {
      // The exterior does not go through the circle, which is then inside or outside it
      const bool surrounds =
          (status == RingStatus::NoParts) == keep_inside && center_inside(exterior);
      if (!surrounds)
      {
        if (!keep_inside)
          theBuilder.add(thePolygon.clone());  // nothing to cut
        return;
      }
    }

    std::vector<Points> kept_holes;

    for (int i = 0, n = thePolygon.getNumInteriorRings(); i < n; i++)
    {
      const Points hole = ring_points(*thePolygon.getInteriorRing(i), c, true);
      if (hole.size() < 4)
        continue;

      const auto holestatus = make_pieces(c, hole, pieces);

      if (holestatus == RingStatus::Whole)
      {
        // A hole inside the circle when clipping, outside the circle when cutting
        if (!keep_inside && !exterior_parts && center_inside(hole))
        {
          // The circle is in the hole, nothing to cut
          theBuilder.add(thePolygon.clone());
          return;
        }
        kept_holes.push_back(hole);
      }
      else if (holestatus == RingStatus::NoParts)
      {
        // When clipping the hole does not go through the circle, which may be in the hole.
        // When cutting the hole is in the circle and vanishes.
        if (keep_inside && !exterior_parts && center_inside(hole))
          return;
      }
    }

    // The exterior was not cut
    if (!keep_inside && !exterior_parts)
      rings.add(exterior);

    for (const auto& hole : kept_holes)
      rings.add(hole);

    if (pieces.empty())
    {
      // Nothing goes through the circle, which is inside the polygon
      rings.add(circle_points(c));
    }
    else
      connect(c, pieces, rings);

    build(theBuilder, rings);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

int CirclePolygonClipper::clipLine(const OGRLineString& theLine,
                                   double theX,
                                   double theY,
                                   double theRadius,
                                   bool keep_inside,
                                   std::vector<OGRLineString*>& theParts)
{
  try
  {
    const int n = theLine.getNumPoints();
    if (n < 1 || !(theRadius > 0))
      return 0;

    const Circle c{
        theX, theY, theRadius, 1e-11 * theRadius, keep_inside, keep_inside, M_PI / 180, 0};

    int position = 0;
    std::unique_ptr<OGRLineString> part;

    const auto add = [&part, &c](const OGRRawPoint& p)
    {
      if (!part)
        part = std::make_unique<OGRLineString>();
      part->addPoint(p.x + c.x, p.y + c.y);
    };
    const auto finish = [&part, &theParts]()
    {
      if (part && part->getNumPoints() > 1)
        theParts.push_back(part.release());
      part.reset();
    };

    OGRRawPoint prev{theLine.getX(0) - c.x, theLine.getY(0) - c.y};
    position |= (side(c, prev) == Side::Out ? Shape::Outside : Shape::Inside);

    for (int i = 1; i < n; i++)
    {
      const OGRRawPoint next{theLine.getX(i) - c.x, theLine.getY(i) - c.y};
      position |= (side(c, next) == Side::Out ? Shape::Outside : Shape::Inside);

      Points pts{prev};
      intersections(c, prev, next, pts);
      pts.push_back(next);

      for (std::size_t j = 1; j < pts.size(); j++)
      {
        const auto& p = pts[j - 1];
        const auto& q = pts[j];
        if (p.x == q.x && p.y == q.y)
          continue;
        const bool keep = kept(c, p, q);
        position |= (keep == keep_inside ? Shape::Inside : Shape::Outside);
        if (!keep)
        {
          finish();
          continue;
        }
        if (!part)
          add(p);
        add(q);
      }
      prev = next;
    }
    finish();
    return position;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

}  // namespace Fmi
