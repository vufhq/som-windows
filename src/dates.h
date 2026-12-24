#pragma once
#include <cstdint>
#include <string>

struct _TIME_ZONE_INFORMATION;

// Wall-clock time, as seconds since 1970.
namespace som::dates {

double Now();

struct Local { int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0; };
// In the PC's time zone, or another.
Local ToLocal(double date, const _TIME_ZONE_INFORMATION* zone = nullptr);

// Swift's Date counts from 2001 in the files its default encoder writes.
inline constexpr double kReference = 978'307'200;
// Swift's Date.distantPast, the start of year 1: for a time that couldn't be read.
inline constexpr double kDistantPast = -62'135'769'600;

} // namespace som::dates
