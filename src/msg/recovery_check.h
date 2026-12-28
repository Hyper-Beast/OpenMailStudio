#pragma once

#include "attachment_metadata.h"
#include "openmailstudio/msg/emit.h"

namespace openmailstudio::msg {
// extract_item already bounds recursion and rejects duplicate attachment row keys.
// A missing object and a present-empty binary value can both increment
// attachments_without_payload. Check the actual representation on each message.
inline bool complete_recovery_message(const SubsetMessage& item) {
    if (!item.pc_read || !item.subnodes_complete)
        return false;
    for (const auto& a : item.attachments) {
        if (!attachment_row_matches(a))
            return false;
        const auto* method = attachment_property(a.values, 0x3705);
        const auto* data = attachment_property(a.values, 0x3701);
        if (!method || method->prop_type != 3 || !method->readable || method->absent ||
            method->bytes.size() != 4)
            return false;
        // PidTagAttachMethod, MS-PST 2.4.6.2.2. Never follow an external
        // reference. An object descriptor alone does not establish a payload.
        switch (util::ByteView(method->bytes.data(), 4).u32(0).value()) {
        case 1:
            if (!binary_attachment_read(a, data))
                return false;
            break;
        case 5:
            if (!a.object_form || !a.embedded_read || !complete_recovery_message(a.embedded))
                return false;
            break;
        case 6:
            if (!a.object_form || !a.object_data_read || !a.payload_read)
                return false;
            break;
        default:
            return false;
        }
    }
    return true;
}

inline bool complete_recovery_item(const SubsetReport& raw) {
    return raw.messages.size() == 1 && !raw.unreadable_values && !raw.named_unresolved &&
           !raw.attachments_with_unread_object && raw.object_values == raw.object_values_carried &&
           complete_recovery_message(raw.messages.front());
}
// [MS-OXCMSG] 2.2.1.2 and 2.2.1.6: mfHasAttach describes the attachment
// objects on this message. A stale source bit can hide a verified table in
// Outlook. Recompute only this derived state on the new PST's emitted values.
inline util::Status reconcile_attachments(writer::ContentMessage& message) {
    const bool attached = !message.attachment_objects.empty();
    for (auto& p : message.properties) {
        if (p.prop_id == 0x0e07 && p.prop_type == 0x0003 && !p.absent) {
            if ((p.source ? p.source->size() : p.value.size()) != 4)
                return util::make_error(util::ErrorKind::kBadField, "recovery.message_flags", 0);
            if (p.source) {
                p.value.resize(4);
                auto read = p.source->read_at(0, p.value.data(), p.value.size());
                if (!read.ok())
                    return read;
                p.source.reset();
            }
            constexpr uint8_t has_attach = 0x10;
            p.value[0] =
                static_cast<uint8_t>((p.value[0] & ~has_attach) | (attached ? has_attach : 0));
        } else if (p.prop_id == 0x0e1b && p.prop_type == 0x000b) {
            p.source.reset();
            p.absent = false;
            p.value = {static_cast<uint8_t>(attached)};
        }
    }
    for (auto& a : message.attachment_objects) {
        if (a.has_embedded) {
            auto result = reconcile_attachments(a.embedded);
            if (!result.ok())
                return result;
        }
    }
    return {};
}

inline util::Result<writer::ContentMessage> recovery_content(const SubsetMessage& item,
                                                            const EmitRegistry& registry) {
    auto emitted = build_emit_item(item, registry);
    if (!emitted.ok())
        return emitted.error();
    if (emitted.value().report.values_dropped || emitted.value().report.named_unresolved)
        return util::make_error(util::ErrorKind::kUnsupported, "recovery.property_loss", 0);
    auto content = emitted.take();
    auto reconciled = reconcile_attachments(content.message);
    if (!reconciled.ok())
        return reconciled.error();
    return std::move(content.message);
}
} // namespace openmailstudio::msg
