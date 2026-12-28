#define NOMINMAX
#include <algorithm>
#include <windows.h>

#include "openmailstudio/msg/browse.h"

#include "source_text.h"
#include "structured_item.h"

namespace openmailstudio::msg::structured {
namespace {
using namespace eml_calendar;
std::string iso(const SYSTEMTIME& t) {
    char b[32];
    std::snprintf(b, sizeof(b), "%04u-%02u-%02uT%02u:%02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour,
                  t.wMinute, t.wSecond);
    return b;
}
std::optional<SYSTEMTIME> clock(uint64_t x) {
    FILETIME ft{DWORD(x), DWORD(x >> 32)};
    SYSTEMTIME t{};
    if (x && FileTimeToSystemTime(&ft, &t) && t.wYear <= 9999)
        return t;
    return {};
}
struct Definition {
    std::string label, effective;
    std::vector<std::pair<unsigned, Zone>> rules;
};
// MS-OXOCAL 2.2.1.41-43: key name and complete TZRULE records; choose by year.
std::optional<Definition> definition(const Value& v, bool series) {
    if (v.type != 0x0102)
        return {};
    const auto& b = v.bytes;
    util::ByteView view(b.data(), b.size());
    if (b.size() < 10 || b[0] != 2 || b[1] != 1)
        return {};
    auto u = [&](size_t at) { return view.u16(at).value(); };
    auto n = u(6), header = u(2);
    if (u(4) != 2 || n > 260 || header != 6 + 2 * n || size_t(4 + header) > b.size())
        return {};
    auto count = u(8 + 2 * n);
    if (!count || count > 1024 || b.size() != size_t(4 + header + 66 * count))
        return {};
    Definition z;
    auto name = decode_source_string({b.begin() + 8, b.begin() + 8 + 2 * n}, 0, 0x001f, 0, 1024);
    if (!name.ok())
        return {};
    z.label = name.take();
    unsigned effective = 0;
    for (unsigned i = 0; i < count; ++i) {
        auto p = 4 + header + 66 * i;
        auto year = u(p + 6), flags = u(p + 4);
        if (b[p] != 2 || b[p + 1] != 1 || u(p + 2) != 0x3e || (i && year <= z.rules.back().first) ||
            year > 9999 || (flags & 3) != (flags & 2 ? (series ? 3 : 2) : 0))
            return {};
        effective += (flags & 2) != 0;
        std::array<uint8_t, 48> data{};
        std::copy_n(b.begin() + p + 22, 12, data.begin());
        std::copy_n(b.begin() + p + 34, 2, data.begin() + 12);
        std::copy_n(b.begin() + p + 34, 16, data.begin() + 14);
        std::copy_n(b.begin() + p + 50, 2, data.begin() + 30);
        std::copy_n(b.begin() + p + 50, 16, data.begin() + 32);
        auto rule = zone({data.data(), data.size()});
        if (!rule.ok())
            return {};
        if (flags & 2)
            z.effective = rule.value().id;
        z.rules.emplace_back(year, rule.take());
    }
    if (effective != 1)
        return {};
    return z;
}
const Zone* rule(const std::optional<Definition>& d, unsigned year, const Zone* fallback) {
    if (!d)
        return fallback;
    for (auto it = d->rules.rbegin(); it != d->rules.rend(); ++it)
        if (it->first <= year)
            return &it->second;
    return nullptr;
}
} // namespace
void calendar(BrowseItem& item, const Values& raw, uint32_t window_day) {
    using namespace eml_calendar;
    auto field = [&](const char* k, std::string v) { item.fields.emplace_back(k, std::move(v)); };
    auto number = [&](const char* k, uint16_t type) -> std::optional<uint64_t> {
        auto it = raw.find(k);
        if (it == raw.end())
            return {};
        auto& v = it->second;
        util::ByteView b(v.bytes.data(), v.bytes.size());
        if (v.type == type) {
            if (type == 0x40 && b.size() == 8)
                return b.u64(0).value();
            if (type == 3 && b.size() == 4)
                return b.u32(0).value();
            if (type == 0xb && b.size() == 4 && b.u32(0).value() <= 1)
                return b.u32(0).value();
        }
        item.structured_partial = true;
        return {};
    };
    auto rawzone = [&](const char* k, bool series = false) -> std::optional<Definition> {
        auto it = raw.find(k);
        if (it == raw.end())
            return {};
        auto z = definition(it->second, series);
        if (z) {
            field(k, z->label);
        } else
            item.structured_partial = true;
        return z;
    };
    auto start = number("start", 0x40), end = number("end", 0x40);
    auto all = number("allDay", 0xb), state = number("stateFlags", 3),
         mt = number("meetingType", 3);
    if (state) {
        field("stateFlags", std::to_string(*state));
        if (item.item_kind == "appointment" && (*state & 1))
            item.item_kind = (*state & 4) ? "canceledMeeting" : "meeting";
    }
    if (mt) {
        field("meetingType", std::to_string(*mt));
        if (item.item_kind == "request" && (*mt == 0x10000 || *mt == 0x20000))
            item.item_kind = "update";
    }
    if (auto n = number("sequence", 3))
        field("sequence", std::to_string(*n));
    if (all)
        field("allDay", *all ? "1" : "0");
    auto sz = rawzone("startZone"), ez = rawzone("endZone"), rz = rawzone("seriesZone", true);
    std::optional<Zone> old;
    if (auto it = raw.find("legacyZone"); it != raw.end()) {
        auto& v = it->second;
        auto parsed = zone({v.bytes.data(), v.bytes.size()});
        if (v.type == 0x0102 && parsed.ok())
            old = parsed.take();
        else
            item.structured_partial = true;
    }
    auto legacy = old ? &*old : nullptr;
    auto wall = [&](const char* k, const char* wk, std::optional<uint64_t> ticks,
                    const std::optional<Definition>& z) {
        std::string result;
        if (!ticks)
            return result;
        auto utc = clock(*ticks);
        if (!utc) {
            item.structured_partial = true;
            return result;
        }
        field(k, iso(*utc) + "Z");
        if (auto r = rule(z, utc->wYear, legacy)) {
            auto localtime = local(*r, *ticks);
            if (localtime.ok()) {
                result = iso(localtime.value());
                field(wk, result);
            } else
                item.structured_partial = true;
        }
        return result;
    };
    auto wall_start = wall("start", "wallStart", start, sz);
    auto wall_end = wall("end", "wallEnd", end, ez);
    auto series = number("recurring", 0xb);
    if (!raw.contains("pattern") && !series.value_or(0))
        return;
    field("recurring", "1");
    auto it = raw.find("pattern");
    if (it == raw.end() || it->second.type != 0x0102) {
        item.structured_partial = true;
        return;
    }
    const auto& bytes = it->second.bytes;
    auto parsed = weekly({bytes.data(), bytes.size()});
    if (!parsed.ok() || (!legacy && !rz)) {
        item.structured_partial = true;
        return;
    }
    auto& w = parsed.value();
    // When the effective TZRULE conflicts, MS-OXOCAL 2.2.1.41 gives the legacy TZ precedence.
    if (legacy && rz && rz->effective != legacy->id)
        rz.reset();
    const uint32_t first = w.start / 1440;
    const uint32_t begin = window_day ? window_day : first;
    if (begin > UINT32_MAX / 1440) {
        item.structured_partial = true;
        return;
    }
    const uint64_t lo = uint64_t(begin) * 1440, hi = lo + 31 * 1440;
    auto first_date = minute_date(w.start);
    if (!first_date.ok())
        return;
    const auto anchor = int64_t(first) - (first_date.value().wDayOfWeek + 7 - w.dow) % 7;
    auto active = [&](uint32_t day) {
        if (day < first || (w.end_type != 0x2023 && w.end_type != UINT32_MAX && day > w.end / 1440))
            return false;
        const auto away = int64_t(day) - anchor;
        return (away / 7) % w.period == 0 && (w.mask & (1u << ((w.dow + away) % 7))) != 0;
    };
    // Count the original slots before exceptions. Bound the calculation to
    // the seven weekdays regardless of how long the series lasts (MS-OXOCAL 2.2.1.44.1).
    if (w.end_type == 0x2021 || w.end_type == 0x2022) {
        uint64_t count = 0;
        for (int i = 0; i < 7; ++i)
            if (w.mask & (1u << ((w.dow + i) % 7))) {
                auto a = anchor + i;
                const int period = int(w.period) * 7;
                if (a < first)
                    a += period;
                if (a <= w.end / 1440)
                    count += 1 + (int64_t(w.end / 1440) - a) / period;
            }
        // Outlook can store a non-occurrence deadline for "end after date".
        // Only for "end after N" is the last date calculated from the count.
        if (count != w.count || (w.end_type == 0x2022 && !active(w.end / 1440))) {
            item.structured_partial = true;
            return;
        }
    }
    if (std::any_of(w.deleted.begin(), w.deleted.end(),
                    [&](auto d) { return !active(d / 1440); })) {
        item.structured_partial = true;
        return;
    }
    std::string place;
    for (auto& [k, v] : item.fields)
        if (k == "location")
            place = v;
    std::vector<BrowseItem::Occurrence> occurrences;
    size_t cost = 0;
    auto add = [&](uint64_t a, uint64_t b, const std::string& title, const std::string& where) {
        if (b <= lo || a >= hi)
            return true;
        auto s = minute_date(a), e = minute_date(b);
        if (!s.ok() || !e.ok())
            return false;
        auto zs = rule(rz, s.value().wYear, legacy), ze = rule(rz, e.value().wYear, legacy);
        if (!zs || !ze)
            return false;
        auto u = utc(*zs, s.value()), v = utc(*ze, e.value());
        if (!u.ok() || !v.ok() || v.value() <= u.value())
            return false;
        auto us = clock(u.value()), ue = clock(v.value());
        if (!us || !ue)
            return false;
        if ((cost += title.size() + where.size() + 128) > 64 * 1024 || occurrences.size() >= 64)
            return false;
        occurrences.push_back(
            {iso(*us) + "Z", iso(*ue) + "Z", iso(s.value()), iso(e.value()), title, where});
        return true;
    };
    bool ok = true;
    // At most 38 candidate days, irrespective of how old or long the series is.
    for (uint32_t d = std::max(first, begin > 7 ? begin - 7 : 0u); uint64_t(d) * 1440 < hi && ok;
         ++d) {
        auto minutes = uint64_t(d) * 1440;
        if (active(d) && minutes <= UINT32_MAX &&
            !std::binary_search(w.deleted.begin(), w.deleted.end(), uint32_t(minutes)))
            ok = add(minutes + w.start_offset, minutes + w.end_offset, item.subject, place);
    }
    for (auto& ex : w.exceptions) {
        if (!ok || ex.start >= hi || ex.end <= lo)
            continue;
        auto decode = [&](unsigned flag, const std::vector<uint8_t>& value, std::string original) {
            if (ex.flags & flag) {
                auto s = decode_source_string(value, 0, 0x1f, 0, 8192);
                if (!s.ok())
                    ok = false;
                else
                    return s.take();
            }
            return original;
        };
        auto title = decode(1, ex.subject, item.subject), where = decode(16, ex.location, place);
        ok = ok && add(ex.start, ex.end, title, where);
    }
    if (!ok) {
        item.structured_partial = true;
        return;
    }
    std::sort(occurrences.begin(), occurrences.end(),
              [](const auto& a, const auto& b) { return a.start < b.start; });
    field("weekInterval", std::to_string(w.period));
    field("weekMask", std::to_string(w.mask));
    field("ruleStart", iso(first_date.value()).substr(0, 10));
    if (w.end_type == 0x2021 || w.end_type == 0x2022) {
        field("ruleEnd", iso(minute_date(w.end).value()).substr(0, 10));
        field("ruleCount", std::to_string(w.count));
    }
    field("modifiedCount", std::to_string(w.exceptions.size()));
    field("deletedCount", std::to_string(w.deleted.size() - w.exceptions.size()));
    auto from = minute_date(lo);
    if (!from.ok()) {
        item.structured_partial = true;
        return;
    }
    field("window", iso(from.value()).substr(0, 10));
    item.occurrences = std::move(occurrences);
}
} // namespace openmailstudio::msg::structured
