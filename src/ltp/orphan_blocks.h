#pragma once
#include "openmailstudio/ltp/recovery.h"
#include "openmailstudio/ndb/amap.h"

namespace openmailstudio::ltp {
// Half-open key ranges from checked parent pages whose NBT leaf was lost.
using MissingLeaves = std::map<uint64_t, uint64_t>;
util::Result<bool> allocated_extent(const util::FileReader&, ndb::FileProfile, const ndb::BbtEntry&,
                                    ndb::AMapRegion&);
// With a partial index, only fill gaps independently listed by an indexed folder.
util::Status recover_orphan_blocks(const util::FileReader&, LtpReadReport&, RecoveryEvidence&,
                                   const std::function<bool()>&, const RecoveryProgress&,
                                   const MissingLeaves&, RecoveryCandidates&);
} // namespace openmailstudio::ltp
