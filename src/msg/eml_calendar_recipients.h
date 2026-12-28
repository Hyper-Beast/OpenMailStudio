#pragma once

#include <set>

#include "openmailstudio/msg/message_export.h"

namespace openmailstudio::msg::eml_calendar {
// MS-OXOCAL 2.2.1.25/2.2.4.10: AppointmentUnsendableRecipients.
// Persisted RecipientRowStream layout: Microsoft MFCMAPI
// feaf5df84d02466ef6c5b9e85fe6e05fbeb9e4bc, RecipientRowStream,
// PropertiesStruct, SPropValueStruct and blockPV. This is not the ROP row layout.
inline util::Result<std::vector<std::vector<SubsetValue>>> recipients(util::ByteView data) {
    size_t at = 0, properties = 0;
    const auto error = [&] {
        return util::make_error(util::ErrorKind::kUnsupported,
                                "eml_export.calendar_recipient_stream", at);
    };
    if (data.size() > 1024 * 1024)
        return error();
    const auto read = [&](size_t size, uint32_t& value) {
        if (size > data.size() - at)
            return false;
        value = 0;
        for (size_t i = 0; i < size; ++i)
            value |= uint32_t(data.data()[at++]) << (8 * i);
        return true;
    };
    uint32_t version = 0, count = 0;
    if (!read(4, version) || version != 1 || !read(4, count) || count > 2048)
        return error();
    std::vector<std::vector<SubsetValue>> rows;
    for (uint32_t row = 0; row < count; ++row) {
        uint32_t n = 0, reserved = 0;
        if (!read(4, n) || n > 2048 || !read(4, reserved) || reserved || n > 65536 - properties)
            return error();
        properties += n;
        std::vector<SubsetValue> values;
        std::set<uint16_t> ids;
        for (uint32_t property = 0; property < n; ++property) {
            uint32_t tag = 0, size = 0;
            if (!read(4, tag) || !ids.insert(uint16_t(tag >> 16)).second)
                return error();
            const auto type = uint16_t(tag);
            switch (type) {
            case 3:
            case 0xa:
                size = 4;
                break;
            case 0xb:
                size = 2;
                break;
            case 0x40:
                size = 8;
                break;
            case 0x1e:
            case 0x1f:
            case 0x102:
                if (!read(2, size))
                    return error();
                break;
            default:
                return error();
            }
            if (size > data.size() - at || (type == 0x1f && size % 2))
                return error();
            SubsetValue value;
            value.tag = tag;
            value.prop_id = uint16_t(tag >> 16);
            value.prop_type = type;
            value.readable = true;
            value.absent = type == 0xa;
            value.bytes.assign(data.data() + at, data.data() + at + size);
            at += size;
            values.push_back(std::move(value));
        }
        rows.push_back(std::move(values));
    }
    if (at != data.size())
        return error();
    return rows;
}
} // namespace openmailstudio::msg::eml_calendar
