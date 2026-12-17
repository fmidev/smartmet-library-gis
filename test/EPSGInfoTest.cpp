#include "BBox.h"
#include "EPSGInfo.h"
#include <regression/tframe.h>
#include <cmath>
#include <iostream>
#include <optional>
#include <string>

using namespace std;

namespace Tests
{
void isvalid()
{
  if (!Fmi::EPSGInfo::isValid(4326))
    TEST_FAILED("EPSG 4326 should be valid");
  if (Fmi::EPSGInfo::isValid(123456))
    TEST_FAILED("EPSG 123456 should be invalid");

  TEST_PASSED();
}

void wgs84()
{
  const auto info = Fmi::EPSGInfo::getInfo(4326);
  if (!info)
    TEST_FAILED("Failed to get EPSG info for 4326 (WGS84)");

  if (info->number != 4326)
    TEST_FAILED("Failed to get EPSG number for 4326 (WGS84)");

  const auto& box = info->bbox;
  if (box.west != -180)
    TEST_FAILED("Should get bbox.west=-180 for EPSG 4326 (WGS84)");
  if (box.east != 180)
    TEST_FAILED("Should get bbox.east=180 for EPSG 4326 (WGS84)");
  if (box.north != 90)
    TEST_FAILED("Should get bbox.north=90 for EPSG 4326 (WGS84)");
  if (box.south != -90)
    TEST_FAILED("Should get bbox.south=-90 for EPSG 4326 (WGS84)");

  const auto& bounds = info->bounds;
  if (bounds.west != -180)
    TEST_FAILED("Should get bounds.west=-180 for EPSG 4326 (WGS84)");
  if (bounds.east != 180)
    TEST_FAILED("Should get bounds.east=180 for EPSG 4326 (WGS84)");
  if (bounds.north != 90)
    TEST_FAILED("Should get bounds.north=90 for EPSG 4326 (WGS84)");
  if (bounds.south != -90)
    TEST_FAILED("Should get bounds.south=-90 for EPSG 4326 (WGS84)");

  TEST_PASSED();
}

void webmercator()
{
  const auto info = Fmi::EPSGInfo::getInfo(3857);
  if (!info)
    TEST_FAILED("Failed to get EPSG info for 3857 (WebMercator)");

  if (info->number != 3857)
    TEST_FAILED("Failed to get EPSG number info for 3857 (WebMercator)");

  const auto& box = info->bbox;
  if (box.west != -180)
    TEST_FAILED("Should get bbox.west=-180 for EPSG 3857 (WebMercator)");
  if (box.east != 180)
    TEST_FAILED("Should get bbox.east=180 for EPSG 3857 (WebMercator)");
  if (box.north != 85.06)
    TEST_FAILED("Should get bbox.north=85.06 for EPSG 3857 (WebMercator)");
  if (box.south != -85.06)
    TEST_FAILED("Should get bbox.south=-85.06 for EPSG 3857 (WebMercator)");

  using std::to_string;
  const auto& bounds = info->bounds;
  if (std::abs(bounds.west + 20037508.342789) > 1)
    TEST_FAILED("Should get bounds.west ~ -20037508 for EPSG 3857 (WebMercator), not " +
                to_string(bounds.west));
  if (std::abs(bounds.east - 20037508.342789) > 1)
    TEST_FAILED("Should get bounds.east ~ +20037508 for EPSG 3857 (WebMercator), not " +
                to_string(bounds.east));
  if (std::abs(bounds.north - 20048966.104015) > 1)
    TEST_FAILED("Should get bounds.north ~ +20048966 for EPSG 3857 (WebMercator), not " +
                to_string(bounds.north));
  if (std::abs(bounds.south + 20048966.104015) > 1)
    TEST_FAILED("Should get bounds.south ~ -20048966 for EPSG 3857 (WebMercator), not " +
                to_string(bounds.south));
  TEST_PASSED();
}

// The bounds are those of the whole area of use, not of the box spanned by two of its corners

std::string check_bounds(int code, double west, double east, double south, double north)
{
  auto info = Fmi::EPSGInfo::getInfo(code);
  if (!info)
    return "Failed to get EPSG info for " + to_string(code);

  const auto& bounds = info->bounds;
  if (std::abs(bounds.west - west) > 1 || std::abs(bounds.east - east) > 1 ||
      std::abs(bounds.south - south) > 1 || std::abs(bounds.north - north) > 1)
    return "Should get bounds " + to_string(west) + "..." + to_string(east) + ", " +
           to_string(south) + "..." + to_string(north) + " for EPSG " + to_string(code) + ", not " +
           to_string(bounds.west) + "..." + to_string(bounds.east) + ", " +
           to_string(bounds.south) + "..." + to_string(bounds.north);
  return {};
}

void polar()
{
  // NSIDC Sea Ice Polar Stereographic North: the area of use is the cap north of 60N, a disc
  // around the pole. Its corners -180,60 and 180,90 are a point of the 60th parallel
  // (-2349829, 2349829) and the pole (0, 0).

  const double r = 3323160.271;  // cs2cs EPSG:4326 EPSG:3413 for 60N 45E
  auto msg = check_bounds(3413, -r, r, -r, r);
  if (!msg.empty())
    TEST_FAILED(msg);

  TEST_PASSED();
}

void transverse()
{
  // ETRS-TM35FIN, the area of use is 19.08...31.59E, 58.84...70.09N and the central meridian
  // is 27E. The area is widest at its southern edge, the southern edge is southernmost at the
  // central meridian, and the northern edge is northernmost at the corner farthest from it.
  // The values are from cs2cs EPSG:4326 EPSG:3067 for these points.

  auto msg = check_bounds(3067, 43547.789, 764796.716, 6522236.148, 7795461.188);
  if (!msg.empty())
    TEST_FAILED(msg);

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
    TEST(isvalid);
    TEST(wgs84);
    TEST(webmercator);
    TEST(polar);
    TEST(transverse);
  }

};  // class tests

}  // namespace Tests

int main(void)
{
  cout << endl
       << "EPSGInfo tester\n"
          "==============="
       << endl;
  Tests::tests t;
  return t.run();
}
