// ======================================================================
/*!
 * \note The user is responsible for calling Fmi::gdalRegisterAll() (GdalRegister.h) in the
 *       application init phase.
 */
// ======================================================================

#pragma once

#include "Types.h"

#include <string>

namespace Fmi
{
class Host
{
 public:
  Host() = delete;

  Host(std::string theHostname,
       std::string theDatabase,
       std::string theUsername,
       std::string thePassword,
       int thePort = 5432);

  GDALDataPtr connect() const;

 private:
  std::string dataSource() const;

  const std::string itsHostname;
  const std::string itsDatabase;
  const std::string itsUsername;
  const std::string itsPassword;
  const int itsPort;
};
}  // namespace Fmi
