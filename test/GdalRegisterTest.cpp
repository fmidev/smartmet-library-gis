#include "GdalRegister.h"
#include <gdal.h>
#include <regression/tframe.h>
#include <atomic>
#include <iostream>
#include <thread>
#include <vector>

namespace Tests
{
// Concurrent callers must all see the drivers registered when the call returns
void concurrent_registration()
{
  std::atomic<int> failures{0};
  std::vector<std::thread> threads;
  for (int i = 0; i < 8; i++)
    threads.emplace_back(
        [&failures]
        {
          Fmi::gdalRegisterAll();
          if (GDALGetDriverByName("GTiff") == nullptr || GDALGetDriverByName("ESRI Shapefile") == nullptr)
            ++failures;
        });
  for (auto& t : threads)
    t.join();

  if (failures > 0)
    TEST_FAILED("Drivers were not registered when gdalRegisterAll() returned");

  // Further calls do nothing
  const int count = GDALGetDriverCount();
  Fmi::gdalRegisterAll();
  if (GDALGetDriverCount() != count)
    TEST_FAILED("A second call changed the number of registered drivers");

  TEST_PASSED();
}

class tests : public tframe::tests
{
  const char* error_message_prefix() const override { return "\n\t"; }
  void test() override { TEST(concurrent_registration); }
};

}  // namespace Tests

int main()
{
  std::cout << "\nGdalRegister tester\n===================\n";
  Tests::tests t;
  return t.run();
}
