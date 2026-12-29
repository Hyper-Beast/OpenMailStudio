#pragma once
#include "openmailstudio/ltp/recovery.h"

namespace openmailstudio::ltp {
// No readable NBT records. Use only allocated blocks and corroborated table rows.
util::Status recover_orphan_blocks(const util::FileReader&, LtpReadReport&, RecoveryEvidence&,
                                   const std::function<bool()>&, const RecoveryProgress&);
} // namespace openmailstudio::ltp
