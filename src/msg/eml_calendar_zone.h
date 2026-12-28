#pragma once

#include <array>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "openmailstudio/util/sha256.h"

// Included after windows.h by the EML serializer. Source layout: MS-OXOCAL
// 2.2.1.39, SYSTEMTIME fields: MS-DTYP 2.3.13; RFC 5545 3.6.5 observances.
namespace openmailstudio::msg::eml_calendar {
struct Zone {
    TIME_ZONE_INFORMATION info{};
    std::string id;
};
inline util::DataError zone_error() {
    return util::make_error(util::ErrorKind::kUnsupported, "eml_export.calendar_timezone", 0);
}
inline std::string date(const SYSTEMTIME& t, bool utc = false) {
    char out[24];
    std::snprintf(out, sizeof(out), "%04u%02u%02uT%02u%02u%02u%s", t.wYear, t.wMonth, t.wDay,
                  t.wHour, t.wMinute, t.wSecond, utc ? "Z" : "");
    return out;
}
inline util::Result<Zone> zone(util::ByteView data) {
    if (data.size() != 48)
        return zone_error();
    auto u16 = [&](size_t at) {
        return WORD(data.data()[at] | unsigned(data.data()[at + 1]) << 8);
    };
    auto i32 = [&](size_t at) {
        uint32_t value = 0;
        for (unsigned i = 0; i < 4; ++i)
            value |= uint32_t(data.data()[at + i]) << (8 * i);
        return LONG(int64_t(value) - (value & 0x80000000u ? 0x100000000ll : 0));
    };
    auto system = [&](size_t at) {
        return SYSTEMTIME{u16(at),     u16(at + 2),  u16(at + 4),  u16(at + 6),
                          u16(at + 8), u16(at + 10), u16(at + 12), u16(at + 14)};
    };
    Zone z;
    z.info.Bias = i32(0);
    z.info.StandardBias = i32(4);
    z.info.DaylightBias = i32(8);
    z.info.StandardDate = system(14);
    z.info.DaylightDate = system(32);
    const auto& s = z.info.StandardDate;
    const auto& d = z.info.DaylightDate;
    if (u16(12) != s.wYear || u16(30) != d.wYear || bool(s.wMonth) != bool(d.wMonth))
        return zone_error();
    for (auto bias :
         {int64_t(z.info.Bias) + z.info.StandardBias, int64_t(z.info.Bias) + z.info.DaylightBias})
        if (bias <= -1440 || bias >= 1440)
            return zone_error();
    for (const auto& t : {s, d}) {
        if (t.wMonth > 12 || t.wHour > 23 || t.wMinute > 59 || t.wSecond > 59 || t.wMilliseconds)
            return zone_error();
        if (t.wMonth && ((!t.wYear && (t.wDay < 1 || t.wDay > 5 || t.wDayOfWeek > 6)) ||
                         (t.wYear && (t.wYear < 1601 || t.wYear > 9999 || !t.wDay || t.wDay > 31))))
            return zone_error();
    }
    util::Sha256 hash;
    auto status = hash.update(data);
    if (!status.ok())
        return status.error();
    z.id = "OPENMAILSTUDIO/" + util::sha256_hex(hash.digest());
    return z;
}
inline util::Result<SYSTEMTIME> local(const Zone& z, uint64_t utc) {
    FILETIME f{DWORD(utc), DWORD(utc >> 32)};
    SYSTEMTIME input{}, out{};
    if (!utc || !FileTimeToSystemTime(&f, &input) ||
        !SystemTimeToTzSpecificLocalTime(&z.info, &input, &out))
        return zone_error();
    return out;
}
inline util::Result<uint64_t> utc(const Zone& z, const SYSTEMTIME& input) {
    FILETIME f{};
    if (!SystemTimeToFileTime(&input, &f))
        return zone_error();
    const uint64_t wall = uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime;
    std::optional<uint64_t> result;
    // Roundtrip both possible biases. Nonexistent/ambiguous local times are
    // refused instead of silently choosing one side of a DST transition.
    for (auto extra : {z.info.StandardBias, z.info.DaylightBias}) {
        const int64_t delta = (int64_t(z.info.Bias) + extra) * 600000000ll;
        if (delta < 0 && wall < uint64_t(-delta))
            continue;
        const uint64_t candidate = uint64_t(int64_t(wall) + delta);
        auto back = local(z, candidate);
        if (!back.ok())
            continue;
        const auto& b = back.value();
        if (b.wYear != input.wYear || b.wMonth != input.wMonth || b.wDay != input.wDay ||
            b.wHour != input.wHour || b.wMinute != input.wMinute || b.wSecond != input.wSecond ||
            b.wMilliseconds != input.wMilliseconds)
            continue;
        if (result && *result != candidate)
            return zone_error();
        result = candidate;
    }
    if (!result)
        return zone_error();
    return *result;
}
inline util::Result<bool> definition(const Zone& legacy, util::ByteView bytes) {
    // MS-OXOCAL 2.2.1.41/41.1: validate TZDEFINITION and use the legacy
    // rule when its five fields disagree with the effective TZRULE.
    if (bytes.size() < 10 || bytes.data()[0] != 2 || bytes.data()[1] != 1)
        return zone_error();
    auto u16 = [&](size_t p) {
        return unsigned(bytes.data()[p]) | unsigned(bytes.data()[p + 1]) << 8;
    };
    const auto chars = u16(6), header = u16(2);
    if (u16(4) != 2 || chars > 260 || header != 6 + 2 * chars || 4 + header > bytes.size())
        return zone_error();
    const auto count = u16(8 + 2 * chars);
    if (!count || count > 1024 || bytes.size() != 4 + header + 66 * count)
        return zone_error();
    std::vector<Zone> rules;
    size_t effective = 0, active = 0;
    bool canonical = true;
    unsigned previous = 0;
    for (size_t i = 0; i < count; ++i) {
        const size_t at = 4 + header + 66 * i;
        const auto flags = u16(at + 4), year = u16(at + 6);
        if (bytes.data()[at] != 2 || bytes.data()[at + 1] != 1 || u16(at + 2) != 0x3e ||
            year > 9999 || (i && year <= previous))
            return zone_error();
        previous = year;
        if (flags != 0 && flags != 3)
            canonical = false;
        for (size_t j = at + 8; j < at + 22; ++j)
            if (bytes.data()[j])
                canonical = false;
        std::array<uint8_t, 48> data{};
        std::copy_n(bytes.data() + at + 22, 12, data.data());
        std::copy_n(bytes.data() + at + 34, 2, data.data() + 12);
        std::copy_n(bytes.data() + at + 34, 16, data.data() + 14);
        std::copy_n(bytes.data() + at + 50, 2, data.data() + 30);
        std::copy_n(bytes.data() + at + 50, 16, data.data() + 32);
        auto parsed = zone({data.data(), data.size()});
        if (!parsed.ok())
            return parsed.error();
        rules.push_back(parsed.take());
        if (flags & 2) {
            effective = i;
            ++active;
        }
    }
    if (active != 1)
        return zone_error();
    if (rules[effective].id != legacy.id)
        return canonical; // Specified legacy fallback.
    // A changing historical rule requires a range-aware VTIMEZONE. Never
    // flatten it to the effective rule; retain the explicit refusal for now.
    for (const auto& rule : rules)
        if (rule.id != legacy.id)
            return zone_error();
    return canonical;
}
inline std::string offset(int64_t bias) {
    // Windows bias is minutes added to LOCAL to get UTC; RFC offset is LOCAL-UTC.
    auto minutes = bias < 0 ? -bias : bias;
    char out[16];
    std::snprintf(out, sizeof(out), "%c%02u%02u", bias > 0 ? '-' : '+', unsigned(minutes / 60),
                  unsigned(minutes % 60));
    return out;
}
inline util::Result<std::vector<std::string>> observances(const Zone& z, WORD reference_year) {
    std::vector<std::string> out = {"BEGIN:VTIMEZONE", "TZID:" + z.id};
    auto standard = int64_t(z.info.Bias) + z.info.StandardBias;
    auto daylight = int64_t(z.info.Bias) + z.info.DaylightBias;
    auto add = [&](const char* kind, SYSTEMTIME t, int64_t before, int64_t after) -> bool {
        const bool relative = !t.wYear;
        auto ordinal = t.wDay, weekday = t.wDayOfWeek;
        if (!t.wMonth) {
            t = {};
            t.wYear = 1601;
            t.wMonth = t.wDay = 1;
        } else if (relative) {
            t.wYear = std::max(WORD(1601), WORD(reference_year - 1));
            t.wDay = 1;
            FILETIME f{};
            SYSTEMTIME first{};
            if (!SystemTimeToFileTime(&t, &f) || !FileTimeToSystemTime(&f, &first))
                return false;
            unsigned days = 31;
            if (t.wMonth == 4 || t.wMonth == 6 || t.wMonth == 9 || t.wMonth == 11)
                days = 30;
            if (t.wMonth == 2)
                days = 28 + (t.wYear % 4 == 0 && (t.wYear % 100 != 0 || t.wYear % 400 == 0));
            t.wDay = WORD(1 + (weekday + 7 - first.wDayOfWeek) % 7 + 7 * (ordinal - 1));
            if (t.wDay > days)
                t.wDay -= 7;
        }
        FILETIME f{};
        if (!SystemTimeToFileTime(&t, &f))
            return false;
        out.push_back("BEGIN:" + std::string(kind));
        out.push_back("DTSTART:" + date(t));
        out.push_back("TZOFFSETFROM:" + offset(before));
        out.push_back("TZOFFSETTO:" + offset(after));
        if (relative && ordinal) {
            constexpr const char* weekdays[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
            out.push_back("RRULE:FREQ=YEARLY;BYMONTH=" + std::to_string(t.wMonth) + ";BYDAY=" +
                          (ordinal == 5 ? "-1" : std::to_string(ordinal)) + weekdays[weekday]);
        }
        out.push_back("END:" + std::string(kind));
        return true;
    };
    if (z.info.StandardDate.wMonth) {
        if (!add("STANDARD", z.info.StandardDate, daylight, standard) ||
            !add("DAYLIGHT", z.info.DaylightDate, standard, daylight))
            return zone_error();
    } else if (!add("STANDARD", {}, standard, standard))
        return zone_error();
    out.push_back("END:VTIMEZONE");
    return out;
}
} // namespace openmailstudio::msg::eml_calendar
