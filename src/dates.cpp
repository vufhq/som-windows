#include "dates.h"
#include <windows.h>
#include <cmath>

namespace som::dates {
namespace { constexpr double kFileTimeTo1970 = 11'644'473'600.0; }

double Now() {
  FILETIME t;
  GetSystemTimePreciseAsFileTime(&t);
  return ((uint64_t)t.dwHighDateTime << 32 | t.dwLowDateTime) / 1e7 - kFileTimeTo1970;
}

Local ToLocal(double date, const TIME_ZONE_INFORMATION* zone) {
  const double since1601 = date + kFileTimeTo1970;
  if (!(since1601 >= 0) || since1601 > 9e11) return {};
  const uint64_t ticks = (uint64_t)std::floor(since1601) * 10'000'000ull;
  const FILETIME file{(DWORD)ticks, (DWORD)(ticks >> 32)};
  SYSTEMTIME utc, local;
  if (!FileTimeToSystemTime(&file, &utc) || !SystemTimeToTzSpecificLocalTime(zone, &utc, &local)) return {};
  return {local.wYear, local.wMonth, local.wDay, local.wHour, local.wMinute, local.wSecond};
}

} // namespace som::dates
