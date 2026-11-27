#include "PostGIS.h"
#include "Types.h"
#include <macgyver/DateTime.h>
#include <macgyver/StaticCleanup.h>
#include <regression/tframe.h>
#include <gdal_priv.h>
#include <iostream>
#include <memory>
#include <ogrsf_frmts.h>
#include <set>
#include <string>
#include <type_traits>
#include <variant>

using namespace std;

namespace Tests
{
// ----------------------------------------------------------------------
/*!
 * \brief An in-memory data source with layer "t" having two point features
 *
 * Fields: id (integer), value (real), name (string), ts (datetime). The fields of
 * the first feature are set, those of the second one are NULL apart from the id.
 */
// ----------------------------------------------------------------------

GDALDataPtr memory_dataset()
{
  auto* driver = GetGDALDriverManager()->GetDriverByName("MEM");
  if (driver == nullptr)
    driver = GetGDALDriverManager()->GetDriverByName("Memory");
  if (driver == nullptr)
    throw std::runtime_error("GDAL in-memory driver not available");

  GDALDataPtr ds(driver->Create("postgistest", 0, 0, 0, GDT_Unknown, nullptr),
                      [](GDALDataset* d) { GDALClose(d); });

  auto* layer = ds->CreateLayer("t", nullptr, wkbPoint, nullptr);

  OGRFieldDefn id("id", OFTInteger);
  OGRFieldDefn value("value", OFTReal);
  OGRFieldDefn name("name", OFTString);
  OGRFieldDefn ts("ts", OFTDateTime);
  if (layer->CreateField(&id) != OGRERR_NONE || layer->CreateField(&value) != OGRERR_NONE ||
      layer->CreateField(&name) != OGRERR_NONE || layer->CreateField(&ts) != OGRERR_NONE)
    throw std::runtime_error("Failed to create the test fields");

  for (int i = 1; i <= 2; i++)
  {
    auto* feature = OGRFeature::CreateFeature(layer->GetLayerDefn());
    feature->SetField("id", i);
    if (i == 1)
    {
      feature->SetField("value", 1.5);
      feature->SetField("name", "first");
      feature->SetField("ts", 2026, 11, 23, 12, 30, 0.0F, 100);
    }
    else
    {
      feature->SetFieldNull(feature->GetFieldIndex("value"));
      feature->SetFieldNull(feature->GetFieldIndex("name"));
      feature->SetFieldNull(feature->GetFieldIndex("ts"));
    }
    OGRPoint point(20 + i, 60 + i);
    feature->SetGeometry(&point);
    auto err = layer->CreateFeature(feature);
    OGRFeature::DestroyFeature(feature);
    if (err != OGRERR_NONE)
      throw std::runtime_error("Failed to create a test feature");
  }

  return ds;
}

// ----------------------------------------------------------------------

void null_attributes()
{
  auto ds = memory_dataset();

  const std::set<std::string> fields{"id", "value", "name", "ts"};
  Fmi::Features features;
  try
  {
    features = Fmi::PostGIS::read(nullptr, ds, "t", fields);
  }
  catch (const std::exception& e)
  {
    TEST_FAILED(std::string("Reading NULL fields failed: ") + e.what());
  }

  if (features.size() != 2)
    TEST_FAILED("Expected 2 features, got " + std::to_string(features.size()));

  // All fields set

  const auto& a1 = features[0]->attributes;
  if (a1.size() != 4)
    TEST_FAILED("Expected 4 attributes for feature 1, got " + std::to_string(a1.size()));
  if (a1.at("id") != Fmi::Attribute(1))
    TEST_FAILED("Feature 1 id should be 1");
  if (a1.at("value") != Fmi::Attribute(1.5))
    TEST_FAILED("Feature 1 value should be 1.5");
  if (a1.at("name") != Fmi::Attribute(std::string("first")))
    TEST_FAILED("Feature 1 name should be 'first'");
  const Fmi::DateTime expected(Fmi::Date(2026, 11, 23), Fmi::TimeDuration(12, 30, 0));
  if (a1.at("ts") != Fmi::Attribute(expected))
    TEST_FAILED("Feature 1 ts should be 2026-11-23 12:30");

  // NULL fields are empty strings just like unset fields

  const auto& a2 = features[1]->attributes;
  if (a2.size() != 4)
    TEST_FAILED("Expected 4 attributes for feature 2, got " + std::to_string(a2.size()));
  if (a2.at("id") != Fmi::Attribute(2))
    TEST_FAILED("Feature 2 id should be 2");
  for (const auto* name : {"value", "name", "ts"})
    if (a2.at(name) != Fmi::Attribute(std::string()))
      TEST_FAILED(std::string("Feature 2 NULL field '") + name + "' should be an empty string");

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void where_clause_is_not_remembered()
{
  auto ds = memory_dataset();

  auto filtered = Fmi::PostGIS::read(nullptr, ds, "t", std::string("id=1"));
  auto n = filtered->toGeometryCollection()->getNumGeometries();
  if (n != 1)
    TEST_FAILED("Expected 1 geometry with where clause id=1, got " + std::to_string(n));

  // The layer is owned by the connection, the filter must not apply to the next read

  auto all = Fmi::PostGIS::read(nullptr, ds, "t");
  n = all->toGeometryCollection()->getNumGeometries();
  if (n != 2)
    TEST_FAILED("Expected 2 geometries without a where clause, got " + std::to_string(n));

  auto features = Fmi::PostGIS::read(nullptr, ds, "t", std::set<std::string>{"id"}, "id=2");
  if (features.size() != 1)
    TEST_FAILED("Expected 1 feature with where clause id=2, got " +
                std::to_string(features.size()));

  features = Fmi::PostGIS::read(nullptr, ds, "t", std::set<std::string>{"id"});
  if (features.size() != 2)
    TEST_FAILED("Expected 2 features without a where clause, got " +
                std::to_string(features.size()));

  TEST_PASSED();
}

// ----------------------------------------------------------------------

void int64_attributes()
{
  auto* driver = GetGDALDriverManager()->GetDriverByName("MEM");
  if (driver == nullptr)
    driver = GetGDALDriverManager()->GetDriverByName("Memory");
  if (driver == nullptr)
    TEST_FAILED("GDAL in-memory driver not available");

  GDALDataPtr ds(driver->Create("postgistest64", 0, 0, 0, GDT_Unknown, nullptr),
                 [](GDALDataset* d) { GDALClose(d); });
  auto* layer = ds->CreateLayer("big", nullptr, wkbPoint, nullptr);
  OGRFieldDefn big("big", OFTInteger64);
  if (layer->CreateField(&big) != OGRERR_NONE)
    TEST_FAILED("Failed to create the test field");

  const GIntBig value = 5000000000LL;
  auto* feature = OGRFeature::CreateFeature(layer->GetLayerDefn());
  feature->SetField("big", value);
  OGRPoint point(25, 60);
  feature->SetGeometry(&point);
  auto err = layer->CreateFeature(feature);
  OGRFeature::DestroyFeature(feature);
  if (err != OGRERR_NONE)
    TEST_FAILED("Failed to create a test feature");

  auto features = Fmi::PostGIS::read(nullptr, ds, "big", std::set<std::string>{"big"});
  if (features.size() != 1)
    TEST_FAILED("Expected 1 feature, got " + std::to_string(features.size()));

  const auto result = std::visit(
      [](const auto& v) -> std::string
      {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_integral_v<T>)
          return std::to_string(v);
        else
          return "not an integer";
      },
      features[0]->attributes.at("big"));

  if (result != "5000000000")
    TEST_FAILED("Expected 5000000000, got " + result);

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
    TEST(null_attributes);
    TEST(where_clause_is_not_remembered);
    TEST(int64_attributes);
  }

};  // class tests

}  // namespace Tests

int main(void)
{
  // Clear the SpatialReference/PROJ-backed caches before unordered static
  // destruction at exit (otherwise double-frees with some GDAL/PROJ versions).
  Fmi::StaticCleanup::AtExit cleanup;
  GDALAllRegister();
  // The "SET TIME ZONE" statement meant for PostgreSQL is not understood by the memory driver
  CPLPushErrorHandler(CPLQuietErrorHandler);
  cout << endl << "PostGIS tester" << endl << "==============" << endl;
  Tests::tests t;
  return t.run();
}
