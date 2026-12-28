#include "openmailstudio/writer/tc.h"

#include "../../src/msg/msg_contents_revision.h"
#include "test_support.h"

using namespace openmailstudio;
namespace {
struct Blocks final : ltp::BlockSource {
    std::vector<uint8_t> table;
    std::vector<uint8_t> jump;
    std::vector<uint8_t> root_jump;
    std::vector<std::vector<uint8_t>> leaves;
    util::Result<ltp::BlockBytes> block(uint64_t bid) override {
        if (bid == 10 && !root_jump.empty())
            return ltp::BlockBytes{{root_jump.data(), root_jump.size(), 2048}, true, false};
        if (bid == 6 && !jump.empty())
            return ltp::BlockBytes{{jump.data(), jump.size(), 4096}, true, false};
        if (bid >= 16 && bid % 4 == 0 && (bid - 16) / 4 < leaves.size()) {
            const auto& leaf = leaves[(bid - 16) / 4];
            return ltp::BlockBytes{{leaf.data(), leaf.size(), bid * 8192}, false, false};
        }
        if (bid != 4)
            return util::make_error(util::ErrorKind::kBadField, "fixture.bid", 0, bid);
        return ltp::BlockBytes{{table.data(), table.size(), 8192}, false, false};
    }
};
std::vector<uint8_t> u32(uint32_t v) {
    return {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
}
} // namespace
int main() {
    constexpr uint32_t parent = 0x8022, folder_table = 0x802e, item = 0x200024, other = 0x200044;
    const std::vector<uint8_t> selected(22, 0x23), neighbor(22, 0x34);
    auto tc = writer::build_tc({{0x67f20003}, {0x67f30003}, {0x65e20102}, {0x65e30102}},
                               {{other, {u32(other), u32(1), neighbor, {22, 8, 7}}},
                                {item, {u32(item), u32(2), selected, {}}}});
    TEST_OK(tc, "contents fixture");
    if (!tc.ok())
        return 1;
    Blocks blocks;
    blocks.table = tc.value().bytes();
    ltp::LtpReadReport index;
    index.profile = ndb::FileProfile::kPst;
    index.nodes.add({parent, 0, 0, 0});
    index.nodes.add({folder_table, 4, 0, parent});
    index.nodes.add({item, 8, 0, parent});
    msg::SubsetMessage m;
    m.nid = item;
    auto get = [&]() { return msg::msg_contents_revision(index, blocks, m, {}); };
    auto first = get();
    TEST_OK(first, "selected row");
    if (!first.ok() || first.value().size() != 1)
        return 1;
    const auto& ck = first.value()[0];
    TEST_CHECK(ck.tag == 0x65e20102 && ck.bytes == selected); // not the neighbor or its PCL
    {
        // Same selected row in a large folder heap. Only its own revision may
        // be returned even though opening the heap now costs >16 MiB of budget.
        auto image = tc.take();
        for (size_t i = 0; i < 800; ++i)
            if (!image.append(std::vector<uint8_t>(3000, 0xa5)).ok())
                return 1;
        blocks.leaves = image.blocks();
        const auto n = blocks.leaves.size();
        // MS-PST §2.2.2.8.3.2.1: an XBLOCK with one external BID per leaf.
        blocks.jump = {1, 1, uint8_t(n), uint8_t(n >> 8)};
        uint32_t total = 0;
        for (const auto& leaf : blocks.leaves)
            total += static_cast<uint32_t>(leaf.size());
        const auto size = u32(total);
        blocks.jump.insert(blocks.jump.end(), size.begin(), size.end());
        for (size_t i = 0; i < n; ++i) {
            const auto bid = u32(static_cast<uint32_t>(16 + 4 * i));
            blocks.jump.insert(blocks.jump.end(), bid.begin(), bid.end());
            blocks.jump.resize(blocks.jump.size() + 4);
        }
        ltp::LtpReadReport large;
        large.profile = index.profile;
        large.nodes.add({folder_table, 6, 0, parent});
        large.nodes.add({item, 8, 0, parent});
        auto revision = msg::msg_contents_revision(large, blocks, m, {});
        TEST_CHECK(revision.ok() && revision.value().size() == 1 &&
                   revision.value()[0].bytes == selected);
        // MS-PST 2.2.2.7.7.3.1: sibling slots can share a finished subtree.
        // More than 16 MiB of logical HN pages: selecting one row must not retain them all.
        blocks.root_jump = {1, 2, 8, 0};
        const auto repeated_size = u32(total * 8);
        blocks.root_jump.insert(blocks.root_jump.end(), repeated_size.begin(), repeated_size.end());
        for (unsigned j = 0; j < 8; ++j)
            blocks.root_jump.insert(blocks.root_jump.end(), {6, 0, 0, 0, 0, 0, 0, 0});
        ltp::LtpReadReport huge;
        huge.profile = index.profile;
        huge.nodes.add({folder_table, 10, 0, parent});
        huge.nodes.add({item, 8, 0, parent});
        auto single = msg::msg_contents_revision(huge, blocks, m, {});
        TEST_OK(single, "one revision in a large XXBLOCK contents heap");
        TEST_CHECK(single.ok() && single.value().size() == 1 &&
                   single.value()[0].bytes == selected);
        blocks.root_jump[4] ^= 1;
        auto broken = msg::msg_contents_revision(huge, blocks, m, {});
        TEST_CHECK(!broken.ok());
    }
    m.values.push_back(ck);
    auto equal = get();
    TEST_CHECK(equal.ok() && equal.value().empty());
    m.values.front().bytes[0] ^= 1;
    auto conflict = get();
    TEST_CHECK(!conflict.ok() && conflict.error().field == "candidate.revision_conflict");
    m.values.clear();
    m.nid = 0x200064;
    index.nodes.add({m.nid, 12, 0, parent});
    auto absent = get();
    TEST_CHECK(absent.ok() && absent.value().empty());
    index.npm_read = true;
    ltp::NamedProperty identity;
    identity.npid = 0x8df0;
    identity.name = msg::kMsgCorrelatorName;
    identity.guid.assign(msg::kMsgPsetCommon.begin(), msg::kMsgPsetCommon.end());
    identity.name_is_string = identity.name_resolved = identity.guid_resolved = true;
    index.name_id_map.entries = {identity};
    auto lookup = [&] { return msg::msg_correlator_name_id(index); };
    TEST_CHECK(lookup() == identity.npid);
    auto& entries = index.name_id_map.entries;
    entries.front().guid[0] ^= 1;
    TEST_CHECK(!lookup());
    entries.push_back(identity); // Same NPID registered twice, different property set.
    TEST_CHECK(!lookup());
    ++entries.front().npid;
    TEST_CHECK(lookup() == identity.npid);
    entries.front().guid = identity.guid; // Same identity at two NPIDs.
    TEST_CHECK(!lookup());
    entries.pop_back();
    entries.front().name_is_string = false;
    TEST_CHECK(!lookup());
    entries.front() = identity;
    index.npm.names_unresolved = 1;
    TEST_CHECK(!lookup());
    return openmailstudio::test::finish("msg_export_contents_revision_test");
}
