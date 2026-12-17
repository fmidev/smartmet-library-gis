#include "CoordinateMatrix.h"
#include "CoordinateMatrixAnalysis.h"
#include "CoordinateTransformation.h"
#include "SpatialReference.h"
#include <fmt/format.h>
#include <macgyver/StaticCleanup.h>
#include <regression/tframe.h>
#include <cmath>
#include <iostream>
#include <string>

using namespace std;

namespace Tests
{
namespace
{
// A latlon grid with the given step in the given system
Fmi::CoordinateMatrix latlon_grid(
    const string& crs, double step, double lon1, double lat1, double lon2, double lat2)
{
  const auto nx = static_cast<std::size_t>(std::lround((lon2 - lon1) / step)) + 1;
  const auto ny = static_cast<std::size_t>(std::lround((lat2 - lat1) / step)) + 1;
  Fmi::CoordinateMatrix coords(nx, ny, lon1, lat1, lon2, lat2);
  Fmi::CoordinateTransformation transformation("WGS84", crs);
  coords.transform(transformation);
  return coords;
}

// A cell is contoured if it is valid and of the orientation of the grid
bool contoured(const Fmi::CoordinateAnalysis& analysis, std::size_t i, std::size_t j)
{
  return analysis.valid(i, j) && analysis.clockwise(i, j) != analysis.needs_flipping;
}

// Describe the cells which are not contoured, the empty string if all are
string missing_cells(const Fmi::CoordinateAnalysis& analysis, double step, double lon1, double lat1)
{
  std::size_t count = 0;
  string first;
  for (std::size_t j = 0; j < analysis.valid.height(); j++)
    for (std::size_t i = 0; i < analysis.valid.width(); i++)
      if (!contoured(analysis, i, j))
      {
        if (count++ == 0)
          first = fmt::format("lon {}...{} lat {}...{}",
                              lon1 + i * step,
                              lon1 + (i + 1) * step,
                              lat1 + j * step,
                              lat1 + (j + 1) * step);
      }
  if (count == 0)
    return {};
  return fmt::format("{} cells are not contoured, the first at {}", count, first);
}

}  // namespace

// ----------------------------------------------------------------------

// The row of a latlon grid at a pole is a point in polar and other azimuthal maps, and the
// cells next to it are triangles. Near the pole the cells are wedges, thin along the
// meridians which converge: all of them must be contoured, or there is a hole at the pole.

void pole()
{
  struct Case
  {
    string crs;
    double step;
    double lon1;  // the cut of a conic map must be at the edges of the grid
  };

  const std::vector<Case> cases{{"EPSG:3413", 0.25, 0},
                                {"EPSG:3575", 0.25, 0},
                                {"EPSG:3575", 0.1, 0},
                                {"+proj=aeqd +lat_0=90 +lon_0=0 +datum=WGS84", 0.25, 0},
                                {"+proj=ortho +lat_0=60 +lon_0=25 +datum=WGS84", 0.25, 0},
                                {"+proj=lcc +lat_0=63 +lat_1=63 +lon_0=15 +R=6371229", 0.25, -165}};

  for (const auto& c : cases)
  {
    const double lat1 = 80;
    auto coords = latlon_grid(c.crs, c.step, c.lon1, lat1, c.lon1 + 360, 90);
    auto analysis = Fmi::analysis(coords);
    auto missing = missing_cells(analysis, c.step, c.lon1, lat1);
    if (!missing.empty())
      TEST_FAILED(fmt::format("{} with step {}: {}", c.crs, c.step, missing));
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

// The pole is a point also in a Mollweide map, where the cells next to it are long and thin
// at the edges of the map

void pointed_pole()
{
  const string crs = "+proj=moll +lon_0=0 +datum=WGS84";
  for (double step : {0.25, 0.1})
  {
    for (double lat1 : {85.0, -90.0})
    {
      auto coords = latlon_grid(crs, step, -180, lat1, 180, lat1 + 5);
      auto analysis = Fmi::analysis(coords);
      auto missing = missing_cells(analysis, step, -180, lat1);
      if (!missing.empty())
        TEST_FAILED(fmt::format("{} with step {}: {}", crs, step, missing));
    }
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

// A cell whose corners are at the opposite edges of a map is invalid even if it is no larger
// than the limit for cells: it is much longer than the cells beside it

void discontinuity()
{
  // Geographic coordinates of data from 0 to 360, with longitudes from -180 to 180

  {
    const double step = 0.25;
    const std::size_t nx = 1441;
    const std::size_t ny = 41;
    Fmi::CoordinateMatrix coords(nx, ny);
    for (std::size_t j = 0; j < ny; j++)
      for (std::size_t i = 0; i < nx; i++)
      {
        double lon = i * step;
        if (lon >= 180)
          lon -= 360;
        coords.set(i, j, lon, -5 + j * step);
      }

    auto analysis = Fmi::analysis(coords);

    // The cell from 179.75 to 180, which is at -180
    for (std::size_t j = 0; j < ny - 1; j++)
      for (std::size_t i = 0; i < nx - 1; i++)
      {
        const bool jump = (i == 719);
        if (analysis.valid(i, j) == jump)
          TEST_FAILED(fmt::format("Cell {},{} should {}be valid", i, j, jump ? "not " : ""));
      }
  }

  // A Mollweide map of data from 0 to 360 near the pole, where the rows are shorter than the
  // limit for the size of the cells

  {
    const string crs = "+proj=moll +lon_0=0 +datum=WGS84";
    const double step = 0.1;
    const double lat1 = 89.5;
    auto coords = latlon_grid(crs, step, 0, lat1, 360, 90);
    auto analysis = Fmi::analysis(coords);

    for (std::size_t j = 0; j < analysis.valid.height(); j++)
    {
      std::size_t count = 0;
      for (std::size_t i = 0; i < analysis.valid.width(); i++)
      {
        if (analysis.valid(i, j))
          continue;
        ++count;
        // The cell from 179.9 to 180 or from 180 to 180.1 depending on where 180 is
        if (i != 1799 && i != 1800)
          TEST_FAILED(
              fmt::format("The invalid cell on row {} should be at the antimeridian, "
                          "not at lon {}...{}",
                          j,
                          i * step,
                          (i + 1) * step));
      }
      if (count != 1)
        TEST_FAILED(fmt::format(
            "Row {} (lat {}) should have one invalid cell, not {}", j, lat1 + j * step, count));
    }
  }

  TEST_PASSED();
}

// ----------------------------------------------------------------------

// A global grid whose edges are not at the edges of the map jumps from one edge of the map to
// the other inside the grid, and the jump tells where to turn the grid. The jump is about as
// long as the map is wide and the other steps are about as many times shorter as the grid has
// columns, which the jump must be found for coarse grids too.

void wraparound_shift()
{
  // Grids from half a cell east of the prime meridian, whose cell around the antimeridian is
  // cut by the edges of a map from 180W to 180E: the shift is the first column east of 180E
  struct Case
  {
    double step;
    std::size_t shift;
  };
  for (const auto& test : {Case{1.0, 180}, Case{2.5, 72}, Case{5.0, 36}, Case{10.0, 18}})
  {
    const double first = test.step / 2;
    const auto coords =
        latlon_grid("EPSG:3857", test.step, first, -60, first + 360 - test.step, 60);
    const auto shift = Fmi::analysis(coords).shift;
    if (shift != test.shift)
      TEST_FAILED(fmt::format("The jump of a grid of {} degrees should be at column {}, not {}",
                              test.step,
                              test.shift,
                              shift));
  }

  // A regional grid has no jump

  const auto coords = latlon_grid("EPSG:3857", 10, 0, 50, 40, 70);
  const auto shift = Fmi::analysis(coords).shift;
  if (shift != 0)
    TEST_FAILED(fmt::format("A regional grid should not be shifted, not by {} columns", shift));

  TEST_PASSED();
}

// Test driver
class tests : public tframe::tests
{
  // Overridden message separator
  virtual const char* error_message_prefix() const { return "\n\t"; }
  // Main test suite
  void test()
  {
    TEST(pole);
    TEST(pointed_pole);
    TEST(discontinuity);
    TEST(wraparound_shift);
  }
};  // class tests

}  // namespace Tests

int main(void)
{
  Fmi::StaticCleanup::AtExit cleanup;
  cout << endl
       << "CoordinateMatrixAnalysis tester" << endl
       << "===============================" << endl;
  Tests::tests t;
  return t.run();
}
