#include "CoordinateMatrix.h"
#include "CoordinateTransformation.h"
#include <macgyver/Exception.h>
#include <macgyver/Hash.h>
#include <cmath>
#include <string>

namespace Fmi
{
// PROJ uses HUGE_VAL as a missing value, hence we do too to avoid unnecessary modifications to
// data. The hash value depends on the size only, since all the coordinates are missing, and it
// becomes Fmi::bad_hash once the coordinates are filled in with set().

CoordinateMatrix::CoordinateMatrix(std::size_t nx, std::size_t ny)
    : m_width{nx},
      m_height{ny},
      m_x{std::vector<double>(nx * ny, HUGE_VAL)},
      m_y{std::vector<double>(nx * ny, HUGE_VAL)},
      m_hash(hashValue(nx, ny, 0, 0, nx, ny))
{
  static_assert(bad_hash == Fmi::bad_hash, "CoordinateMatrix::bad_hash must equal Fmi::bad_hash");
}

// Coordinates made and identified by the caller
CoordinateMatrix::CoordinateMatrix(
    std::size_t nx, std::size_t ny, std::vector<double> x, std::vector<double> y, std::size_t hash)
    : m_width{nx}, m_height{ny}, m_x{std::move(x)}, m_y{std::move(y)}, m_hash(hash)
{
  if (m_x.size() != nx * ny || m_y.size() != nx * ny)
    throw Fmi::Exception(BCP, "Coordinate vector sizes do not match the matrix size")
        .addParameter("nx", std::to_string(nx))
        .addParameter("ny", std::to_string(ny))
        .addParameter("x", std::to_string(m_x.size()))
        .addParameter("y", std::to_string(m_y.size()));
}

// Initialize X coordinates to x1...x2 and Y coordinates to y1..y2 with constant step sizes
CoordinateMatrix::CoordinateMatrix(
    std::size_t nx, std::size_t ny, double x1, double y1, double x2, double y2)
    : m_width{nx},
      m_height{ny},
      m_x{std::vector<double>(nx * ny, HUGE_VAL)},
      m_y{std::vector<double>(nx * ny, HUGE_VAL)},
      m_hash(hashValue(nx, ny, x1, y1, x2, y2))
{
  try
  {
    const auto dx = nx > 1 ? (x2 - x1) / (nx - 1) : 0;
    const auto dy = ny > 1 ? (y2 - y1) / (ny - 1) : 0;

    std::size_t pos = 0;
    for (std::size_t j = 0; j < ny; j++)
    {
      const auto y = y1 + j * dy;
      for (std::size_t i = 0; i < nx; i++)
      {
        m_x[pos] = x1 + i * dx;
        m_y[pos] = y;
        ++pos;
      }
    }
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Constructor failed!");
  }
}

// Swap contents
void CoordinateMatrix::swap(CoordinateMatrix& other) noexcept
{
  std::swap(m_width, other.m_width);
  std::swap(m_height, other.m_height);
  std::swap(m_hash, other.m_hash);
  std::swap(m_x, other.m_x);
  std::swap(m_y, other.m_y);
}

// Project the coordinates. User takes responsibility on making sure the input coordinates
// are in the correct spatial reference. Input/output order is always lon/lat or x/y,
// EPSG rules are followed only temporarily to make the projection work.

bool CoordinateMatrix::transform(const CoordinateTransformation& transformation)
{
  try
  {
    Fmi::hash_combine(m_hash, transformation.hashValue());  // update hash to the new projection
    return transformation.transform(m_x, m_y);
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

std::size_t CoordinateMatrix::hashValue(
    std::size_t nx, std::size_t ny, double x1, double y1, double x2, double y2)
{
  try
  {
    // Note that the hash value calculation order must match that in the
    // BilinearCoordinateTransformation constructor or caching will not work properly.

    auto hash = Fmi::hash_value(nx);
    Fmi::hash_combine(hash, Fmi::hash_value(ny));
    Fmi::hash_combine(hash, Fmi::hash_value(x1));
    Fmi::hash_combine(hash, Fmi::hash_value(y1));
    Fmi::hash_combine(hash, Fmi::hash_value(x2));
    Fmi::hash_combine(hash, Fmi::hash_value(y2));
    return hash;
  }
  catch (...)
  {
    throw Fmi::Exception::Trace(BCP, "Operation failed!");
  }
}

}  // namespace Fmi
