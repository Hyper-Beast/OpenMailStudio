#pragma once
#include "openmailstudio/ltp/recovery.h"

namespace openmailstudio::ltp {
// Visit reachable leaves in ascending key order. Only pages with verified
// signatures and CRCs may be supplied. This consumes the page directory.
util::Status walk_recovery_pages(const util::FileReader&, const LtpReadReport&, RecoveryPages&,
                                 RecoveryEvidence&, const std::function<bool()>& cancel,
                                 const RecoveryProgress&,
                                 const std::function<util::Status(const ndb::NbtEntry&)>& node,
                                 const std::function<util::Status(const ndb::BbtEntry&)>& block);
} // namespace openmailstudio::ltp
