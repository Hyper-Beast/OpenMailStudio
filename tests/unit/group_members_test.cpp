#include "../../src/msg/group_members.h"
#include "test_support.h"

namespace s = openmailstudio::msg::structured;
using Bytes = std::vector<uint8_t>;
using openmailstudio::msg::BrowseItem;

Bytes unicode_card() {
    Bytes b{0,    0,    0, 0,    0x81, 0x2b, 0x1f, 0xa4, 0xbe, 0xa3, 0x10, 0x19,
            0x9d, 0x6e, 0, 0xdd, 1,    0xf,  0x54, 2,    0,    0,    1,    0x90};
    for (auto str : {u"合成", u"SMTP", u"test@example.invalid"}) {
        for (auto c : std::u16string_view(str)) {
            b.push_back(uint8_t(c));
            b.push_back(uint8_t(c >> 8));
        }
        b.insert(b.end(), {0, 0});
    }
    return b;
}
Bytes multi(const std::vector<Bytes>& rows) {
    Bytes b;
    auto put = [&](size_t n) {
        for (unsigned i = 0; i < 4; ++i)
            b.push_back(uint8_t(n >> (8 * i)));
    };
    put(rows.size());
    size_t offset = (rows.size() + 1) * 4;
    for (auto& row : rows) {
        put(offset);
        offset += row.size();
    }
    for (auto& row : rows)
        b.insert(b.end(), row.begin(), row.end());
    return b;
}
int main() {
    auto a = unicode_card();
    auto ok = s::one_off_member(a, 0);
    TEST_CHECK(ok && ok->name == "合成" && ok->address == "test@example.invalid");
    Bytes narrow(a.begin(), a.begin() + 24);
    narrow[23] = 0;
    narrow.insert(narrow.end(), {'J', 0xe9, 0, 'S', 'M', 'T', 'P', 0, 'j', 0});
    auto ansi = s::one_off_member(narrow, 1252);
    TEST_CHECK(ansi && ansi->name == "Jé" && !s::one_off_member(narrow, 0));
    for (size_t size = 0; size < a.size(); ++size)
        TEST_CHECK(!s::one_off_member(std::span(a).first(size), 0));
    auto other = a;
    other[5] ^= 1;
    TEST_CHECK(!s::one_off_member(other, 0));
    auto corrupt = multi({a, a});
    corrupt[8] = 3;
    TEST_CHECK(!s::member_entries(corrupt));
    auto run = [](s::Values raw) {
        BrowseItem item;
        s::group_roster(item, raw, 0);
        return item;
    };
    TEST_CHECK(!run({}).group_members.has_value());
    auto empty = run({{"members", {0x1102, multi({})}}});
    TEST_CHECK(empty.group_members && empty.group_members->empty() && !empty.structured_partial);
    auto named = run(
        {{"members", {0x1102, multi({other, other})}}, {"oneOffMembers", {0x1102, multi({a, a})}}});
    TEST_CHECK(named.group_members && named.group_members->size() == 2 &&
               !named.structured_partial);
    if (named.group_members && named.group_members->size() == 2)
        TEST_CHECK((*named.group_members)[0].name == "合成" &&
                   (*named.group_members)[1].name == "合成");
    auto mismatch =
        run({{"members", {0x1102, multi({other, a})}}, {"oneOffMembers", {0x1102, multi({a})}}});
    TEST_CHECK(mismatch.group_members && mismatch.group_members->size() == 2 &&
               mismatch.structured_partial);
    if (mismatch.group_members && mismatch.group_members->size() == 2)
        TEST_CHECK((*mismatch.group_members)[0].name.empty() &&
                   (*mismatch.group_members)[1].name == "合成");
    return openmailstudio::test::finish("group_members_test");
}
