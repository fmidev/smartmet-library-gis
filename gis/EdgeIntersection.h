// ======================================================================
/*!
 * \brief Accurate intersection of a line segment with a rectangle edge
 *
 * The rectangle clippers calculate the point where a segment crosses
 * the line x=limit (or y=limit). The intersection points of different
 * segments with the same edge must keep their order along the edge, or
 * the clipped polygon may be reconnected around the entire rectangle.
 * Plain double precision arithmetic may swap the order of points which
 * are less than a few ulps apart, for example when a vertex is barely
 * outside the rectangle.
 *
 * The calculation is done using double-double arithmetic so that the
 * result is practically correctly rounded. Since rounding is monotonic,
 * the intersection points can then at worst coincide, but never swap.
 */
// ======================================================================

#pragma once

#include <cmath>

namespace Fmi
{
namespace EdgeIntersection
{
// Unevaluated sum hi+lo with |lo| <= ulp(hi)/2
struct DoubleDouble
{
  double hi;
  double lo;
};

inline DoubleDouble two_sum(double a, double b)
{
  const double s = a + b;
  const double bb = s - a;
  return {s, (a - (s - bb)) + (b - bb)};
}

inline DoubleDouble quick_two_sum(double a, double b)
{
  const double s = a + b;
  return {s, b - (s - a)};
}

inline DoubleDouble add(const DoubleDouble& a, const DoubleDouble& b)
{
  const DoubleDouble s = two_sum(a.hi, b.hi);
  const DoubleDouble t = two_sum(a.lo, b.lo);
  DoubleDouble r = quick_two_sum(s.hi, s.lo + t.hi);
  return quick_two_sum(r.hi, r.lo + t.lo);
}

inline DoubleDouble mul(const DoubleDouble& a, const DoubleDouble& b)
{
  const double p = a.hi * b.hi;
  const double e = std::fma(a.hi, b.hi, -p);
  return quick_two_sum(p, e + (a.hi * b.lo + a.lo * b.hi));
}

inline DoubleDouble div(const DoubleDouble& a, const DoubleDouble& b)
{
  // Long division with three partial quotients
  const double q1 = a.hi / b.hi;
  DoubleDouble r = add(a, mul({-q1, 0}, b));
  const double q2 = r.hi / b.hi;
  r = add(r, mul({-q2, 0}, b));
  const double q3 = r.hi / b.hi;
  return add(quick_two_sum(q1, q2), {q3, 0});
}

// ----------------------------------------------------------------------
/*!
 * \brief The y-coordinate where the segment (x1,y1)-(x2,y2) crosses x=limit
 *
 * Requires x1 != x2. Swap x and y to intersect with y=limit instead.
 */
// ----------------------------------------------------------------------

inline double crossing(double x1, double y1, double x2, double y2, double limit)
{
  // y1 + (y2 - y1) * (limit - x1) / (x2 - x1), the differences are exact
  const DoubleDouble dy = two_sum(y2, -y1);
  const DoubleDouble dl = two_sum(limit, -x1);
  const DoubleDouble dx = two_sum(x2, -x1);
  const DoubleDouble r = add({y1, 0}, div(mul(dy, dl), dx));
  return r.hi + r.lo;
}

// ----------------------------------------------------------------------
/*!
 * \brief Test whether a segment crosses x=xlimit after y=ylimit
 *
 * The crossing parameters are compared using double-double arithmetic. Requires x1 != x2
 * and y1 != y2.
 */
// ----------------------------------------------------------------------

inline bool crosses_x_last(double x1, double y1, double x2, double y2, double xlimit, double ylimit)
{
  const DoubleDouble tx = div(two_sum(xlimit, -x1), two_sum(x2, -x1));
  const DoubleDouble ty = div(two_sum(ylimit, -y1), two_sum(y2, -y1));
  return tx.hi > ty.hi || (tx.hi == ty.hi && tx.lo >= ty.lo);
}

// ----------------------------------------------------------------------
/*!
 * \brief Clip the start point of a segment to the box edges
 *
 * Nothing is clipped unless the point is truly outside the box. If the start point is in a
 * corner region, the segment enters the box through the edge it crosses last. The rounded
 * crossing with the other edge may fall exactly on the corner, which for a segment nearly
 * parallel to an edge may be far from the true entry point.
 *
 * If the point clipped to the x-limit is still outside in y-direction, the y-limit is clipped
 * using the original start point to avoid accumulating rounding errors.
 */
// ----------------------------------------------------------------------

inline void clip_to_edges(double& x1,
                          double& y1,
                          double x2,
                          double y2,
                          double xmin,
                          double ymin,
                          double xmax,
                          double ymax)
{
  const double ox = x1;
  const double oy = y1;

  const bool outside_x = (x1 < xmin || x1 > xmax);
  const bool outside_y = (y1 < ymin || y1 > ymax);
  const double xlimit = (x1 < xmin ? xmin : xmax);

  bool clip_x = outside_x;
  if (outside_x && outside_y && x1 != x2 && y1 != y2)
    clip_x = crosses_x_last(x1, y1, x2, y2, xlimit, (y1 < ymin ? ymin : ymax));

  if (clip_x && x1 != x2)
  {
    y1 = crossing(x1, y1, x2, y2, xlimit);
    x1 = xlimit;
  }

  if (y1 < ymin || y1 > ymax)
  {
    const double limit = (y1 < ymin ? ymin : ymax);
    x1 = ox;
    y1 = oy;
    if (y1 != y2)
    {
      x1 = crossing(y1, x1, y2, x2, limit);
      y1 = limit;
    }
  }
}

}  // namespace EdgeIntersection
}  // namespace Fmi
