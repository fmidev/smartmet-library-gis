#include "CoordinateMatrix.h"
#include <macgyver/StaticCleanup.h>
#include <regression/tframe.h>
#include <iostream>
#include <string>

using namespace std;

namespace Tests
{
// ----------------------------------------------------------------------

void swap()
{
  Fmi::CoordinateMatrix a(3, 2, 0, 0, 2, 1);
  Fmi::CoordinateMatrix b(5, 7, 0, 0, 4, 6);

  const auto hash_a = a.hashValue();
  const auto hash_b = b.hashValue();

  a.swap(b);

  if (a.width() != 5 || a.height() != 7)
    TEST_FAILED("Size of a should be 5x7 after the swap, not " + to_string(a.width()) + "x" +
                to_string(a.height()));
  if (b.width() != 3 || b.height() != 2)
    TEST_FAILED("Size of b should be 3x2 after the swap, not " + to_string(b.width()) + "x" +
                to_string(b.height()));

  // The last element of each matrix shows the stride is right
  if (a.x(4, 6) != 4 || a.y(4, 6) != 6)
    TEST_FAILED("Last coordinate of a should be 4,6 after the swap");
  if (b.x(2, 1) != 2 || b.y(2, 1) != 1)
    TEST_FAILED("Last coordinate of b should be 2,1 after the swap");

  // The hash values describe the contents and must follow them
  if (a.hashValue() != hash_b || b.hashValue() != hash_a)
    TEST_FAILED("The hash values should be swapped too");

  TEST_PASSED();
}

// Test driver
class tests : public tframe::tests
{
  // Overridden message separator
  virtual const char* error_message_prefix() const { return "\n\t"; }
  // Main test suite
  void test() { TEST(swap); }
};  // class tests

}  // namespace Tests

int main(void)
{
  Fmi::StaticCleanup::AtExit cleanup;
  cout << endl << "CoordinateMatrix tester" << endl << "=======================" << endl;
  Tests::tests t;
  return t.run();
}
