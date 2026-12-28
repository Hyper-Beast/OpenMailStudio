#pragma once
#include "openmailstudio/archive.h"
#include "openmailstudio/msg/outcome.h"

namespace openmailstudio::archive {
struct Origin {
    size_t source;
    uint32_t nid, parent;
};
struct Projection {
    const Plan& plan;
    size_t index;
    const Access& access;
    const Check& check;
    uint64_t* measured;
    msg::MailboxManifest manifest;
    std::map<uint32_t, Origin> origins;
    std::map<uint32_t, std::u16string> labels;
    std::vector<std::map<uint32_t, uint32_t>> folders;
    std::vector<std::map<uint32_t, uint32_t>> items;
    util::Sha256Digest digest{};
    util::Status build();
    util::Status visit(
        size_t i,
        const std::function<util::Status(const ltp::LtpReadReport&, ltp::BlockSource&)>& fn) const;
    util::Status report(util::RandomAccessFile&, const msg::OutcomeLedger&) const;
};
} // namespace openmailstudio::archive
