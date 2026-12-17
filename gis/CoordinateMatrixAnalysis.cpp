#include "CoordinateMatrixAnalysis.h"
#include "CoordinateMatrix.h"
#include <macgyver/Exception.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <vector>

namespace Fmi
{
namespace
{
// We discard any grid cell whose bbox exceeds 1000 kilometers in size

const double cell_size_limit = 1000 * 1000;

// A thin cell whose long edges are this many times longer than the same edges of the cells
// beside it has been stretched across a projection discontinuity

const double discontinuity_limit = 10;

enum class Handedness
{
  ClockwiseConvex,
  CounterClockwiseConvex,
  Invalid,
  NotConvex,
  Huge,
  Oblong,
};

// Length of the edge between two grid points
double edge_length(
    const CoordinateMatrix& coords, std::size_t i1, std::size_t j1, std::size_t i2, std::size_t j2)
{
  return std::hypot(coords.x(i2, j2) - coords.x(i1, j1), coords.y(i2, j2) - coords.y(i1, j1));
}

// The longer one of the row edges of a cell, NaN if either one is missing
double row_edge(const CoordinateMatrix& coords, std::size_t i, std::size_t j)
{
  const auto bottom = edge_length(coords, i, j, i + 1, j);
  const auto top = edge_length(coords, i, j + 1, i + 1, j + 1);
  return (std::isnan(bottom) || std::isnan(top) ? std::nan("") : std::max(bottom, top));
}

// The longer one of the column edges of a cell, NaN if either one is missing
double column_edge(const CoordinateMatrix& coords, std::size_t i, std::size_t j)
{
  const auto left = edge_length(coords, i, j, i, j + 1);
  const auto right = edge_length(coords, i + 1, j, i + 1, j + 1);
  return (std::isnan(left) || std::isnan(right) ? std::nan("") : std::max(left, right));
}

// ----------------------------------------------------------------------
/*!
 * \brief Test whether a thin cell has been stretched across a projection discontinuity
 *
 * Cells are thin also where the grid converges or the projection stretches it smoothly,
 * for example near the poles of a latlon grid in a polar map, where the meridians converge
 * into a point. Those cells are about as long as the cells beside them. A cell stretched
 * across a discontinuity is much longer than the cells beside it, since their edges along
 * the long edges of the cell do not cross the discontinuity.
 */
// ----------------------------------------------------------------------

bool is_discontinuous(const CoordinateMatrix& coords, std::size_t i, std::size_t j)
{
  const auto nx = coords.width();
  const auto ny = coords.height();

  const auto rows = row_edge(coords, i, j);
  const auto columns = column_edge(coords, i, j);

  // The same edges of the cells on both sides of the long edges, NaN if there are none. Note
  // that std::fmax ignores a NaN argument.
  auto beside = std::nan("");
  if (rows >= columns)
  {
    if (i > 0)
      beside = std::fmax(beside, row_edge(coords, i - 1, j));
    if (i + 2 < nx)
      beside = std::fmax(beside, row_edge(coords, i + 1, j));
  }
  else
  {
    if (j > 0)
      beside = std::fmax(beside, column_edge(coords, i, j - 1));
    if (j + 2 < ny)
      beside = std::fmax(beside, column_edge(coords, i, j + 1));
  }

  // A cell which cannot be compared with others is judged by its shape alone
  if (std::isnan(beside))
    return true;

  return std::max(rows, columns) >= discontinuity_limit * beside;
}

// ----------------------------------------------------------------------
/*!
 * A polygon is convex if all cross products of adjacent edges are of the same sign,
 * and the sign itself says whether the polygon is clockwise or not.
 * Ref: http://www.easywms.com/node/3602
 * We must disallow non-convex cells such as V-shaped ones, since the intersections
 * formulas may then produce values outside the cell.
 *
 * Note that we permit colinear adjacent edges, since for example in latlon grids
 * the poles are represented by multiple grid points. This test thus passes the
 * triangles next to a pole, which is a point in a polar map, and the redundant
 * case of a rectangle with no area. The rest of the code can handle them.
 */
// ----------------------------------------------------------------------

Handedness analyze_cell(const CoordinateMatrix& coords, std::size_t i, std::size_t j)
{
  try
  {
    const auto x1 = coords.x(i, j);
    const auto y1 = coords.y(i, j);
    const auto x2 = coords.x(i, j + 1);
    const auto y2 = coords.y(i, j + 1);
    const auto x3 = coords.x(i + 1, j + 1);
    const auto y3 = coords.y(i + 1, j + 1);
    const auto x4 = coords.x(i + 1, j);
    const auto y4 = coords.y(i + 1, j);

    // Disallow cells with any invalid coordinates
    if (std::isnan(x1) || std::isnan(y1) || std::isnan(x2) || std::isnan(y2) || std::isnan(x3) ||
        std::isnan(y3) || std::isnan(x4) || std::isnan(y4))
      return Handedness::Invalid;

    // Check for oblong cells which typically occur at projection discontinuities. One could
    // use the Polsby-Popper test here, but calculating the edge lengths in addition to the
    // areas below would be slower than simply testing the cell bbox. Only the thin cells are
    // compared with the cells beside them.

    const auto xmin = std::min({x1, x2, x3, x4});
    const auto xmax = std::max({x1, x2, x3, x4});
    const auto ymin = std::min({y1, y2, y3, y4});
    const auto ymax = std::max({y1, y2, y3, y4});

    const auto dx = xmax - xmin;
    const auto dy = ymax - ymin;

    // Empty cell?
    if (dx == 0 || dy == 0)
      return Handedness::Invalid;

    // Huge cell? (most likely due to projection instabilities)
    // if (!wraparound)
    {
      if (dx >= cell_size_limit || dy >= cell_size_limit)
        return Handedness::Huge;

      const auto ratio = dy / dx;

      if ((ratio < 0.01 || ratio > 100) && is_discontinuous(coords, i, j))
        return Handedness::Oblong;
    }

    // Check for convexness and orientation. A cross product which is zero but for rounding
    // errors is taken to be zero: the corners at a pole may differ by rounding errors, which
    // decide the sign of the cross product where the meridian runs along an axis.

    const auto area1 = (x2 - x1) * (y3 - y2) - (y2 - y1) * (x3 - x2);
    const auto area2 = (x3 - x2) * (y4 - y3) - (y3 - y2) * (x4 - x3);
    const auto area3 = (x4 - x3) * (y1 - y4) - (y4 - y3) * (x1 - x4);
    const auto area4 = (x1 - x4) * (y2 - y1) - (y1 - y4) * (x2 - x1);

    const auto tolerance = 1e-9 * (dx * dx + dy * dy);

    if (area1 <= tolerance && area2 <= tolerance && area3 <= tolerance && area4 <= tolerance)
      return Handedness::ClockwiseConvex;

    if (area1 >= -tolerance && area2 >= -tolerance && area3 >= -tolerance && area4 >= -tolerance)
      return Handedness::CounterClockwiseConvex;

    return Handedness::NotConvex;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

// ----------------------------------------------------------------------
/*!
 * \brief Detect wraparound shift for global data
 */
// ----------------------------------------------------------------------

std::size_t detect_shift(const CoordinateMatrix& coords)
{
  // We use the center latitude since coordinates may be distorted on the
  // first and last lines due to PROJ.x producing identical coordinates
  // for the poles

  const auto j = coords.height() / 2;

  // Now look for a possible wraparond on the row

  const auto nx = coords.width();

  // First calculate distances between adjacent vertices
  std::vector<double> distances;
  distances.reserve(nx);

  for (auto i = 0UL; i < nx - 1; i++)
  {
    auto dist =
        std::hypot(coords.x(i, j) - coords.x(i + 1, j), coords.y(i, j) - coords.y(i + 1, j));
    distances.push_back(dist);
  }

  // Maximum distance and its position
  auto maxpos = std::max_element(distances.begin(), distances.end());
  auto maxdist = *maxpos;
  std::size_t shift = std::distance(distances.begin(), maxpos);

  if (maxdist == 0 || shift == 0)  // safety checks
    return 0UL;

  // The jump of a global grid from one edge of the map to the other is about as long as the
  // map is wide, and the other steps are about as many times shorter as the grid has columns.
  // The jump must be at least 10 times longer than any other step, as a discontinuity must be
  // in the analysis of the cells. A rule of 100 times missed the jumps of grids of less than
  // about 100 columns, which were then not turned around the globe.

  for (auto i = 0UL; i < distances.size(); i++)
  {
    if (i != shift && distances[i] * 10 > maxdist)
      return 0UL;
  }

  return shift + 1;
}

}  // namespace

CoordinateAnalysis analysis(const CoordinateMatrix& coords)
{
  try
  {
    auto shift = detect_shift(coords);

    const auto nx = coords.width();
    const auto ny = coords.height();

    BoolMatrix valid(nx - 1, ny - 1, true);
    BoolMatrix clockwise(nx - 1, ny - 1, false);

    std::size_t cw = 0;
    std::size_t ccw = 0;
    // std::size_t bad = 0;

    for (std::size_t j = 0; j < ny - 1; j++)
      for (std::size_t i = 0; i < nx - 1; i++)
      {
        auto hand = analyze_cell(coords, i, j);

        if (hand == Handedness::ClockwiseConvex)
        {
          clockwise.set(i, j, true);
          ++cw;
        }
        else if (hand == Handedness::CounterClockwiseConvex)
        {
          // clockwise.set(i, j, false);
          ++ccw;
        }
        else
        {
          valid.set(i, j, false);
          // ++bad;
        }
      }

    // The coordinates are likely to be upside done if there are many more CCW cells than CW cells
    bool needs_flipping = (ccw > 2 * cw);

    return CoordinateAnalysis{valid, clockwise, needs_flipping, shift};
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

}  // namespace Fmi
