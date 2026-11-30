#include "RectPolygonClipper.h"
#include "ClipperTools.h"
#include "EdgeIntersection.h"
#include "GeometryBuilder.h"
#include "OGR.h"
#include <macgyver/Exception.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <ogr_geometry.h>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Fmi
{
namespace
{
struct Rect
{
  double xmin;
  double ymin;
  double xmax;
  double ymax;
};

// In counter-clockwise order starting from the bottom left corner
enum Side
{
  Bottom = 0,
  Right = 1,
  Top = 2,
  Left = 3,
  NoSide = 4
};

using Points = std::vector<OGRRawPoint>;

// A point on the rectangle boundary. For a calculated intersection one coordinate is exactly
// on the side crossed, and lo is the low part of the double-double value of the other one.
// A vertex which is on the boundary has no side.
struct Crossing
{
  double x = 0;
  double y = 0;
  double lo = 0;
  Side side = NoSide;
};

// The position of a crossing along the boundary in the direction of travel, and the direction
// of the part at the crossing as an angle from the direction of travel
struct Position
{
  int edge = 0;
  double hi = 0;
  double lo = 0;
  double angle = 0;
};

bool operator<(const Position& a, const Position& b)
{
  if (a.edge != b.edge)
    return a.edge < b.edge;
  if (a.hi != b.hi)
    return a.hi < b.hi;
  if (a.lo != b.lo)
    return a.lo < b.lo;
  return a.angle > b.angle;  // the largest angle is met first when arriving along the boundary
}

// A part of a ring inside (clipping) or outside (cutting) the rectangle with both ends on the
// boundary. The directions are those of the original segments away from the boundary.
struct Piece
{
  Points pts;
  Crossing start;
  Crossing end;
  double start_dx = 0;
  double start_dy = 0;
  double end_dx = 0;
  double end_dy = 0;
  bool free_start = false;  // started at the first vertex of the ring, not on the boundary
  int ring = 0;             // the ring of the polygon
};

// The points of a connected ring which come from one ring of the polygon
struct Span
{
  int ring;
  std::size_t begin;
  std::size_t end;
};

enum class RingStatus
{
  NoParts,  // nothing of the ring is on the side to be kept
  Whole,    // the ring is on the side to be kept and does not touch the boundary
  Parts     // parts of the ring were stored
};

bool same(const OGRRawPoint& a, const OGRRawPoint& b)
{
  return a.x == b.x && a.y == b.y;
}

bool outside(const Rect& r, const OGRRawPoint& p)
{
  return p.x < r.xmin || p.x > r.xmax || p.y < r.ymin || p.y > r.ymax;
}

bool strictly_inside(const Rect& r, const OGRRawPoint& p)
{
  return p.x > r.xmin && p.x < r.xmax && p.y > r.ymin && p.y < r.ymax;
}

// Both points are outside on the same side of the rectangle
bool same_side(const Rect& r, const OGRRawPoint& p, const OGRRawPoint& q)
{
  return (p.x < r.xmin && q.x < r.xmin) || (p.x > r.xmax && q.x > r.xmax) ||
         (p.y < r.ymin && q.y < r.ymin) || (p.y > r.ymax && q.y > r.ymax);
}

// Both points are on the same side line of the rectangle
bool on_same_edge(const Rect& r, const Crossing& a, const Crossing& b)
{
  return (a.x == b.x && (a.x == r.xmin || a.x == r.xmax)) ||
         (a.y == b.y && (a.y == r.ymin || a.y == r.ymax));
}

// ----------------------------------------------------------------------
/*!
 * \brief The y-coordinate where the segment crosses x=limit in double-double precision
 *
 * The end points are used in a fixed order so that a segment gives the same result in both
 * directions. A low part which is mere noise is cleared so that crossings at exactly the same
 * point compare equal.
 */
// ----------------------------------------------------------------------

EdgeIntersection::DoubleDouble crossing(double x1, double y1, double x2, double y2, double limit)
{
  using namespace EdgeIntersection;

  if (x1 > x2)
  {
    std::swap(x1, x2);
    std::swap(y1, y2);
  }

  const DoubleDouble dy = two_sum(y2, -y1);
  const DoubleDouble dl = two_sum(limit, -x1);
  const DoubleDouble dx = two_sum(x2, -x1);
  DoubleDouble r = add({y1, 0}, div(mul(dy, dl), dx));

  const double scale = std::max({std::fabs(y1), std::fabs(y2), std::fabs(r.hi)});
  if (std::fabs(r.lo) <= scale * 0x1p-80)
    r.lo = 0;
  return r;
}

// ----------------------------------------------------------------------
/*!
 * \brief The point where a segment starting from outside point p enters the rectangle
 */
// ----------------------------------------------------------------------

bool entry(const Rect& r, const OGRRawPoint& p, const OGRRawPoint& q, Crossing& c)
{
  if (p.x < r.xmin || p.x > r.xmax)
  {
    const bool left = (p.x < r.xmin);
    const double limit = (left ? r.xmin : r.xmax);
    if (left ? q.x >= limit : q.x <= limit)
    {
      const auto y = crossing(p.x, p.y, q.x, q.y, limit);
      if (y.hi >= r.ymin && y.hi <= r.ymax)
      {
        c.x = limit;
        c.y = y.hi;
        c.lo = y.lo;
        c.side = (left ? Left : Right);
        return true;
      }
    }
  }

  if (p.y < r.ymin || p.y > r.ymax)
  {
    const bool bottom = (p.y < r.ymin);
    const double limit = (bottom ? r.ymin : r.ymax);
    if (bottom ? q.y >= limit : q.y <= limit)
    {
      const auto x = crossing(p.y, p.x, q.y, q.x, limit);
      if (x.hi >= r.xmin && x.hi <= r.xmax)
      {
        c.x = x.hi;
        c.y = limit;
        c.lo = x.lo;
        c.side = (bottom ? Bottom : Top);
        return true;
      }
    }
  }
  return false;
}

Crossing vertex(const OGRRawPoint& p)
{
  Crossing c;
  c.x = p.x;
  c.y = p.y;
  return c;
}

// ----------------------------------------------------------------------
/*!
 * \brief Collects the parts of one ring
 */
// ----------------------------------------------------------------------

class PieceBuilder
{
 public:
  PieceBuilder(std::vector<Piece>& thePieces) : itsPieces(thePieces), itsFirst(thePieces.size()) {}

  // Add a part of segment p-q from u to v. The crossings are null when the point is not on
  // the boundary.
  void add(const OGRRawPoint& p,
           const OGRRawPoint& q,
           const OGRRawPoint& u,
           const Crossing* ucross,
           const OGRRawPoint& v,
           const Crossing* vcross)
  {
    if (!itsOpen)
    {
      itsPiece = Piece();
      itsPiece.pts.push_back(u);
      if (ucross != nullptr)
        itsPiece.start = *ucross;
      else
        itsPiece.free_start = true;
      itsPiece.start_dx = q.x - p.x;
      itsPiece.start_dy = q.y - p.y;
      itsOpen = true;
    }
    if (!same(itsPiece.pts.back(), v))
      itsPiece.pts.push_back(v);

    if (vcross != nullptr)
    {
      itsPiece.end = *vcross;
      itsPiece.end_dx = p.x - q.x;
      itsPiece.end_dy = p.y - q.y;
      if (itsPiece.pts.size() >= 2)
        itsPieces.push_back(std::move(itsPiece));
      itsOpen = false;
    }
  }

  // The last part continues over the end of the ring into the first one
  RingStatus finish(Points& theWhole)
  {
    const bool first_free = (itsPieces.size() > itsFirst && itsPieces[itsFirst].free_start);

    if (itsOpen)
    {
      itsOpen = false;
      if (itsPieces.size() == itsFirst)
      {
        if (!itsPiece.free_start)
          return RingStatus::NoParts;
        theWhole = std::move(itsPiece.pts);
        return RingStatus::Whole;
      }
      if (first_free && !itsPiece.free_start)
      {
        auto& first = itsPieces[itsFirst];
        itsPiece.pts.insert(itsPiece.pts.end(), first.pts.begin() + 1, first.pts.end());
        first.pts = std::move(itsPiece.pts);
        first.start = itsPiece.start;
        first.start_dx = itsPiece.start_dx;
        first.start_dy = itsPiece.start_dy;
        first.free_start = false;

        // ClipBuilder joined the first part to the last one. Keeping the same order of the
        // parts keeps the order of the polygons in the result.
        std::rotate(itsPieces.begin() + static_cast<std::ptrdiff_t>(itsFirst),
                    itsPieces.begin() + static_cast<std::ptrdiff_t>(itsFirst) + 1,
                    itsPieces.end());
      }
    }

    // Should not happen: a part with a loose end cannot be connected
    if (itsPieces.size() > itsFirst && itsPieces[itsFirst].free_start)
      itsPieces.erase(itsPieces.begin() + static_cast<std::ptrdiff_t>(itsFirst));

    return (itsPieces.size() > itsFirst ? RingStatus::Parts : RingStatus::NoParts);
  }

  // The end of a line which is not a ring: a part with a loose end cannot be connected
  void finish_line()
  {
    itsOpen = false;
    if (itsPieces.size() > itsFirst && itsPieces[itsFirst].free_start)
      itsPieces.erase(itsPieces.begin() + static_cast<std::ptrdiff_t>(itsFirst));
  }

 private:
  std::vector<Piece>& itsPieces;
  std::size_t itsFirst;
  Piece itsPiece;
  bool itsOpen = false;
};

// ----------------------------------------------------------------------
/*!
 * \brief The part of a segment in the open rectangle
 */
// ----------------------------------------------------------------------

void clip_segment(const Rect& r, const OGRRawPoint& p, const OGRRawPoint& q, PieceBuilder& builder)
{
  const bool pin = strictly_inside(r, p);
  const bool qin = strictly_inside(r, q);

  if (pin && qin)
  {
    builder.add(p, q, p, nullptr, q, nullptr);
    return;
  }

  if (same_side(r, p, q))
    return;

  Crossing a = vertex(p);
  Crossing b = vertex(q);

  // An intersection is always found in exact arithmetic when the other end is inside. The
  // calculated one may however be missed when the segment passes through a corner, and the
  // part must still begin and end at the boundary.

  if (outside(r, p) && !entry(r, p, q, a))
  {
    if (!qin)
      return;
    a.x = std::min(std::max(p.x, r.xmin), r.xmax);
    a.y = std::min(std::max(p.y, r.ymin), r.ymax);
  }

  if (outside(r, q) && !entry(r, q, p, b))
  {
    if (!pin)
      return;
    b.x = std::min(std::max(q.x, r.xmin), r.xmax);
    b.y = std::min(std::max(q.y, r.ymin), r.ymax);
  }

  // The segment may touch the rectangle at a single point or run along an edge
  if (!pin && !qin && on_same_edge(r, a, b))
    return;

  const OGRRawPoint u(a.x, a.y);
  const OGRRawPoint v(b.x, b.y);
  if (same(u, v))
    return;

  builder.add(p, q, u, pin ? nullptr : &a, v, qin ? nullptr : &b);
}

// ----------------------------------------------------------------------
/*!
 * \brief The parts of a segment outside the closed rectangle
 */
// ----------------------------------------------------------------------

void cut_segment(const Rect& r, const OGRRawPoint& p, const OGRRawPoint& q, PieceBuilder& builder)
{
  const bool pout = outside(r, p);
  const bool qout = outside(r, q);

  if (!pout && !qout)
    return;

  if (same_side(r, p, q))
  {
    builder.add(p, q, p, nullptr, q, nullptr);
    return;
  }

  Crossing a;
  Crossing b;

  if (pout)
  {
    if (!entry(r, p, q, a))
    {
      if (qout)
      {
        // The segment passes by the rectangle
        builder.add(p, q, p, nullptr, q, nullptr);
        return;
      }
      // Not possible unless q is on the boundary
      a = vertex(q);
    }
    builder.add(p, q, p, nullptr, OGRRawPoint(a.x, a.y), &a);
  }

  if (qout)
  {
    if (!entry(r, q, p, b))
      b = (pout ? a : vertex(p));
    builder.add(p, q, OGRRawPoint(b.x, b.y), &b, q, nullptr);
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Extract the points of a ring in the given orientation without duplicates
 */
// ----------------------------------------------------------------------

Points ring_points(const OGRLinearRing& ring, bool clockwise)
{
  const int n = ring.getNumPoints();
  Points pts(n);
  if (n == 0)
    return pts;

  ring.getPoints(pts.data());
  if (OGR::isClockwise(ring) != clockwise)
    std::reverse(pts.begin(), pts.end());
  pts.erase(std::unique(pts.begin(), pts.end(), same), pts.end());
  if (!same(pts.front(), pts.back()))
    pts.push_back(pts.front());
  return pts;
}

RingStatus make_pieces(const Points& pts,
                       int ring,
                       const Rect& r,
                       bool keep_inside,
                       std::vector<Piece>& pieces,
                       Points& whole)
{
  const auto first = pieces.size();
  PieceBuilder builder(pieces);
  for (std::size_t i = 1; i < pts.size(); i++)
  {
    if (keep_inside)
      clip_segment(r, pts[i - 1], pts[i], builder);
    else
      cut_segment(r, pts[i - 1], pts[i], builder);
  }
  const auto status = builder.finish(whole);
  for (auto i = first; i < pieces.size(); i++)
    pieces[i].ring = ring;
  return status;
}

// ----------------------------------------------------------------------
/*!
 * \brief Position of a crossing along the boundary
 *
 * Each corner starts an edge in the direction of travel. A calculated crossing which is
 * rounded to a corner stays on the side it crossed, so that its order with respect to the
 * other crossings near the corner is kept. When clipping, a crossing exactly at a corner is
 * placed like a vertex at the corner so that all parts meeting there are ordered by their
 * direction. When cutting, the side crossed already agrees with the order of the directions.
 */
// ----------------------------------------------------------------------

Position make_position(const Rect& r, const Crossing& c, double dx, double dy, bool ccw)
{
  Side side = c.side;
  double lo = c.lo;

  const bool corner = (c.x == r.xmin || c.x == r.xmax) && (c.y == r.ymin || c.y == r.ymax);
  if (ccw && corner && lo == 0)
    side = NoSide;

  if (side == NoSide)
  {
    lo = 0;
    if (ccw)
    {
      if (c.y == r.ymin && c.x < r.xmax)
        side = Bottom;
      else if (c.x == r.xmax && c.y < r.ymax)
        side = Right;
      else if (c.y == r.ymax && c.x > r.xmin)
        side = Top;
      else
        side = Left;
    }
    else
    {
      if (c.x == r.xmin && c.y < r.ymax)
        side = Left;
      else if (c.y == r.ymax && c.x < r.xmax)
        side = Top;
      else if (c.x == r.xmax && c.y > r.ymin)
        side = Right;
      else
        side = Bottom;
    }
  }

  // Direction of travel along the side, counter-clockwise
  double fx = 0;
  double fy = 0;
  Position pos;
  switch (side)
  {
    case Bottom:
      fx = 1;
      pos.hi = c.x;
      pos.lo = lo;
      break;
    case Right:
      fy = 1;
      pos.hi = c.y;
      pos.lo = lo;
      break;
    case Top:
      fx = -1;
      pos.hi = -c.x;
      pos.lo = -lo;
      break;
    default:
      fy = -1;
      pos.hi = -c.y;
      pos.lo = -lo;
      break;
  }

  pos.edge = side;
  if (!ccw)
  {
    pos.edge = 3 - side;
    pos.hi = -pos.hi;
    pos.lo = -pos.lo;
    fx = -fx;
    fy = -fy;
  }

  pos.angle = std::atan2(fx * dy - fy * dx, fx * dx + fy * dy);
  if (pos.angle < 0)
    pos.angle += 2 * M_PI;

  return pos;
}

// The corner starting the given edge in the direction of travel
OGRRawPoint corner(const Rect& r, int edge, bool ccw)
{
  switch (edge)
  {
    case 0:
      return {r.xmin, r.ymin};
    case 1:
      return (ccw ? OGRRawPoint(r.xmax, r.ymin) : OGRRawPoint(r.xmin, r.ymax));
    case 2:
      return {r.xmax, r.ymax};
    default:
      return (ccw ? OGRRawPoint(r.xmin, r.ymax) : OGRRawPoint(r.xmax, r.ymin));
  }
}

// Move along the boundary to the given point so that no new edge is longer than the maximum
void add_boundary_point(Points& pts, OGRRawPoint p, double max_length)
{
  if (!pts.empty())
  {
    const auto last = pts.back();
    if (same(last, p))
      return;
    if (max_length > 0)
    {
      const double length = std::hypot(p.x - last.x, p.y - last.y);
      if (length > max_length)
      {
        const int n = static_cast<int>(std::ceil(length / max_length));
        for (int i = 1; i < n; i++)
          pts.emplace_back(last.x + (p.x - last.x) * i / n, last.y + (p.y - last.y) * i / n);
      }
    }
  }
  pts.push_back(p);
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

bool center_inside(const Points& pts, const Rect& r)
{
  return point_inside(pts, 0.5 * (r.xmin + r.xmax), 0.5 * (r.ymin + r.ymax));
}

using RingPtr = std::unique_ptr<OGRLinearRing>;

bool less_point(const OGRRawPoint& a, const OGRRawPoint& b)
{
  return (a.x != b.x ? a.x < b.x : a.y < b.y);
}

// The rings found: exteriors are counter-clockwise and holes clockwise
struct Rings
{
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

    RingPtr ring(new OGRLinearRing);
    ring->setPoints(static_cast<int>(pts.size()), pts.data());
    if (area > 0)
      exteriors.push_back(std::move(ring));
    else
      holes.push_back(std::move(ring));
  }

  // A ring whose kind is known
  void add(Points pts, bool exterior)
  {
    if ((signed_area(pts) > 0) != exterior)
      std::reverse(pts.begin(), pts.end());
    add(std::move(pts));
  }

  std::vector<RingPtr> exteriors;
  std::vector<RingPtr> holes;
};

// ----------------------------------------------------------------------
/*!
 * \brief Add a connected ring, which may touch itself
 *
 * The parts of a ring which passes through the same point twice are separate rings: for
 * example a hole touching the rectangle from the inside is connected to the boundary when
 * clipping, and becomes a hole of the clipped polygon again. An exterior and a hole which
 * touch each other inside the rectangle may also end up in the same ring.
 */
// ----------------------------------------------------------------------

// The rings of a valid polygon do not touch themselves, hence a point can be repeated only on
// the boundary of the rectangle or where different rings of the polygon touch each other.
// Only the points in the envelopes of the other rings need to be examined for the latter.

bool has_repeated_points(const Points& pts, const std::vector<Span>& spans, const Rect& r)
{
  Points candidates;
  for (std::size_t i = 0; i + 1 < pts.size(); i++)
    if (!strictly_inside(r, pts[i]) && !outside(r, pts[i]))
      candidates.push_back(pts[i]);

  // The envelopes of the rings in the order met, found by the ring number
  std::vector<std::pair<int, Rect>> envelopes;
  std::unordered_map<int, std::size_t> envelope_index;
  for (const auto& span : spans)
  {
    const auto pos = envelope_index.find(span.ring);
    std::size_t index = 0;
    if (pos != envelope_index.end())
      index = pos->second;
    else
    {
      const auto& p = pts[span.begin];
      index = envelopes.size();
      envelope_index.emplace(span.ring, index);
      envelopes.emplace_back(span.ring, Rect{p.x, p.y, p.x, p.y});
    }
    auto& env = envelopes[index].second;
    for (auto i = span.begin; i < span.end; i++)
    {
      env.xmin = std::min(env.xmin, pts[i].x);
      env.xmax = std::max(env.xmax, pts[i].x);
      env.ymin = std::min(env.ymin, pts[i].y);
      env.ymax = std::max(env.ymax, pts[i].y);
    }
  }

  if (envelopes.size() > 1)
  {
    const bool all = (envelopes.size() > 8);
    for (const auto& span : spans)
      for (auto i = span.begin; i < span.end && i + 1 < pts.size(); i++)
      {
        const auto& p = pts[i];
        if (!strictly_inside(r, p) && !outside(r, p))
          continue;  // already a candidate
        bool candidate = all;
        for (std::size_t j = 0; !candidate && j < envelopes.size(); j++)
          candidate = (envelopes[j].first != span.ring && !outside(envelopes[j].second, p));
        if (candidate)
          candidates.push_back(p);
      }
  }

  std::sort(candidates.begin(), candidates.end(), less_point);
  return std::adjacent_find(candidates.begin(), candidates.end(), same) != candidates.end();
}

void add_connected_ring(
    const Points& pts, const std::vector<Span>& spans, const Rect& r, Rings& rings, bool exterior)
{
  // Quick exit for the common case of no repeated points
  if (!has_repeated_points(pts, spans, r))
  {
    // A ring broken by a projection may intersect itself, and may then seem to be a hole
    if (exterior)
      rings.add(pts, true);
    else
      rings.add(pts);
    return;
  }

  // A point where the ring is split may be left as a needless vertex in the middle of a new
  // edge along the boundary of the rectangle
  const auto needless = [&r](const OGRRawPoint& a, const OGRRawPoint& b, const OGRRawPoint& c)
  {
    return (a.x == b.x && b.x == c.x && (b.x == r.xmin || b.x == r.xmax)) ||
           (a.y == b.y && b.y == c.y && (b.y == r.ymin || b.y == r.ymax));
  };

  // Add a closed loop whose first point is a split point
  const auto add_loop = [&rings, &needless](Points& loop)
  {
    const auto n = loop.size();
    if (n > 4 && needless(loop[n - 2], loop[0], loop[1]))
    {
      loop.erase(loop.begin());
      loop.back() = loop.front();
    }
    rings.add(loop);
  };

  Points stack;
  std::unordered_set<ClipperTools::PointKey, ClipperTools::PointKeyHash> splits;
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
    add_loop(loop);

    for (std::size_t j = first + 1; j < stack.size(); j++)
      seen.erase(std::make_pair(stack[j].x, stack[j].y));
    stack.resize(first + 1);
    splits.insert(ClipperTools::PointKey{p.x, p.y});
  }

  if (stack.empty())
    return;

  // Remove the needless split points from what is left
  Points rest;
  const auto n = stack.size();
  for (std::size_t i = 0; i < n; i++)
  {
    const auto& p = stack[i];
    const bool split = (splits.count(ClipperTools::PointKey{p.x, p.y}) > 0);
    if (n > 3 && split && needless(stack[(i + n - 1) % n], p, stack[(i + 1) % n]))
      continue;
    rest.push_back(p);
  }
  rest.push_back(rest.front());
  rings.add(rest);
}

Points box_points(const Rect& r, bool ccw, double max_length)
{
  Points pts;
  pts.emplace_back(r.xmin, r.ymin);
  for (int edge = 1; edge < 4; edge++)
    add_boundary_point(pts, corner(r, edge, ccw), max_length);
  add_boundary_point(pts, pts.front(), max_length);
  return pts;
}

// ----------------------------------------------------------------------
/*!
 * \brief Move the ends of the parts which are within a tolerance of each other to the same point
 *
 * The order of the ends of the parts at the same point of the boundary is that of their
 * directions. The coordinates of projected rings are however not exact: an edge and a vertex
 * of another ring which were at the same point of the boundary before the projection are
 * not quite there after it, and their order would be decided by the rounding errors.
 */
// ----------------------------------------------------------------------

// Returns true if a part which was removed since its ends became the same point had the
// rectangle on its left hand side. If no parts are left, the rectangle is then inside the
// polygon.

bool unify_ends(std::vector<Piece>& pieces, const Rect& r, double tolerance)
{
  struct End
  {
    double s;  // distance along the boundary counter-clockwise from the bottom left corner
    std::size_t piece;
    bool start;
  };

  const double w = r.xmax - r.xmin;
  const double h = r.ymax - r.ymin;
  const double perimeter = 2 * (w + h);

  const auto distance = [&r, w, h](const Crossing& c)
  {
    const auto pos = make_position(r, c, 1, 1, true);
    switch (pos.edge)
    {
      case Bottom:
        return c.x - r.xmin;
      case Right:
        return w + (c.y - r.ymin);
      case Top:
        return w + h + (r.xmax - c.x);
      default:
        return 2 * w + h + (r.ymax - c.y);
    }
  };

  std::vector<End> ends;
  ends.reserve(2 * pieces.size());
  for (std::size_t i = 0; i < pieces.size(); i++)
  {
    ends.push_back({distance(pieces[i].start), i, true});
    ends.push_back({distance(pieces[i].end), i, false});
  }
  if (ends.size() < 2)
    return false;

  // The parts which go around the boundary from their end to their start the long way
  std::vector<bool> surrounds(pieces.size(), false);
  for (std::size_t i = 0; i < pieces.size(); i++)
  {
    double d = ends[2 * i].s - ends[2 * i + 1].s;
    if (d < 0)
      d += perimeter;
    surrounds[i] = (d > perimeter / 2);
  }

  std::stable_sort(ends.begin(), ends.end(), [](const End& a, const End& b) { return a.s < b.s; });

  // Begin from the first end after a gap so that a group of ends at the bottom left corner
  // is not handled in two parts
  std::size_t first = 0;
  for (std::size_t i = 0; i < ends.size(); i++)
  {
    const auto& prev = ends[(i + ends.size() - 1) % ends.size()];
    double gap = ends[i].s - prev.s;
    if (i == 0)
      gap += perimeter;
    if (gap > tolerance)
    {
      first = i;
      break;
    }
  }
  std::rotate(ends.begin(), ends.begin() + static_cast<std::ptrdiff_t>(first), ends.end());

  const auto crossing = [&pieces](const End& e) -> Crossing&
  { return (e.start ? pieces[e.piece].start : pieces[e.piece].end); };

  const auto gap = [perimeter](const End& a, const End& b)
  {
    const double d = b.s - a.s;
    return (d < 0 ? d + perimeter : d);
  };

  bool moved = false;

  for (std::size_t i = 0; i < ends.size();)
  {
    std::size_t j = i + 1;
    while (j < ends.size() && gap(ends[i], ends[j]) <= tolerance)
      ++j;

    if (j - i > 1)
    {
      // A vertex on the boundary is preferred to a calculated intersection
      std::size_t best = i;
      for (std::size_t k = i; k < j; k++)
        if (crossing(ends[k]).side == NoSide)
        {
          best = k;
          break;
        }
      const Crossing c = crossing(ends[best]);
      for (std::size_t k = i; k < j; k++)
      {
        auto& other = crossing(ends[k]);
        if (other.x == c.x && other.y == c.y && other.lo == c.lo && other.side == c.side)
          continue;
        other = c;
        auto& pts = pieces[ends[k].piece].pts;
        (ends[k].start ? pts.front() : pts.back()) = OGRRawPoint(c.x, c.y);
        moved = true;
      }
    }
    i = j;
  }

  if (!moved)
    return false;

  // A part may have lost its extent
  bool surrounded = false;
  std::vector<Piece> kept;
  kept.reserve(pieces.size());
  for (std::size_t i = 0; i < pieces.size(); i++)
  {
    auto& pts = pieces[i].pts;
    pts.erase(std::unique(pts.begin(), pts.end(), same), pts.end());
    if (pts.size() >= 2)
      kept.push_back(std::move(pieces[i]));
    else if (surrounds[i])
      surrounded = true;
  }
  pieces = std::move(kept);
  return surrounded;
}

// ----------------------------------------------------------------------
/*!
 * \brief Connect the parts into rings along the boundary
 */
// ----------------------------------------------------------------------

void connect(std::vector<Piece>& pieces,
             const Rect& r,
             bool ccw,
             double max_length,
             Rings& rings,
             bool projected = false)
{
  struct Event
  {
    Position pos;
    std::size_t piece;
    bool start;
  };

  const std::size_t n = pieces.size();

  std::vector<Position> starts(n);
  std::vector<Position> ends(n);
  std::vector<Event> events;
  events.reserve(2 * n);
  for (std::size_t i = 0; i < n; i++)
  {
    const auto& piece = pieces[i];
    starts[i] = make_position(r, piece.start, piece.start_dx, piece.start_dy, ccw);
    ends[i] = make_position(r, piece.end, piece.end_dx, piece.end_dy, ccw);
    events.push_back({starts[i], i, true});
    events.push_back({ends[i], i, false});
  }

  std::stable_sort(
      events.begin(), events.end(), [](const Event& a, const Event& b) { return a.pos < b.pos; });

  // A part which begins where another one ends and in the same direction leaves nothing
  // between them. With inexact coordinates the directions are not quite the same, and their
  // order might say that everything else is between them instead. This happens when a
  // projection collapses a ring into a line which is traversed there and back.

  if (projected)
  {
    const double angle_tolerance = 1e-9;

    bool swapped = true;
    for (std::size_t round = 0; swapped && round < events.size(); round++)
    {
      swapped = false;
      for (std::size_t i = 1; i < events.size(); i++)
      {
        auto& a = events[i - 1];
        auto& b = events[i];
        if (a.start && !b.start && a.pos.edge == b.pos.edge && a.pos.hi == b.pos.hi &&
            a.pos.lo == b.pos.lo && std::fabs(a.pos.angle - b.pos.angle) <= angle_tolerance)
        {
          std::swap(a, b);
          swapped = true;
        }
      }
    }
  }

  // The end of a part is connected to the next start of a part which is still free. The free
  // starts are kept in an ordered set, since scanning the events after each end would be
  // quadratic when many ends follow each other (possible only for invalid rings).

  const std::size_t m = events.size();
  std::vector<std::size_t> next(n, n);
  std::vector<bool> wrapped(n, false);

  std::set<std::size_t> free_starts;
  for (std::size_t i = 0; i < m; i++)
    if (events[i].start)
      free_starts.insert(free_starts.end(), i);

  for (std::size_t i = 0; i < m && !free_starts.empty(); i++)
  {
    if (events[i].start)
      continue;
    auto pos = free_starts.upper_bound(i);
    if (pos == free_starts.end())
      pos = free_starts.begin();
    const std::size_t j = *pos;
    free_starts.erase(pos);
    next[events[i].piece] = events[j].piece;
    wrapped[events[i].piece] = (j < i);
  }

  std::vector<bool> used(n, false);

  for (std::size_t i = 0; i < n; i++)
  {
    if (used[i])
      continue;

    Points pts;
    std::vector<Span> spans;
    std::size_t current = i;
    while (true)
    {
      used[current] = true;
      auto& piece = pieces[current];
      const auto count = piece.pts.size();
      if (pts.empty())
        pts = std::move(piece.pts);
      else
      {
        add_boundary_point(pts, piece.pts.front(), max_length);
        pts.insert(pts.end(), piece.pts.begin() + 1, piece.pts.end());
      }
      spans.push_back({piece.ring, pts.size() - count, pts.size()});

      const std::size_t j = next[current];
      if (j == n)
        break;

      // Walk the corners to the next part
      int edge = ends[current].edge;
      const int last = starts[j].edge;
      if (wrapped[current])
      {
        while (++edge < 4)
          add_boundary_point(pts, corner(r, edge, ccw), max_length);
        edge = -1;
      }
      while (++edge <= last)
        add_boundary_point(pts, corner(r, edge, ccw), max_length);

      if (used[j])
        break;
      current = j;
    }

    add_boundary_point(pts, pts.front(), max_length);
    if (!same(pts.front(), pts.back()))
      pts.push_back(pts.front());

    add_connected_ring(pts, spans, r, rings, projected);
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Test whether a hole is inside an exterior ring, which it may touch
 */
// ----------------------------------------------------------------------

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

// ----------------------------------------------------------------------
/*!
 * \brief Connecting runs clipped by the caller
 */
// ----------------------------------------------------------------------

class RectPolygonClipper::RunConnector::Impl
{
 public:
  Rect rect{0, 0, 0, 0};
  std::vector<Piece> pieces;
  Rings rings;
  int ring = 0;                 // counter for the runs
  bool covered = false;         // the rectangle is inside the exterior
  double tolerance = 0;         // the ends of the parts this close are at the same point
  bool exterior_parts = false;  // the exterior goes through the rectangle
};

RectPolygonClipper::RunConnector::RunConnector(
    double theXMin, double theYMin, double theXMax, double theYMax, double theTolerance)
    : itsImpl(new Impl)
{
  itsImpl->rect = Rect{theXMin, theYMin, theXMax, theYMax};
  itsImpl->tolerance = theTolerance;
}

RectPolygonClipper::RunConnector::~RunConnector() = default;

void RectPolygonClipper::RunConnector::addRectangle()
{
  itsImpl->covered = true;
}

bool RectPolygonClipper::RunConnector::addRun(const OGRLineString& theRun, bool exterior)
{
  try
  {
    // The rectangle cannot be inside a run without an extent

    const int n = theRun.getNumPoints();
    if (n < 2)
      return true;

    auto& impl = *itsImpl;
    const Rect& r = impl.rect;

    Points pts(n);
    theRun.getPoints(pts.data());
    pts.erase(std::unique(pts.begin(), pts.end(), same), pts.end());

    if (pts.size() < 2)
      return true;

    const auto first = impl.pieces.size();
    const int id = impl.ring++;

    if (same(pts.front(), pts.back()))
    {
      if (pts.size() < 4)
        return true;

      // A ring which does not go outside the rectangle is kept as it is, and its kind is
      // trusted instead of its orientation, which a projection may have changed. Should
      // the ring touch the boundary and be oriented as expected, it is however connected
      // along the boundary like the rings which go outside, to get a valid result.

      const auto is_outside = [&r](const OGRRawPoint& p) { return outside(r, p); };
      const auto is_inside = [&r](const OGRRawPoint& p) { return strictly_inside(r, p); };

      const bool oriented = ((signed_area(pts) > 0) == exterior);

      if (std::all_of(pts.begin(), pts.end(), is_inside) ||
          (!oriented && std::none_of(pts.begin(), pts.end(), is_outside)))
      {
        impl.rings.add(std::move(pts), exterior);
        return true;
      }

      Points whole;
      const auto status = make_pieces(pts, id, r, true, impl.pieces, whole);
      if (status == RingStatus::Whole)
      {
        impl.rings.add(std::move(whole), exterior);
        return true;
      }
    }
    else
    {
      PieceBuilder builder(impl.pieces);
      for (std::size_t i = 1; i < pts.size(); i++)
        clip_segment(r, pts[i - 1], pts[i], builder);
      builder.finish_line();
      for (auto i = first; i < impl.pieces.size(); i++)
        impl.pieces[i].ring = id;
    }

    // Only a ring can have the rectangle inside it
    if (impl.pieces.size() == first)
      return !same(pts.front(), pts.back());

    if (exterior)
      impl.exterior_parts = true;
    return true;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

void RectPolygonClipper::RunConnector::build(GeometryBuilder& theBuilder,
                                             double theMaximumSegmentLength)
{
  try
  {
    auto& impl = *itsImpl;
    const Rect& r = impl.rect;

    if (!(r.xmin < r.xmax && r.ymin < r.ymax))
      return;

    if (impl.covered || impl.exterior_parts)
    {
      const bool had_parts = !impl.pieces.empty();
      bool surrounded = false;
      if (impl.tolerance > 0)
        surrounded = unify_ends(impl.pieces, r, impl.tolerance);

      if (impl.pieces.empty())
      {
        // Either nothing went through the boundary, or only parts cutting a corner by less
        // than the tolerance did
        if (had_parts ? surrounded : impl.covered)
          impl.rings.add(box_points(r, true, theMaximumSegmentLength));
      }
      else
        connect(impl.pieces,
                r,
                true,
                theMaximumSegmentLength,
                impl.rings,
                /* projected = */ true);
    }

    // Otherwise the exterior is inside the rectangle or missing, and no hole can go through
    // the boundary of the rectangle

    Fmi::build(theBuilder, impl.rings);

    impl.pieces.clear();
    impl.rings = Rings();
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

void RectPolygonClipper::clip(const OGRPolygon& thePolygon,
                              GeometryBuilder& theBuilder,
                              double theXMin,
                              double theYMin,
                              double theXMax,
                              double theYMax,
                              double theMaximumSegmentLength,
                              bool keep_inside)
{
  try
  {
    if (thePolygon.IsEmpty() != 0)
      return;

    const Rect r{theXMin, theYMin, theXMax, theYMax};

    // A rectangle without an area contains nothing
    if (!(r.xmin < r.xmax && r.ymin < r.ymax))
    {
      if (!keep_inside)
        theBuilder.add(thePolygon.clone());
      return;
    }

    // The polygon is on the left hand side of the rings when the exterior is counter-clockwise
    // and the holes are clockwise

    const Points exterior = ring_points(*thePolygon.getExteriorRing(), false);
    if (exterior.size() < 4)
      return;

    if (std::none_of(
            exterior.begin(), exterior.end(), [&r](const OGRRawPoint& p) { return outside(r, p); }))
    {
      // The polygon is inside the rectangle
      if (keep_inside)
      {
        auto* poly = thePolygon.clone();
        OGR::normalize(*poly);
        theBuilder.add(poly);
      }
      return;
    }

    std::vector<Piece> pieces;
    Rings rings;
    Points whole;

    const auto status = make_pieces(exterior, 0, r, keep_inside, pieces, whole);
    const bool exterior_parts = (status == RingStatus::Parts);

    if (!exterior_parts)
    {
      // The exterior does not go through the rectangle, which is then inside or outside it
      const bool surrounds = center_inside(exterior, r);
      if (keep_inside)
      {
        if (!surrounds)
          return;
      }
      else
      {
        if (!surrounds)
        {
          // Nothing to cut
          theBuilder.add(thePolygon.clone());
          return;
        }
      }
    }

    std::vector<Points> kept_holes;

    for (int i = 0, n = thePolygon.getNumInteriorRings(); i < n; i++)
    {
      const Points hole = ring_points(*thePolygon.getInteriorRing(i), true);
      if (hole.size() < 4)
        continue;

      const auto holestatus = make_pieces(hole, i + 1, r, keep_inside, pieces, whole);

      if (holestatus == RingStatus::Whole)
      {
        // A hole inside the rectangle when clipping, outside the rectangle when cutting
        if (!keep_inside && !exterior_parts && center_inside(hole, r))
        {
          // The rectangle is in the hole, nothing to cut
          theBuilder.add(thePolygon.clone());
          return;
        }
        kept_holes.push_back(whole);
      }
      else if (holestatus == RingStatus::NoParts)
      {
        // When clipping the hole does not go through the rectangle, which may be in the hole.
        // When cutting the hole is in the rectangle and vanishes.
        if (keep_inside && !exterior_parts && center_inside(hole, r))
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
      // Nothing goes through the boundary of the rectangle, which is inside the polygon
      rings.add(box_points(r, keep_inside, theMaximumSegmentLength));
    }
    else
      connect(pieces, r, keep_inside, theMaximumSegmentLength, rings);

    build(theBuilder, rings);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

}  // namespace Fmi
