#include "CoordinateMatrix.h"
#include "CoordinateTransformation.h"
#include "SpatialReference.h"
#include <macgyver/Exception.h>
#include <macgyver/Hash.h>
#include <macgyver/StaticCleanup.h>
#include <regression/tframe.h>
#include <iostream>
#include <string>
#include <utility>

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

// ----------------------------------------------------------------------

// A point which gives its coordinates as X() and Y(), as for example NFmiPoint does

struct Point
{
  double x;
  double y;
  double X() const { return x; }
  double Y() const { return y; }
};

// The hash value tells how the matrix was constructed and projected. A coordinate changed
// with set() is not part of it, hence the hash value becomes bad: the matrix must then not
// be identified by its hash value, for example in a cache.

void set_makes_hash_bad()
{
  Fmi::CoordinateMatrix grid(3, 2, 0, 0, 2, 1);
  if (grid.hashValue() == Fmi::bad_hash)
    TEST_FAILED("A rectilinear grid should have a valid hash value");

  grid.set(1, 1, 5.0, 5.0);
  if (grid.hashValue() != Fmi::bad_hash)
    TEST_FAILED("The hash value should be bad after set(i, j, x, y)");

  Fmi::CoordinateMatrix pair_grid(3, 2, 0, 0, 2, 1);
  pair_grid.set(1, 1, std::make_pair(5.0, 5.0));
  if (pair_grid.hashValue() != Fmi::bad_hash)
    TEST_FAILED("The hash value should be bad after set(i, j, pair)");

  Fmi::CoordinateMatrix point_grid(3, 2, 0, 0, 2, 1);
  point_grid.set(1, 1, Point{5.0, 5.0});
  if (point_grid.hashValue() != Fmi::bad_hash)
    TEST_FAILED("The hash value should be bad after set(i, j, point)");

  // Matrices of the same size filled point by point would otherwise have the same hash value,
  // since a matrix of missing values is identified by its size only

  Fmi::CoordinateMatrix stations(2, 1);
  stations.set(0, 0, 25.0, 60.0);
  stations.set(1, 0, 24.0, 65.0);
  if (stations.hashValue() != Fmi::bad_hash)
    TEST_FAILED("The hash value of a matrix filled point by point should be bad");

  TEST_PASSED();
}

// ----------------------------------------------------------------------

// A bad hash value stays bad when the coordinates are projected

void transform_keeps_bad_hash()
{
  Fmi::CoordinateTransformation transformation("WGS84", "EPSG:3067");

  Fmi::CoordinateMatrix grid(3, 2, 20, 60, 22, 61);
  grid.transform(transformation);
  if (grid.hashValue() == Fmi::bad_hash)
    TEST_FAILED("A projected rectilinear grid should have a valid hash value");

  Fmi::CoordinateMatrix stations(2, 1);
  stations.set(0, 0, 25.0, 60.0);
  stations.set(1, 0, 24.0, 65.0);
  stations.transform(transformation);
  if (stations.hashValue() != Fmi::bad_hash)
    TEST_FAILED("The hash value should stay bad when the coordinates are projected");

  TEST_PASSED();
}

// ----------------------------------------------------------------------

// Coordinates made and identified by the caller

void identified_coordinates()
{
  const std::size_t hash = 0x1234567;
  Fmi::CoordinateMatrix grid(2, 1, {25.0, 24.0}, {60.0, 65.0}, hash);
  if (grid.hashValue() != hash)
    TEST_FAILED("The hash value given by the caller should be kept");
  if (grid.x(1, 0) != 24.0 || grid.y(1, 0) != 65.0)
    TEST_FAILED("The coordinates should be stored row by row");

  Fmi::CoordinateMatrix other(2, 1, {25.0, 24.0}, {60.0, 65.0}, hash + 1);
  if (other.hashValue() == grid.hashValue())
    TEST_FAILED("The hash value should come from the caller, not from the coordinates");

  Fmi::CoordinateTransformation transformation("WGS84", "EPSG:3067");
  grid.transform(transformation);
  if (grid.hashValue() == hash || grid.hashValue() == Fmi::bad_hash)
    TEST_FAILED("Projecting should combine the hash value with the transformation");

  grid.set(0, 0, 0.0, 0.0);
  if (grid.hashValue() != Fmi::bad_hash)
    TEST_FAILED("The hash value should be bad after set()");

  try
  {
    Fmi::CoordinateMatrix wrong(2, 2, {1.0, 2.0}, {1.0, 2.0}, hash);
    TEST_FAILED("Coordinates of the wrong size should be refused");
  }
  catch (const Fmi::Exception&)
  {
  }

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
    TEST(swap);
    TEST(set_makes_hash_bad);
    TEST(transform_keeps_bad_hash);
    TEST(identified_coordinates);
  }
};  // class tests

}  // namespace Tests

int main(void)
{
  Fmi::StaticCleanup::AtExit cleanup;
  cout << endl << "CoordinateMatrix tester" << endl << "=======================" << endl;
  Tests::tests t;
  return t.run();
}
