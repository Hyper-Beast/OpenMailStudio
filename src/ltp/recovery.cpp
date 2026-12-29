#include "openmailstudio/ltp/recovery.h"

#include <algorithm>
#include <array>
#include <set>

#include "openmailstudio/util/crc32.h"
#include "openmailstudio/util/mailbox_limits.h"
#include "openmailstudio/util/sig.h"

#include "active_index.h"

namespace openmailstudio::ltp {
using namespace ndb;
using util::ByteView;
static util::Result<LtpReadReport>
finish_recovery_index(const util::FileReader&, LtpReadReport, RecoveryEvidence&,
                      const std::function<bool()>&, const RecoveryProgress&, BlockVerification,
                      std::vector<BbtEntry>&, const std::map<uint64_t, NbtEntry>&,
                      const std::set<uint64_t>&);
util::Result<LtpReadReport> recover_pst_index(const util::FileReader& file, ByteView header,
                                              RecoveryEvidence& evidence,
                                              const std::function<bool()>& cancel,
                                              const RecoveryProgress& progress,
                                              BlockVerification verify) {
    auto error = [](const char* field, uint64_t at = 0) {
        return util::make_error(util::ErrorKind::kUnsupported, field, at);
    };
    auto decoded = decode_header(header);
    if (!decoded.ok())
        return decoded.error();
    LtpReadReport out;
    out.header = decoded.take();
    out.profile = FileProfile::kPst;
    const auto& h = out.header;
    auto valid = validate_header_refusals(h, true);
    if (!valid.ok())
        return valid.error();
    if (h.w_ver != 23 || h.w_magic_client != std::array<uint8_t, 2>{'S', 'M'})
        return error("recovery.profile");
    auto crc = verify_header_crcs(header);
    if (!crc.ok() || !crc.value().partial_ok || !crc.value().full_ok)
        return error("recovery.header_crc");
    // MS-PST 2.2.2.4, 2.2.2.7.1, 2.2.2.7.7. Only the CRC-protected ROOT and
    // reachable intermediate BTENTRY BIDs may establish ownership. Never carve
    // messages from unreferenced leaves or pick the newest-looking version.
    constexpr auto profile = FileProfile::kPst;
    constexpr size_t size = kPstPageSize, trailer = bt_trailer_offset(profile);
    const uint64_t end = std::min(file.size(), h.root.ib_file_eof);
    RecoveryPages pages;
    std::vector<uint8_t> chunk(256 * 1024);
    if (progress)
        progress(RecoveryStep::locate_pages, 0, end);
    for (uint64_t base = 0; base < end;) {
        if (cancel && cancel())
            return error("browse.canceled");
        const size_t length = static_cast<size_t>(std::min<uint64_t>(chunk.size(), end - base));
        auto io = file.read_at(base, chunk.data(), length);
        if (!io.ok())
            return io.error();
        for (size_t i = 0; i + size <= length; i += size) {
            const auto* p = chunk.data() + i;
            const auto type = p[trailer];
            if ((type != kPageTypeNBT && type != kPageTypeBBT) || p[trailer + 1] != type)
                continue;
            auto t = decode_page_trailer(ByteView(p + trailer, size - trailer, base + i + trailer),
                                         profile);
            if (!t.ok() || !t.value().bid ||
                t.value().w_sig != util::compute_sig(base + i, t.value().bid) ||
                util::crc32(ByteView(p, trailer)) != t.value().dw_crc)
                continue;
            auto [it, added] = pages.emplace(std::make_pair(type, t.value().bid), base + i);
            if (pages.size() > util::mailbox_limits::pages)
                return error("recovery.index_limit", base + i);
            if (!added)
                it->second = UINT64_MAX;
        }
        base += length;
        if (progress)
            progress(RecoveryStep::locate_pages, base, end);
    }
    std::vector<BbtEntry> blocks;
    std::map<uint64_t, NbtEntry> nodes;
    std::set<uint64_t> conflicts;
    auto walked = walk_recovery_pages(
        file, out, pages, evidence, cancel, progress,
        [&](const NbtEntry& e) -> util::Status {
            if (!nodes.emplace(e.nid, e).second)
                conflicts.insert(e.nid);
            if (nodes.size() > util::mailbox_limits::nodes)
                return error("recovery.index_limit");
            return {};
        },
        [&](const BbtEntry& e) -> util::Status {
            blocks.push_back(e);
            return {};
        });
    if (!walked.ok())
        return walked.error();
    pages.clear();
    return finish_recovery_index(file, std::move(out), evidence, cancel, progress, verify, blocks,
                                 nodes, conflicts);
}

util::Status walk_recovery_pages(const util::FileReader& file, const LtpReadReport& index,
                                 RecoveryPages& pages, RecoveryEvidence& evidence,
                                 const std::function<bool()>& cancel,
                                 const RecoveryProgress& progress,
                                 const std::function<util::Status(const NbtEntry&)>& node,
                                 const std::function<util::Status(const BbtEntry&)>& block) {
    auto error = [](const char* field, uint64_t at = 0) {
        return util::make_error(util::ErrorKind::kUnsupported, field, at);
    };
    const auto& h = index.header;
    constexpr auto profile = FileProfile::kPst;
    constexpr size_t size = kPstPageSize;
    const uint64_t end = std::min(file.size(), h.root.ib_file_eof);
    uint64_t count = 0;
    struct Ref {
        uint8_t type;
        BRef ref;
        int level;
        uint64_t lo, hi;
    };
    std::vector<Ref> todo = {{kPageTypeBBT, h.root.bbt_bref, -1, 0, UINT64_MAX},
                             {kPageTypeNBT, h.root.nbt_bref, -1, 0, UINT64_MAX}};
    size_t visited = 0;
    if (progress)
        progress(RecoveryStep::walk_pages, 0, pages.size());
    while (!todo.empty()) {
        if (cancel && cancel())
            return error("browse.canceled");
        const auto r = todo.back();
        todo.pop_back();
        const auto key = std::make_pair(r.type, r.ref.bid);
        auto it = pages.find(key);
        if (it == pages.end()) {
            ++evidence.missing_pages;
            continue;
        }
        if (it->second == UINT64_MAX) {
            ++evidence.ambiguous_pages;
            continue;
        }
        // Offsets are page-aligned. Mark a visited page in the map itself
        // instead of allocating a second tree with every page identifier.
        if (it->second & 1)
            return error("recovery.shared_page", it->second - 1);
        const auto position = it->second;
        it->second |= 1;
        if (progress && ++visited % 256 == 0)
            progress(RecoveryStep::walk_pages, visited, pages.size());
        std::array<uint8_t, size> page{};
        auto io = file.read_at(position, page.data(), page.size());
        if (!io.ok())
            return io.error();
        ByteView view(page.data(), size, position);
        auto f = decode_bt_page_footer(view, profile);
        if (!f.ok() || (r.level >= 0 && f.value().c_level != r.level) || f.value().c_level > 16 ||
            f.value().cb_ent != (f.value().c_level        ? kBtEntrySize
                                 : r.type == kPageTypeBBT ? kBbtEntrySize
                                                          : kNbtEntrySize)) {
            ++evidence.missing_pages;
            continue;
        }
        const auto& info = f.value();
        if (position != r.ref.ib)
            ++evidence.relocated_pages;
        if (todo.size() + info.c_ent > util::mailbox_limits::pages)
            return error("recovery.index_limit", position);
        if (info.c_level) {
            auto children = decode_bt_entries(view, info);
            if (!children.ok())
                return children.error();
            const auto& a = children.value();
            bool ordered = true;
            for (size_t i = 0; i < a.size(); ++i)
                if (a[i].bt_key < r.lo || a[i].bt_key >= r.hi ||
                    (i && a[i - 1].bt_key >= a[i].bt_key))
                    ordered = false;
            if (!ordered) {
                ++evidence.ambiguous_pages;
                continue;
            }
            for (size_t i = a.size(); i-- > 0;)
                todo.push_back({r.type,
                                {a[i].bid, a[i].ib},
                                info.c_level - 1,
                                a[i].bt_key,
                                i + 1 < a.size() ? a[i + 1].bt_key : r.hi});
        } else if (r.type == kPageTypeNBT) {
            auto entries = decode_nbt_entries(view, info);
            if (!entries.ok())
                return entries.error();
            for (auto& e : entries.value()) {
                if (!e.nid || e.nid > UINT32_MAX || e.nid < r.lo || e.nid >= r.hi) {
                    ++evidence.missing_pages;
                    continue;
                }
                auto status = node(e);
                if (!status.ok())
                    return status;
            }
        } else {
            auto entries = decode_bbt_entries(view, info);
            if (!entries.ok())
                return entries.error();
            for (auto e : entries.value()) {
                if (!e.bid || e.bid < r.lo || e.bid >= r.hi) {
                    ++evidence.bad_blocks;
                    continue;
                }
                if (++count > util::mailbox_limits::blocks)
                    return error("recovery.index_limit", position);
                if (e.ib > end || block_footprint(profile, e.cb) > end - e.ib)
                    e.cb = 0;
                auto status = block(e);
                if (!status.ok())
                    return status;
            }
        }
    }
    return {};
}

static util::Result<LtpReadReport>
finish_recovery_index(const util::FileReader& file, LtpReadReport out, RecoveryEvidence& evidence,
                      const std::function<bool()>& cancel, const RecoveryProgress& progress,
                      BlockVerification verify, std::vector<BbtEntry>& blocks,
                      const std::map<uint64_t, NbtEntry>& nodes,
                      const std::set<uint64_t>& conflicts) {
    const auto& h = out.header;
    constexpr auto profile = FileProfile::kPst;
    // read_block also reports integrity failures through FailureLog. Do not expose
    // such entries to preview, even in the unencoded profile.
    const bool verify_all = verify == BlockVerification::all;
    if (progress && verify_all)
        progress(RecoveryStep::check_blocks, 0, blocks.size());
    std::sort(blocks.begin(), blocks.end(), [](const auto& a, const auto& b) {
        return bid_lookup_key(a.bid) < bid_lookup_key(b.bid);
    });
    size_t kept = 0;
    for (size_t i = 0; i < blocks.size();) {
        if (verify_all && progress && i && i % 256 == 0)
            progress(RecoveryStep::check_blocks, i, blocks.size());
        if (cancel && cancel())
            return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
        const auto& entry = blocks[i++];
        const auto key = bid_lookup_key(entry.bid);
        if (i < blocks.size() && bid_lookup_key(blocks[i].bid) == key) {
            while (i < blocks.size() && bid_lookup_key(blocks[i].bid) == key)
                ++i;
            ++evidence.bad_blocks;
            continue;
        }
        if (!entry.cb || entry.ib % block_granularity(profile) ||
            block_footprint(profile, entry.cb) > block_max_size(profile)) {
            ++evidence.bad_blocks;
            continue;
        }
        if (!verify_all) {
            blocks[kept++] = entry;
            continue;
        }
        BlockReadCounters counts;
        FailureLog failures(0);
        auto block =
            read_indexed_block(file, profile, entry, h.b_crypt_method == 1, counts, failures);
        if (!block.ok() && block.error().kind == util::ErrorKind::kIo)
            return block.error();
        if (!block.ok() || failures.total()) {
            ++evidence.bad_blocks;
        } else
            blocks[kept++] = entry;
    }
    if (progress && verify_all)
        progress(RecoveryStep::check_blocks, blocks.size(), blocks.size());
    blocks.resize(kept);
    out.bbt_index = BbtIndex::from_entries(std::move(blocks), h.b_crypt_method == 1, !verify_all);
    for (auto& [nid, e] : nodes) {
        if (conflicts.contains(nid)) {
            if (nid_type(nid) == kNidTypeNormalMessage)
                ++evidence.ambiguous;
            continue;
        }
        out.nodes.add(e);
    }
    return out;
}
} // namespace openmailstudio::ltp
