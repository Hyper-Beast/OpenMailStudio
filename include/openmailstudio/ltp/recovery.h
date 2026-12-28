#pragma once
#include <functional>

#include "openmailstudio/ltp/ltp_read.h"

namespace openmailstudio::ltp {
struct RecoveryEvidence {
    uint64_t confirmed = 0, ambiguous = 0, unreadable = 0, ambiguous_pages = 0, missing_pages = 0,
             bad_blocks = 0, relocated_pages = 0, confirmed_bytes = 0;
};
// Phases are ordered. Totals count bytes, candidate pages, blocks or messages
// in the current phase; a candidate page need not belong to the reachable tree.
enum class RecoveryStep { read = 1, locate_pages, walk_pages, check_blocks, check_mail };
using RecoveryProgress = std::function<void(RecoveryStep, uint64_t, uint64_t)>;
enum class BlockVerification { all, on_access };
// Separate, conservative recovery reader. Normal read_ltp never enters this path.
util::Result<LtpReadReport> recover_pst_index(const util::FileReader&, util::ByteView header,
                                              RecoveryEvidence&,
                                              const std::function<bool()>& cancel,
                                              const RecoveryProgress& progress = {},
                                              BlockVerification verify = BlockVerification::all);
} // namespace openmailstudio::ltp
