#include "../../src/msg/structured_item.h"
#include "test_support.h"

namespace s = openmailstudio::msg::structured;
int main() {
    std::vector<uint8_t> guid{2, 0x20, 6, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
    TEST_CHECK(s::property_set(guid) == s::appt);
    guid[15] ^= 1;
    TEST_CHECK(s::property_set(guid) == s::tag);
    TEST_CHECK(!s::accepts("start", 0x1f) && !s::accepts("startZone", 0x1f));
    TEST_CHECK(s::accepts("Home2TelephoneNumber", 0x101f) && !s::accepts("CompanyName", 0x101f));
    TEST_CHECK(s::kind("IPM.AppointmentExtra").empty() && s::kind("ipm.note").empty());
    s::Values raw;
    // Synthetic Pacific US rules (MS-OXOCAL 2.2.1.39): 02:00, second Sunday
    // of March and first Sunday of November. No time zone lookup on this host.
    std::vector<uint8_t> zone(48);
    zone[0] = 0xe0;
    zone[1] = 1;
    std::fill(zone.begin() + 8, zone.begin() + 12, uint8_t{0xff});
    zone[8] = 0xc4;
    zone[16] = 11;
    zone[20] = 1;
    zone[22] = 2;
    zone[34] = 3;
    zone[38] = 2;
    zone[40] = 2;
    raw["legacyZone"] = {0x102, zone};
    SYSTEMTIME first{};
    first.wYear = 2026;
    first.wMonth = 3;
    first.wDay = 2;
    FILETIME ft{};
    TEST_CHECK(SystemTimeToFileTime(&first, &ft));
    uint32_t d = uint32_t(((uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 600000000);
    // MS-OXOCAL 2.2.1.44: five Mondays; move #3 to Tuesday; delete #4.
    std::vector<uint8_t> pattern;
    auto put = [&](uint32_t value, size_t width = 4) {
        for (size_t i = 0; i < width; ++i)
            pattern.push_back(uint8_t(value >> (8 * i)));
    };
    for (auto v : {0x3004, 0x3004, 0x200b, 1, 0})
        put(v, 2);
    for (auto v : {d % 10080, 1u, 0u, 2u, 0x2022u, 5u, 1u, 2u, d + 14 * 1440, d + 21 * 1440, 1u,
                   d + 15 * 1440, d, d + 28 * 1440, 0x3006u, 0x3008u, 540u, 600u})
        put(v);
    put(1, 2);
    put(d + 15 * 1440 + 660);
    put(d + 15 * 1440 + 705);
    put(d + 14 * 1440 + 540);
    put(0, 2);
    put(0);
    put(0);
    put(0);
    raw["pattern"] = {0x102, pattern};
    auto open = [&](uint32_t window) {
        openmailstudio::msg::BrowseItem item;
        item.item_kind = "appointment";
        s::calendar(item, raw, window);
        return item;
    };
    auto item = open(d / 1440 - 1);
    TEST_CHECK(!item.structured_partial && item.occurrences.size() == 4);
    if (item.occurrences.size() == 4) {
        TEST_CHECK(item.occurrences[0].start == "2026-03-02T17:00:00Z");
        TEST_CHECK(item.occurrences[1].start == "2026-03-09T16:00:00Z");
        TEST_CHECK(item.occurrences[2].start == "2026-03-17T18:00:00Z" &&
                   item.occurrences[2].end == "2026-03-17T18:45:00Z");
        TEST_CHECK(item.occurrences[3].start == "2026-03-30T16:00:00Z");
    }
    TEST_CHECK(open(d / 1440 - 31).occurrences.empty() && open(d / 1440 + 29).occurrences.empty());
    raw["pattern"].bytes[30] = 6; // Count conflicts with last date: retain master only.
    auto bad = open(d / 1440);
    TEST_CHECK(bad.structured_partial && bad.occurrences.empty());
    auto& bytes = raw["pattern"].bytes;
    bytes[30] = 5;
    for (unsigned i = 0; i < 4; ++i)
        bytes[62 + i] = uint8_t((d + 29 * 1440) >> (8 * i)); // Tuesday after last Monday.
    TEST_CHECK(open(d / 1440).structured_partial); // Count-ended: last date is calculated.
    bytes[26] = 0x21; // Date-ended: the explicit deadline can fall between slots.
    auto by_date = open(d / 1440);
    TEST_CHECK(!by_date.structured_partial && by_date.occurrences.size() == 4);
    return openmailstudio::test::finish("structured_calendar_test");
}
