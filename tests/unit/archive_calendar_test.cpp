#define NOMINMAX
#include <iostream>

#include "../../src/cli/archive_calendar.h"

using namespace openmailstudio::cli::calendar;

static DYNAMIC_TIME_ZONE_INFORMATION lookup(const wchar_t* key) {
    DYNAMIC_TIME_ZONE_INFORMATION z{};
    for (DWORD i = 0; EnumDynamicTimeZoneInformation(i, &z) == ERROR_SUCCESS; ++i)
        if (wcscmp(z.TimeZoneKeyName, key) == 0)
            return z;
    throw std::runtime_error("Windows time zone missing");
}

static uint64_t stamp(WORD year, WORD month, WORD d, WORD h, WORD m) {
    SYSTEMTIME s{year, month, 0, d, h, m};
    FILETIME ft{};
    if (!SystemTimeToFileTime(&s, &ft))
        throw std::runtime_error("Invalid fixture");
    return (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::cerr << #expr << '\n';                                                            \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)
int main() {
    auto east = lookup(L"Taipei Standard Time");
    auto ny = lookup(L"Eastern Standard Time");
    auto boundary = stamp(2023, 12, 31, 16, 0);
    CHECK(day(0, &east) == "");
    CHECK(day(boundary - 1, &east) == "2023-12-31");
    CHECK(day(boundary, &east) == "2024-01-01");
    CHECK(day(boundary, &ny) == "2023-12-31");
    CHECK(day(stamp(2024, 3, 1, 0, 0), &ny) == "2024-02-29");
    CHECK(day(stamp(2024, 3, 10, 4, 30), &ny) == "2024-03-09");
    CHECK(day(stamp(2024, 3, 11, 4, 30), &ny) == "2024-03-11");
    CHECK(day(stamp(2024, 11, 3, 4, 30), &ny) == "2024-11-03");
    CHECK(day(stamp(2024, 11, 4, 4, 30), &ny) == "2024-11-03");
    CHECK(identity(east) != identity(ny));
    auto fixed = ny;
    fixed.DynamicDaylightTimeDisabled = TRUE;
    CHECK(identity(ny) != identity(fixed));
    CHECK(day(stamp(2024, 3, 11, 4, 30), &fixed) == "2024-03-10");
}
