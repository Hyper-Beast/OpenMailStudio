#pragma once
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "openmailstudio/ltp/ltp_read.h"

namespace openmailstudio::ltp {
enum class RecoveryMode { strict, deep, deleted };
struct RecoveryOptions {
    RecoveryMode mode = RecoveryMode::strict;
    bool keep_partial = false;
};
struct RecoveryEvidence {
    enum class Reason { bit, link, index, body, unreadable, write };
    struct Review {
        uint32_t nid;
        Reason reason;
    };
    // Resolve subjects only when a page is requested. Never store message
    // text in the scan report or retain a second mailbox-sized subject list.
    std::vector<Review> review;
    uint64_t confirmed = 0, ambiguous = 0, unreadable = 0, ambiguous_pages = 0, missing_pages = 0,
             bad_blocks = 0, relocated_pages = 0, confirmed_bytes = 0;
    uint64_t scanned_blocks = 0, detached = 0, conflicts = 0, partial = 0;
    uint64_t corrected_bits = 0, repaired_attachments = 0;
    bool header_damaged = false;
    bool reconstructed = false;
    RecoveryMode mode = RecoveryMode::strict;
};
// Verified physical page locations keyed by tree type and BID. UINT64_MAX
// means multiple locations passed the checks, so neither can prove ownership.
using RecoveryPages = std::map<std::pair<uint8_t, uint64_t>, uint64_t>;
struct RecoveryCandidates {
    std::set<uint32_t> historical, uncertain, supplemented;
    RecoveryPages repair_pages;
};
// Phases are ordered. Totals count bytes, candidate pages, blocks or messages
// in the current phase; a candidate page need not belong to the reachable tree.
enum class RecoveryStep { read = 1, locate_pages, walk_pages, check_blocks, check_mail };
using RecoveryProgress = std::function<void(RecoveryStep, uint64_t, uint64_t)>;
enum class BlockVerification { all, on_access };
util::Result<LtpReadReport> scan_recovery_index(const util::FileReader&, util::ByteView,
                                                RecoveryEvidence&, RecoveryCandidates&,
                                                const std::function<bool()>&,
                                                const RecoveryProgress&);
// Separate, conservative recovery reader. Normal read_ltp never enters this path.
util::Result<LtpReadReport> recover_pst_index(const util::FileReader&, util::ByteView header,
                                              RecoveryEvidence&,
                                              const std::function<bool()>& cancel,
                                              const RecoveryProgress& progress = {},
                                              BlockVerification verify = BlockVerification::all);
} // namespace openmailstudio::ltp
