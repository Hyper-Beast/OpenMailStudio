#pragma once
#include <map>
#include <optional>
#include <vector>

#include "openmailstudio/ltp/node_open.h"
#include "openmailstudio/ltp/recovery.h"

namespace openmailstudio::ltp {
// An inference is scoped to one stable deep-recovery session. Source data and
// the CRC-checked block index are never changed.
struct Correction {
    uint64_t bid, offset;
    std::vector<uint8_t> bytes;
    bool single_bit = false;
    // Only a reconstructed directory needs a full block after validation.
    uint16_t at = UINT16_MAX, length = 0;
    uint8_t replacement = 0;
    uint32_t checksum = 0;
    void compact();
};
using Corrections = std::map<uint64_t, Correction>;
class RecoveryBlocks final : public FileBlockSource {
  public:
    RecoveryBlocks(const util::FileReader& file, const LtpReadReport& index,
                   ndb::BlockReadCounters& counters, ndb::FailureLog& failures,
                   const Corrections& corrections)
        : RecoveryBlocks(file, index.profile, index.bbt_index, counters, failures, corrections) {}
    RecoveryBlocks(const util::FileReader& file, ndb::FileProfile profile, const ndb::BbtIndex& index,
                   ndb::BlockReadCounters& counters, ndb::FailureLog& failures,
                   const Corrections& corrections)
        : FileBlockSource(file, profile, index, counters, failures), input_(file),
          corrections_(corrections) {}
    util::Result<BlockBytes> block(uint64_t bid) override;
    // open_node classifies read failures as unreadable. Preserve the original
    // disk error for recovery callers that must distinguish it from bad data.
    const std::optional<util::DataError>& io_error() const { return io_error_; }

  private:
    const util::FileReader& input_;
    const Corrections& corrections_;
    std::vector<uint8_t> scratch_;
    std::optional<util::DataError> io_error_;
};

// Built lazily on the first incomplete, listed message. Reuse the scanned
// index and keep separate BBT entries only for blocks absent from that scan.
class RepairIndex {
  public:
    util::Result<std::optional<Correction>> propose(const util::FileReader&, RecoveryPages&,
                                                    const LtpReadReport&, uint32_t nid,
                                                    const std::function<bool()>&);
    const ndb::BbtEntry* exclusive(uint64_t bid, bool orphan = false) const;

  private:
    util::Status prepare(const util::FileReader&, RecoveryPages, const LtpReadReport&,
                         const std::function<bool()>&);
    bool attempted_ = false, ready_ = false;
    const ndb::BbtIndex* scanned_ = nullptr;
    ndb::BbtIndex missing_;
    std::vector<bool> exclusive_;
    uint64_t orphan_data_ = 0, orphan_sub_ = 0;
};
} // namespace openmailstudio::ltp
