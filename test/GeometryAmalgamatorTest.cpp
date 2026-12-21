#include "GeometryAmalgamator.h"
#include "Types.h"
#include <fmt/format.h>
#include <regression/tframe.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <ogr_geometry.h>
#include <ogr_spatialref.h>
#include <string>
#include <vector>

using namespace std;
using namespace Fmi;

namespace Tests
{

OGRGeometryPtr make_geom(const char* wkt)
{
  OGRGeometry* geom = nullptr;
  OGRGeometryFactory::createFromWkt(wkt, nullptr, &geom);
  return OGRGeometryPtr(geom);
}

// Create a square polygon at (x,y) with given size
OGRGeometryPtr make_square(double x, double y, double size)
{
  auto* ring = new OGRLinearRing();
  ring->addPoint(x, y);
  ring->addPoint(x + size, y);
  ring->addPoint(x + size, y + size);
  ring->addPoint(x, y + size);
  ring->closeRings();
  auto* poly = new OGRPolygon();
  poly->addRingDirectly(ring);
  return OGRGeometryPtr(poly);
}

// Count polygons in result
int count_polygons(const std::vector<OGRGeometryPtr>& geoms)
{
  int count = 0;
  for (const auto& g : geoms)
    if (g && !g->IsEmpty())
      count++;
  return count;
}

// Total area of all polygons
double total_area(const std::vector<OGRGeometryPtr>& geoms)
{
  double area = 0;
  for (const auto& g : geoms)
    if (g)
      area += g->toPolygon()->get_Area();
  return area;
}

// ----------------------------------------------------------------------

void four_squares_merge()
{
  // 4 unit squares with 0.2-unit gaps in a 2x2 grid
  std::vector<OGRGeometryPtr> geoms;
  geoms.push_back(make_square(0, 0, 1));      // bottom-left
  geoms.push_back(make_square(1.2, 0, 1));    // bottom-right
  geoms.push_back(make_square(0, 1.2, 1));    // top-left
  geoms.push_back(make_square(1.2, 1.2, 1));  // top-right

  GeometryAmalgamator amalgamator;
  amalgamator.lengthLimit(0.3);  // > 0.2 gap
  amalgamator.areaLimit(0);
  amalgamator.apply(geoms);

  int n = count_polygons(geoms);
  if (n != 1)
    TEST_FAILED("Expected 1 merged polygon, got " + to_string(n));

  // Total area: 4 squares (4.0) + gap fill. Gap cross is ~0.2*0.2 + 4*0.2*1.0 = 0.84
  // The actual area depends on triangulation but should be > 4.0
  double area = total_area(geoms);
  if (area < 4.0)
    TEST_FAILED("Merged area too small: " + to_string(area));

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void distant_squares_separate()
{
  // Two squares 5 units apart
  std::vector<OGRGeometryPtr> geoms;
  geoms.push_back(make_square(0, 0, 1));
  geoms.push_back(make_square(6, 0, 1));

  GeometryAmalgamator amalgamator;
  amalgamator.lengthLimit(0.5);  // much less than 5-unit gap
  amalgamator.areaLimit(0);
  amalgamator.apply(geoms);

  int n = count_polygons(geoms);
  if (n != 2)
    TEST_FAILED("Expected 2 separate polygons, got " + to_string(n));

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void area_filter_only()
{
  std::vector<OGRGeometryPtr> geoms;
  geoms.push_back(make_square(0, 0, 0.5));  // area = 0.25

  GeometryAmalgamator amalgamator;
  amalgamator.lengthLimit(0);  // no amalgamation
  amalgamator.areaLimit(1.0);  // filter: need area >= 1.0
  amalgamator.apply(geoms);

  if (!geoms.empty())
    TEST_FAILED("Expected empty result, got " + to_string(geoms.size()) + " polygons");

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void archipelago()
{
  // 10x10 grid of small islands (100 islands)
  // Each island: 0.8 x 0.8 (area = 0.64)
  // Gap between islands: 0.2 units
  // Grid spacing: 1.0 (0.8 island + 0.2 gap)

  std::vector<OGRGeometryPtr> geoms;
  for (int row = 0; row < 10; row++)
    for (int col = 0; col < 10; col++)
      geoms.push_back(make_square(col * 1.0, row * 1.0, 0.8));

  // Without amalgamation, area limit 2.0 would remove every island (each only 0.64)
  GeometryAmalgamator amalgamator;
  amalgamator.lengthLimit(0.3);  // > 0.2 gap → islands merge
  amalgamator.areaLimit(2.0);    // removes any remaining tiny fragments
  amalgamator.apply(geoms);

  int n = count_polygons(geoms);
  if (n != 1)
    TEST_FAILED("Expected 1 merged landmass, got " + to_string(n));

  // The merged area should be substantial: 100 * 0.64 = 64 base area + gap fill
  double area = total_area(geoms);
  if (area < 50.0)
    TEST_FAILED("Merged archipelago area too small: " + to_string(area) + " (expected > 50.0)");

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void archipelago_with_mainland()
{
  // Same 10x10 archipelago grid
  std::vector<OGRGeometryPtr> geoms;
  for (int row = 0; row < 10; row++)
    for (int col = 0; col < 10; col++)
      geoms.push_back(make_square(col * 1.0, row * 1.0, 0.8));

  // Add a mainland polygon 0.5 units away from the archipelago grid
  // Archipelago extends from (0,0) to (9.8,9.8)
  // Mainland at x = 10.3 (gap = 10.3 - 9.8 = 0.5 > lengthLimit 0.3)
  geoms.push_back(make_square(10.3, 0, 5));

  GeometryAmalgamator amalgamator;
  amalgamator.lengthLimit(0.3);
  amalgamator.areaLimit(2.0);
  amalgamator.apply(geoms);

  int n = count_polygons(geoms);
  if (n != 2)
    TEST_FAILED("Expected 2 polygons (archipelago + mainland), got " + to_string(n));

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void none_disabled()
{
  std::vector<OGRGeometryPtr> geoms;
  geoms.push_back(make_square(0, 0, 1));
  geoms.push_back(make_square(2, 0, 1));

  int before = count_polygons(geoms);

  GeometryAmalgamator amalgamator;
  amalgamator.lengthLimit(0);
  amalgamator.areaLimit(0);
  amalgamator.apply(geoms);

  int after = count_polygons(geoms);
  if (before != after)
    TEST_FAILED("Expected no change, had " + to_string(before) + " polygons, got " +
                to_string(after));

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void merged_keeps_spatial_reference()
{
  OGRSpatialReference sr;
  sr.importFromEPSG(4326);
  sr.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);

  std::vector<OGRGeometryPtr> geoms;
  geoms.push_back(make_square(0, 0, 1));
  geoms.push_back(make_square(1.2, 0, 1));
  for (auto& g : geoms)
    g->assignSpatialReference(&sr);

  GeometryAmalgamator amalgamator;
  amalgamator.lengthLimit(0.3);
  amalgamator.areaLimit(0);
  amalgamator.apply(geoms);

  if (count_polygons(geoms) != 1)
    TEST_FAILED("Expected 1 merged polygon, got " + to_string(count_polygons(geoms)));
  if (geoms[0]->getSpatialReference() == nullptr)
    TEST_FAILED("The merged polygon lost the spatial reference");

  TEST_PASSED();
}

// ----------------------------------------------------------------------

// Limits given in metres or degrees are converted to the units of the coordinate system
void limits_with_units()
{
  OGRSpatialReference geographic;
  geographic.importFromEPSG(4326);
  geographic.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
  OGRSpatialReference metric;
  metric.importFromEPSG(3067);

  const double metres_per_degree = 6371008.8 * M_PI / 180.0;
  auto close = [](double a, double b) { return std::abs(a - b) <= 1e-9 * std::max(1.0, b); };

  GeometryAmalgamator a;
  a.lengthLimit(5000, GeometryAmalgamator::Unit::Metre);
  if (!close(a.lengthLimit(&geographic), 5000 / metres_per_degree))
    TEST_FAILED("5000 m in EPSG:4326: got " + to_string(a.lengthLimit(&geographic)));
  if (!close(a.lengthLimit(&metric), 5000))
    TEST_FAILED("5000 m in EPSG:3067: got " + to_string(a.lengthLimit(&metric)));

  a.lengthLimit(0.01, GeometryAmalgamator::Unit::Degree);
  if (!close(a.lengthLimit(&geographic), 0.01))
    TEST_FAILED("0.01 deg in EPSG:4326: got " + to_string(a.lengthLimit(&geographic)));
  if (!close(a.lengthLimit(&metric), 0.01 * metres_per_degree))
    TEST_FAILED("0.01 deg in EPSG:3067: got " + to_string(a.lengthLimit(&metric)));

  a.lengthLimit(0.01);
  if (a.lengthLimit(&metric) != 0.01 || a.lengthLimit(nullptr) != 0.01)
    TEST_FAILED("A limit in coordinate units must not be converted");

  a.areaLimit(4e6, GeometryAmalgamator::Unit::Metre);
  if (!close(a.areaLimit(&metric), 4e6))
    TEST_FAILED("4 km2 in EPSG:3067: got " + to_string(a.areaLimit(&metric)));
  const double side = 2000 / metres_per_degree;
  if (!close(a.areaLimit(&geographic), side * side))
    TEST_FAILED("4 km2 in EPSG:4326: got " + to_string(a.areaLimit(&geographic)));

  bool thrown = false;
  try
  {
    a.areaLimit(nullptr);
  }
  catch (...)
  {
    thrown = true;
  }
  if (!thrown)
    TEST_FAILED("A metric limit without a coordinate system must be refused");

  if (a.hash_value() == GeometryAmalgamator().hash_value())
    TEST_FAILED("Hash must change with the limits");
  GeometryAmalgamator b;
  b.areaLimit(4e6);
  b.lengthLimit(0.01);
  if (a.hash_value() == b.hash_value())
    TEST_FAILED("Hash must depend on the units");

  TEST_PASSED();
}

// ----------------------------------------------------------------------

// The squares are 0.2 degrees apart in EPSG:4326, about 22 km: a 30 km limit merges them
// and a 15 km limit does not
void geographic_merge_in_metres()
{
  OGRSpatialReference sr;
  sr.importFromEPSG(4326);
  sr.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);

  for (double metres : {30000.0, 15000.0})
  {
    std::vector<OGRGeometryPtr> geoms;
    geoms.push_back(make_square(20, 60, 1));
    geoms.push_back(make_square(21.2, 60, 1));
    for (auto& g : geoms)
      g->assignSpatialReference(&sr);

    GeometryAmalgamator amalgamator;
    amalgamator.lengthLimit(metres, GeometryAmalgamator::Unit::Metre);
    amalgamator.apply(geoms);

    const int expected = (metres > 22300 ? 1 : 2);
    if (count_polygons(geoms) != expected)
      TEST_FAILED(fmt::format(
          "Expected {} polygons with {} m, got {}", expected, metres, count_polygons(geoms)));
  }
  TEST_PASSED();
}

// Test driver
// A length limit far below the resolution of the data must be refused before the densified
// triangulation exhausts memory (0.03 meant as degrees but applied in metres)
void tiny_length_refused()
{
  std::vector<OGRGeometryPtr> geoms;
  geoms.push_back(make_square(0, 0, 1000000));
  geoms.push_back(make_square(1000000, 0, 1000000));  // touching, hence the same cluster

  GeometryAmalgamator amalgamator;
  amalgamator.lengthLimit(0.03);  // 8 edges of 1000 km in 0.015 m pieces: 530 million vertices
  try
  {
    amalgamator.apply(geoms);
  }
  catch (...)
  {
    TEST_PASSED();
  }
  TEST_FAILED("Expected the amalgamation to be refused");
}

class tests : public tframe::tests
{
  virtual const char* error_message_prefix() const { return "\n\t"; }
  void test()
  {
    TEST(four_squares_merge);
    TEST(distant_squares_separate);
    TEST(area_filter_only);
    TEST(archipelago);
    TEST(archipelago_with_mainland);
    TEST(none_disabled);
    TEST(merged_keeps_spatial_reference);
    TEST(tiny_length_refused);
    TEST(limits_with_units);
    TEST(geographic_merge_in_metres);
  }
};

}  // namespace Tests

int main()
{
  cout << "\nGeometryAmalgamator tester" << endl << "==========================\n";
  Tests::tests t;
  return t.run();
}
