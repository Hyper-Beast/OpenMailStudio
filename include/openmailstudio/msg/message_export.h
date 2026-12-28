#pragma once

#include <array>
#include <functional>

#include "openmailstudio/msg/subset.h"

namespace openmailstudio::msg {
// Independent of preview ceilings. One serialized item at a time, on the reader thread.
inline constexpr uint64_t kExportMetadataBytes = 64ull * 1024 * 1024;
inline constexpr uint64_t kExportContentBytes = 1024ull * 1024 * 1024;
inline constexpr size_t kExportTextBytes = 32 * 1024 * 1024;
inline constexpr size_t kExportHeaderBytes = 128 * 1024;
using ExportCancel = std::function<bool()>;

// Owns every raw value (including unreadable/absent/type/named identities), row and object.
// Spool ranges remain alive through SharedBytes; no conversion identity rewriting is applied.
struct MessageExportView {
    SubsetReport raw;
    // Verified values from the selected message's contents row, not its PC.
    // Populated only for the experimental MSG export.
    std::vector<SubsetValue> contents_revisions;
    bool msg_source_ost = false; // Verified SO header; only set on the MSG path.
    // Registered PSETID_Common account name/stamp identifiers; no account values.
    std::array<uint16_t, 2> msg_account_ids{};
    uint16_t msg_correlator_id = 0; // Unique source registration, not an MSG-local ID or value.
    struct ResolvedAddress {
        std::string type, original, smtp;
        uint32_t source_nid = 0;
        uint16_t source_property = 0;
    };
    // Separate, explicit identity/SMTP pairs from this same locked snapshot.
    // Never edits the selected message's raw properties or guesses an address.
    std::vector<ResolvedAddress> resolved_addresses;
    // Optional cross-message lookup could not inspect every candidate. No partial
    // mappings are accepted; the selected item's own content remains authoritative.
    bool address_resolution_incomplete = false;
    uint64_t logical_bytes = 0; // Sum of admitted values, including recipients and embedded items.
    bool embedded_export = false; // Reconstruct the same attachment without introducing wall-clock differences.
};
util::Result<MessageExportView> read_export_view(ltp::LtpReadReport& index,
                                                 ltp::BlockSource& blocks, uint32_t nid,
                                                 util::ValueSpool& spool, ExportCancel cancel = {});
// Reconstructed RFC 5322/MIME, never original transport bytes or preview text.
// All admission/representation checks precede the first output byte.
util::Status serialize_eml(const MessageExportView& view, const util::ByteConsumer& output,
                           ExportCancel cancel = {}, std::vector<std::string>* notices = nullptr);
} // namespace openmailstudio::msg
