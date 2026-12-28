#pragma once

#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <windows.h>

namespace openmailstudio::cli::calendar {
inline std::string iso(const SYSTEMTIME& s) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04u-%02u-%02u", s.wYear, s.wMonth, s.wDay);
    return buf;
}

// The local calendar is a projection only. The original FILETIME is never rewritten.
// An empty date denotes an undated item. A failed time-zone conversion must stop the job.
inline std::optional<std::string> day(uint64_t ticks, const DYNAMIC_TIME_ZONE_INFORMATION* zone) {
    FILETIME ft{DWORD(ticks), DWORD(ticks >> 32)};
    SYSTEMTIME utc{}, local{};
    if (!ticks || !FileTimeToSystemTime(&ft, &utc))
        return std::string{};
    if (!zone)
        return iso(utc);
    // A supplied dynamic zone can still load historical DST rules by registry key.
    // Use the standard offset alone when Windows automatic adjustment is disabled.
    if (zone->DynamicDaylightTimeDisabled) {
        TIME_ZONE_INFORMATION fixed{};
        fixed.Bias = zone->Bias + zone->StandardBias;
        if (!SystemTimeToTzSpecificLocalTime(&fixed, &utc, &local))
            return std::nullopt;
        return iso(local);
    }
    if (!SystemTimeToTzSpecificLocalTimeEx(zone, &utc, &local))
        return std::nullopt;
    return iso(local);
}

// Use the Windows key and rules, independent of display language and current DST season.
inline std::string identity(const DYNAMIC_TIME_ZONE_INFORMATION& z) {
    auto rule = [](const SYSTEMTIME& t) {
        return iso(t) + "/" + std::to_string(t.wDayOfWeek) + "/" + std::to_string(t.wHour) + "/" +
               std::to_string(t.wMinute) + "/" + std::to_string(t.wSecond) + "/" +
               std::to_string(t.wMilliseconds);
    };
    std::string id = "local-v1";
    for (wchar_t c : z.TimeZoneKeyName) {
        if (!c)
            break;
        id += "." + std::to_string(c);
    }
    return id + ":" + std::to_string(z.DynamicDaylightTimeDisabled) + ":" + std::to_string(z.Bias) +
           ":" + std::to_string(z.StandardBias) + ":" + std::to_string(z.DaylightBias) + ":" +
           rule(z.StandardDate) + ":" + rule(z.DaylightDate);
}
} // namespace openmailstudio::cli::calendar
