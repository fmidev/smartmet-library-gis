#pragma once

#include <cpl_error.h>
#include <string>

namespace Fmi
{
// GDAL reports the reason for most failures through the CPL error state instead
// of the return value, which says only that the call failed. This returns the
// pending message as a suffix for an exception message, ": <message>", or an
// empty string if GDAL has reported nothing since the last CPLErrorReset().
//
// The state is thread specific and is not cleared by successful calls, so call
// CPLErrorReset() before the call whose failure is to be reported, or the
// message may belong to an earlier, unrelated failure.
inline std::string gdalErrorSuffix()
{
  const char* msg = CPLGetLastErrorMsg();
  if (msg == nullptr || *msg == '\0')
    return {};
  return std::string(": ") + msg;
}
}  // namespace Fmi
