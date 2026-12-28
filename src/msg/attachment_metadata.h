#pragma once

#include <algorithm>

#include "openmailstudio/msg/subset.h"

namespace openmailstudio::msg {
inline const SubsetValue* attachment_property(const std::vector<SubsetValue>& values, uint16_t id) {
    auto it =
        std::find_if(values.begin(), values.end(), [id](const auto& v) { return v.prop_id == id; });
    return it == values.end() ? nullptr : &*it;
}

// MS-PST 2.4.6.1.3 and 2.3.4.4. The index key, physical row and local
// object must all agree before using a projection from an extracted table.
inline bool attachment_row_matches(const SubsetAttachment& a) {
    const auto* id = attachment_property(a.row_values, 0x67f2);
    return a.pc_read && a.row_id == a.subnode_nid &&
           ltp::nid_type(a.row_id) == ltp::kNidTypeAttachment && id && id->readable &&
           !id->absent && id->prop_type == 3 && id->bytes.size() == 4 &&
           util::ByteView(id->bytes.data(), 4).u32(0).value() == a.row_id;
}

struct AttachmentProjection {
    const SubsetValue* cell = nullptr;
    bool from_row = false;
};

// A present PC property, even empty, damaged or String8, owns its ID.
// Only unambiguous Unicode descriptions can be supplied by the row.
inline AttachmentProjection
attachment_projection(bool pc_has_id, const std::vector<SubsetValue>& row, uint16_t id) {
    if (id != 0x3704 && id != 0x3707 && id != 0x370e)
        return {};
    const SubsetValue* found = nullptr;
    for (const auto& cell : row) {
        if (cell.prop_id != id)
            continue;
        if (found || cell.tag != ((uint32_t{id} << 16) | 0x001f) || cell.prop_type != 0x001f ||
            !cell.readable || cell.absent || cell.byte_count() % 2)
            return {};
        found = &cell;
    }
    return {found, found && !pc_has_id};
}

inline bool binary_attachment_read(const SubsetAttachment& a, const SubsetValue* data) {
    return a.pc_read && !a.object_form && data && data->prop_type == 0x0102 &&
           (data->absent ? data->byte_count() == 0 : (data->readable && a.payload_read));
}
} // namespace openmailstudio::msg
