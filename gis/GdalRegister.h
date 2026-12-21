#pragma once

namespace Fmi
{
// Register all GDAL and OGR drivers once per process. Use this instead of calling
// GDALAllRegister() or OGRRegisterAll() directly.
//
// GDALAllRegister() is not thread safe. Concurrent first calls crash while the drivers
// are being registered, and even after that every call rescans the driver plugins
// (GDALDriverManager::AutoLoadDrivers) and frees shared state without a lock, so two
// concurrent calls can free the same memory twice. Engines and plugins run in the same
// process and initialize in parallel threads, so they must all register through this.
//
// Callers that arrive while the registration is running wait until it is done.
void gdalRegisterAll();
}  // namespace Fmi
