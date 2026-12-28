#pragma once

#include <algorithm>
#include <array>
#include <map>
#include <set>

#include "openmailstudio/ltp/ltp_read.h"
#include "openmailstudio/ltp/node_open.h"
#include "openmailstudio/ltp/node_value.h"
#include "openmailstudio/msg/message_export.h"

namespace openmailstudio::msg::eml_address {
inline std::string lower(std::string s) {
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    return s;
}
// Use only complete Unicode identity properties for cross-message resolution.
// Other encodings retain their existing explicit unsupported outcome.
inline std::string text(const std::vector<SubsetValue>& values, uint16_t id) {
    for (const auto& v : values)
        if (v.prop_id == id && v.readable && !v.absent && v.prop_type == 0x1f &&
            v.byte_count() <= kExportHeaderBytes) {
            std::vector<uint8_t> data;
            if (v.source) {
                data.resize(size_t(v.byte_count()));
                if (!v.source->read_at(0, data.data(), data.size()).ok())
                    return {};
            } else
                data = v.bytes;
            if (data.size() % 2)
                return {};
            std::string out;
            for (size_t p = 0; p < data.size(); p += 2) {
                auto c = uint16_t(data[p]) | uint16_t(data[p + 1]) << 8;
                // Exchange legacyDN/address type and SMTP addr-spec are ASCII here.
                if (!c && p + 2 == data.size())
                    break;
                if (c < 32 || c > 126)
                    return {};
                out += char(c);
            }
            return out;
        }
    return {};
}
using Key = std::pair<std::string, std::string>;
inline void targets(const SubsetMessage& message, std::set<Key>& needed) {
    auto add = [&](const std::vector<SubsetValue>& v, uint16_t smtp, uint16_t type,
                   uint16_t email) {
        auto identity = text(v, email), address_type = text(v, type);
        if (text(v, smtp).empty() && lower(address_type) == "ex" && !identity.empty())
            needed.emplace(lower(address_type), identity);
    };
    add(message.values, 0x5d02, 0x64, 0x65);
    add(message.values, 0x5d01, 0xc1e, 0xc1f);
    for (const auto& r : message.recipients)
        add(r.values, 0x39fe, 0x3002, 0x3003);
    for (const auto& a : message.attachments)
        if (a.embedded_read)
            targets(a.embedded, needed);
}
// A missing mail/calendar routing identity triggers one streaming pass over normal PCs.
// All candidates are checked for conflicting mappings. Bodies/tables are never read.
// Canonical property identities: PidTagSenderAddressType/EmailAddress/SmtpAddress,
// and PidTagSentRepresentingAddressType/EmailAddress/SmtpAddress (MS-OXPROPS).
inline util::Status resolve(ltp::LtpReadReport& index, ltp::BlockSource& blocks,
                            std::vector<uint32_t> candidates, MessageExportView& view,
                            const ExportCancel& cancel) {
    std::set<Key> needed;
    for (const auto& m : view.raw.messages)
        targets(m, needed);
    if (needed.empty())
        return {};
    auto bad = [](const char* code) {
        return util::make_error(util::ErrorKind::kUnsupported, code, 0);
    };
    if (needed.size() > 64)
        return bad("export.address_resolution_limit");
    std::sort(candidates.begin(), candidates.end());
    candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
    std::map<Key, MessageExportView::ResolvedAddress> found;
    std::set<Key> ambiguous;
    const std::set<uint16_t> wanted{0x64, 0x65, 0xc1e, 0xc1f, 0x5d01, 0x5d02};
    for (auto nid : candidates) {
        if (cancel && cancel())
            return bad("browse.canceled");
        auto ref = index.nodes.node(nid);
        if (!ref.ok())
            return ref.error();
        ndb::FailureLog failures(1);
        ltp::NodeHeap heap;
        ltp::LtpHeapCounters heaps;
        ltp::DataTreeCounters trees;
        std::map<std::string, uint64_t> errors;
        util::ByteBudget budget(4 * 1024 * 1024);
        auto opened = ltp::open_node(blocks, index.profile, nid, ref.value().bid_data, heap, heaps,
                                     trees, errors, nullptr, failures, &budget);
        if (budget.error())
            return *budget.error();
        if (opened != ltp::NodeOpen::kOk || !heap.source ||
            heap.header.b_client_sig != ltp::kClientSigPc)
            return bad("export.address_resolution_source");
        ltp::SubnodeStats subnodes;
        ltp::NodeValueSource values(*heap.source, ref.value().bid_sub, index.profile, blocks,
                                    subnodes, trees, failures);
        std::vector<SubsetValue> fields;
        std::set<uint16_t> seen;
        std::optional<util::DataError> error;
        ltp::BthStats stats;
        auto read = ltp::read_pc(
            heap.header, index.profile, *heap.source,
            [&](const ltp::PcRecord& record) {
                if (!wanted.count(record.prop_id) || record.value_absent)
                    return true;
                if (!seen.insert(record.prop_id).second) {
                    error = bad("export.address_resolution_source");
                    return false;
                }
                if (record.prop_type != 0x1f)
                    return true;
                SubsetValue field;
                field.prop_id = record.prop_id;
                field.prop_type = 0x1f;
                field.readable = true;
                auto value =
                    values.stream(record.value_hnid, [&](util::ByteView bytes) -> util::Status {
                        if (cancel && cancel())
                            return bad("browse.canceled");
                        if (bytes.size() > kExportHeaderBytes - field.bytes.size())
                            return bad("export.address_resolution_limit");
                        field.bytes.insert(field.bytes.end(), bytes.data(),
                                           bytes.data() + bytes.size());
                        return {};
                    });
                if (!value.ok()) {
                    error = value.error();
                    return false;
                }
                fields.push_back(std::move(field));
                return true;
            },
            stats, failures, [&](uint16_t id) { return wanted.count(id) != 0; });
        if (error)
            return *error;
        if (!read.ok())
            return read.error();
        if (failures.total())
            return bad("export.address_resolution_source");
        for (const auto& tags : std::array<std::array<uint16_t, 3>, 2>{
                 {{0xc1e, 0xc1f, 0x5d01}, {0x64, 0x65, 0x5d02}}}) {
            auto type = lower(text(fields, tags[0])), original = text(fields, tags[1]),
                 smtp = text(fields, tags[2]);
            Key key{type, original};
            if (!needed.count(key) || smtp.empty())
                continue;
            auto [it, inserted] = found.emplace(
                key, MessageExportView::ResolvedAddress{type, original, smtp, nid, tags[2]});
            // Source pairs explicitly bind both case variants to the identical
            // Exchange identity. Retain the first actual spelling, never invent one.
            if (!inserted && lower(it->second.smtp) != lower(smtp))
                ambiguous.insert(key);
        }
    }
    for (const auto& [key, address] : found)
        if (!ambiguous.count(key))
            view.resolved_addresses.push_back(address);
    return {};
}
} // namespace openmailstudio::msg::eml_address
