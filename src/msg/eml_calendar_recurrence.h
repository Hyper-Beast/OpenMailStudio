#pragma once

#include <algorithm>
#include <optional>
#include <vector>

// MS-OXOCAL 2.2.1.44.1-5. Bounded weekly AppointmentRecurrencePattern decoder.
// Other pattern/calendar types remain explicit refusals, never single events.
namespace openmailstudio::msg::eml_calendar {
struct Exception {
    uint32_t start{}, end{}, original{};
    uint16_t flags{};
    std::optional<uint32_t> meeting, reminder_delta, reminder_set, busy, attachment, subtype, color;
    std::vector<uint8_t> subject, location; // ExtendedException's authoritative UTF-16LE.
};
struct Weekly {
    uint32_t first{}, period{}, mask{}, end_type{}, count{}, dow{}, start{}, end{}, start_offset{},
        end_offset{};
    std::vector<uint32_t> deleted, modified;
    std::vector<Exception> exceptions;
};
inline util::DataError recurrence_error() {
    return util::make_error(util::ErrorKind::kUnsupported, "eml_export.calendar_recurrence", 0);
}
inline util::Result<SYSTEMTIME> minute_date(uint64_t minutes) {
    const uint64_t ticks = minutes * 600000000ull;
    FILETIME ft{DWORD(ticks), DWORD(ticks >> 32)};
    SYSTEMTIME out{};
    if (minutes > UINT32_MAX || !FileTimeToSystemTime(&ft, &out) || out.wYear > 9999)
        return recurrence_error();
    return out;
}
inline util::Result<Weekly> weekly(util::ByteView bytes) {
    size_t pos = 0;
    bool valid = bytes.size() <= 1024 * 1024;
    auto read = [&](size_t size = 4) -> uint32_t {
        if (pos > bytes.size() || size > bytes.size() - pos) {
            valid = false;
            return 0;
        }
        uint32_t n = 0;
        for (size_t i = 0; i < size; ++i)
            n |= uint32_t(bytes.data()[pos++]) << (8 * i);
        return n;
    };
    auto skip = [&](uint32_t size) {
        if (pos > bytes.size() || size > bytes.size() - pos)
            valid = false;
        else
            pos += size;
    };
    auto wide = [&]() {
        auto length = read(2) * 2;
        std::vector<uint8_t> out;
        if (pos <= bytes.size() && length <= bytes.size() - pos)
            out.assign(bytes.data() + pos, bytes.data() + pos + length);
        skip(length);
        return out;
    };
    const auto reader = read(2), writer = read(2), frequency = read(2), pattern = read(2),
               calendar = read(2);
    if (!valid || reader != 0x3004 || writer != 0x3004 || frequency != 0x200b || pattern != 1 ||
        calendar != 0)
        return recurrence_error();
    Weekly w;
    w.first = read();
    w.period = read();
    auto sliding = read();
    w.mask = read();
    w.end_type = read();
    w.count = read();
    w.dow = read();
    auto dates = [&](std::vector<uint32_t>& out) {
        auto count = read();
        if (count > 4096) {
            valid = false;
            return;
        }
        for (uint32_t i = 0; i < count && valid; ++i) {
            auto date = read();
            if (date % 1440 || (!out.empty() && date <= out.back()))
                valid = false;
            out.push_back(date);
        }
    };
    dates(w.deleted);
    dates(w.modified);
    w.start = read();
    w.end = read();
    const auto reader2 = read(), writer2 = read();
    w.start_offset = read();
    w.end_offset = read();
    auto count = read(2);
    if (!valid || !w.period || w.period > 99 || sliding || !w.mask || w.mask > 127 || w.dow > 6 ||
        w.start % 1440 || w.start_offset >= 1440 || w.end_offset <= w.start_offset ||
        w.end_offset > 10080 || reader2 != 0x3006 || (writer2 != 0x3008 && writer2 != 0x3009) ||
        count != w.modified.size() || count > w.deleted.size() || count > 4096)
        return recurrence_error();
    auto start = minute_date(w.start);
    if (!start.ok() || !(w.mask & (1u << start.value().wDayOfWeek)) ||
        w.first != (uint64_t(w.start) + w.period * 10080 -
                    ((start.value().wDayOfWeek + 7 - w.dow) % 7) * 1440) % (w.period * 10080))
        return recurrence_error();
    const bool finite = w.end_type == 0x2021 || w.end_type == 0x2022;
    if (finite ? (!w.count || w.end < w.start || w.end % 1440 || !minute_date(w.end).ok())
               : ((w.end_type != 0x2023 && w.end_type != UINT32_MAX) || w.end != 0x5ae980df))
        return recurrence_error();
    for (uint32_t i = 0; i < count && valid; ++i) {
        Exception e;
        e.start = read();
        e.end = read();
        e.original = read();
        e.flags = uint16_t(read(2));
        auto ansi = [&]() {
            auto length = read(2), length2 = read(2);
            if (length != length2 + 1)
                valid = false;
            skip(length2);
        };
        if (e.flags & 1)
            ansi();
        if (e.flags & 2)
            e.meeting = read();
        if (e.flags & 4)
            e.reminder_delta = read();
        if (e.flags & 8)
            e.reminder_set = read();
        if (e.flags & 16)
            ansi();
        if (e.flags & 32)
            e.busy = read();
        if (e.flags & 64)
            e.attachment = read();
        if (e.flags & 128)
            e.subtype = read();
        if (e.flags & 256)
            e.color = read();
        if ((e.flags & ~0x3ff) || e.end <= e.start || !minute_date(e.end).ok() ||
            e.original % 1440 != w.start_offset ||
            !std::binary_search(w.deleted.begin(), w.deleted.end(),
                                e.original - e.original % 1440) ||
            !std::binary_search(w.modified.begin(), w.modified.end(), e.start - e.start % 1440) ||
            (e.reminder_set && *e.reminder_set > 1) || (e.busy && *e.busy > 4) ||
            (e.attachment && *e.attachment > 1) || (e.subtype && *e.subtype != 0))
            valid = false;
        for (const auto& old : w.exceptions)
            if (old.original == e.original || old.start / 1440 == e.start / 1440)
                valid = false;
        w.exceptions.push_back(std::move(e));
    }
    if (read() != 0)
        valid = false; // ReservedBlock1Size MUST be zero.
    for (auto& e : w.exceptions) {
        if (writer2 >= 0x3009) {
            auto size = read();
            if (size < 4)
                valid = false;
            skip(size);
        }
        if (read() != 0)
            valid = false; // ReservedBlockEE1Size MUST be zero.
        if (e.flags & 17) {
            if (read() != e.start || read() != e.end || read() != e.original)
                valid = false;
            if (e.flags & 1)
                e.subject = wide();
            if (e.flags & 16)
                e.location = wide();
            skip(read()); // ReservedBlockEE2 MUST NOT be interpreted.
        }
    }
    if (read() != 0)
        valid = false;
    if (!valid || pos != bytes.size())
        return recurrence_error();
    return w;
}
} // namespace openmailstudio::msg::eml_calendar
