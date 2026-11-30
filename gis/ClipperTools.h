// ======================================================================
/*!
 * \brief Tools shared by the clippers which reconnect the parts of clipped lines and polygons
 *
 * For internal use by RectClipper and ShapeClipper.
 */
// ======================================================================

#pragma once

#include <cstddef>
#include <functional>
#include <limits>
#include <list>
#include <ogr_geometry.h>
#include <vector>

namespace Fmi
{
namespace ClipperTools
{
// A few lines are searched fastest by looking at all of them, indexes pay off for more
const std::size_t max_scanned_lines = 32;

// Exact coordinates as a hash table key
struct PointKey
{
  double x = 0;
  double y = 0;
  bool operator==(const PointKey& other) const { return x == other.x && y == other.y; }
};

struct PointKeyHash
{
  std::size_t operator()(const PointKey& p) const
  {
    // Adding zero makes negative zero hash like zero, since they are equal
    const std::size_t h1 = std::hash<double>()(p.x + 0.0);
    const std::size_t h2 = std::hash<double>()(p.y + 0.0);
    return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
  }
};

const std::size_t npos = std::numeric_limits<std::size_t>::max();

using Lines = std::vector<OGRLineString*>;

// Remove the used lines from the list, the remaining ones stay in the original order.
// The list must still be in the state from which the vector was created.
inline void remove_used_lines(std::list<OGRLineString*>& lines, const Lines& all)
{
  auto it = lines.begin();
  for (const auto* line : all)
  {
    if (line == nullptr)
      it = lines.erase(it);
    else
      ++it;
  }
}

// Assign holes to the first polygon whose exterior contains the first point of the hole.
// The polygons take ownership of the holes. A hole inside no polygon is deleted.
// The list of holes is cleared.
void assign_holes(std::list<OGRPolygon*>& polygons, std::list<OGRLinearRing*>& holes);

}  // namespace ClipperTools
}  // namespace Fmi
