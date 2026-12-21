#include "GdalRegister.h"
#include <gdal.h>
#include <mutex>

namespace Fmi
{
void gdalRegisterAll()
{
  static std::once_flag flag;
  std::call_once(flag, [] { GDALAllRegister(); });
}
}  // namespace Fmi
