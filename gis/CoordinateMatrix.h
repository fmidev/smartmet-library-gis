#pragma once
#include <cstddef>
#include <iterator>
#include <utility>
#include <vector>

namespace Fmi
{
class CoordinateTransformation;

class CoordinateMatrix
{
 public:
  // init to zero size
  CoordinateMatrix() = default;
  // init to missing values
  CoordinateMatrix(std::size_t nx, std::size_t ny);
  // init to a rectilinear grid
  CoordinateMatrix(std::size_t nx, std::size_t ny, double x1, double y1, double x2, double y2);
  // Coordinates made by the caller, x and y row by row. The hash value must identify how the
  // coordinates were made, for example a grid geometry and the options used, and must differ
  // from the hash values of the other constructors. Fmi::bad_hash means the coordinates cannot
  // be identified. Setting a coordinate later still makes the hash value bad.
  CoordinateMatrix(std::size_t nx,
                   std::size_t ny,
                   std::vector<double> x,
                   std::vector<double> y,
                   std::size_t hash);

  // size accessors
  std::size_t width() const { return m_width; }
  std::size_t height() const { return m_height; }

  // data accessors
  double x(std::size_t i, std::size_t j) const { return m_x[i + j * m_width]; }
  double y(std::size_t i, std::size_t j) const { return m_y[i + j * m_width]; }

  std::pair<double, double> operator()(std::size_t i, std::size_t j) const
  {
    const auto pos = i + j * m_width;
    return {m_x[pos], m_y[pos]};
  }

  // data setters are normally not needed, constructing a 1D array of station coordinates
  // is likely the only exception. The hash value no longer describes the coordinates after
  // a change, hence it becomes Fmi::bad_hash.
  void set(std::size_t i, std::size_t j, double xx, double yy)
  {
    const auto pos = i + j * m_width;
    m_x[pos] = xx;
    m_y[pos] = yy;
    m_hash = bad_hash;
  }

  void set(std::size_t i, std::size_t j, const std::pair<double, double>& xy)
  {
    const auto pos = i + j * m_width;
    m_x[pos] = xy.first;
    m_y[pos] = xy.second;
    m_hash = bad_hash;
  }

  template <typename T>
  void set(std::size_t i, std::size_t j, const T& xy)
  {
    const auto pos = i + j * m_width;
    m_x[pos] = xy.X();
    m_y[pos] = xy.Y();
    m_hash = bad_hash;
  }

  // occasionally needed for speed
  void swap(CoordinateMatrix& other) noexcept;

  // Always uses lon/lat x/y ordering.
  bool transform(const Fmi::CoordinateTransformation& transformation);

  // Hash value calculation. The value tells how the matrix was constructed and projected, it
  // is not calculated from the coordinates. It is Fmi::bad_hash once a coordinate has been
  // changed with set(), and such a matrix must not be identified by its hash value, for
  // example in a cache. Fmi::hash_combine keeps a bad hash value bad.

  std::size_t hashValue() const { return m_hash; }

  // Used externally when searching for projected matrices from a cache
  static std::size_t hashValue(
      std::size_t nx, std::size_t ny, double x1, double y1, double x2, double y2);

 private:
  std::size_t m_width = 0;
  std::size_t m_height = 0;
  std::vector<double> m_x;
  std::vector<double> m_y;
  std::size_t m_hash = 0;

  // Fmi::bad_hash of macgyver/Hash.h, which is not included to keep this header light.
  // CoordinateMatrix.cpp checks that the values are equal.
  static constexpr std::size_t bad_hash = 6178996271928UL;

};  // class CoordinateMatrix

}  // namespace Fmi
