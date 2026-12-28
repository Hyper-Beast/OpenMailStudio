#pragma once
#include "source_text.h"
#include "structured_item.h"

namespace openmailstudio::msg::structured {
// MS-PST 2.3.3.4.2: MV variable-sized values. Validate the entire offset table
// before exposing even the first slot; a broken table cannot establish member identities.
using Entries = std::vector<std::span<const uint8_t>>;
inline std::optional<Entries> member_entries(std::span<const uint8_t> data) {
    util::ByteView b(data.data(), data.size());
    auto n = b.u32(0);
    if (!n.ok() || n.value() > 1024)
        return {};
    const size_t head = 4 + 4 * n.value();
    if (head > b.size() || (!n.value() && b.size() != head))
        return {};
    Entries rows;
    for (size_t i = 0; i < n.value(); ++i) {
        size_t a = b.u32(4 + 4 * i).value(),
               z = i + 1 < n.value() ? b.u32(8 + 4 * i).value() : b.size();
        if ((!i && a != head) || a < head || a > z || z > b.size())
            return {};
        rows.push_back(data.subspan(a, z - a));
    }
    return rows;
}

// MS-OXCDATA 2.2.5.1: one-off provider, version zero, then three terminated
// strings. The Unicode bit is in the second byte of the two flag octets.
inline std::optional<BrowseItem::GroupMember> one_off_member(std::span<const uint8_t> data,
                                                             uint32_t cp) {
    constexpr std::array<uint8_t, 22> prefix = {0,    0,    0,    0,    0x81, 0x2b, 0x1f, 0xa4,
                                                0xbe, 0xa3, 0x10, 0x19, 0x9d, 0x6e, 0,    0xdd,
                                                1,    0x0f, 0x54, 2,    0,    0};
    if (data.size() < 24 || !std::equal(prefix.begin(), prefix.end(), data.begin()))
        return {};
    const bool wide = (data[23] & 0x80) != 0;
    size_t p = 24, step = wide ? 2 : 1;
    BrowseItem::GroupMember out;
    for (auto* field : {&out.name, &out.address_type, &out.address}) {
        auto start = p;
        while (p + step <= data.size() && (data[p] || (wide && data[p + 1])))
            p += step;
        if (p + step > data.size() || p - start > 8192)
            return {};
        auto bytes = data.subspan(start, p - start);
        if (!wide && !cp &&
            std::any_of(bytes.begin(), bytes.end(), [](auto c) { return c >= 128; }))
            return {};
        auto s = decode_source_bytes(bytes, wide ? 1200 : cp);
        if (!s.ok() || s.value().size() > 8192)
            return {};
        *field = s.take();
        p += step;
    }
    if (p != data.size() || (out.name.empty() && out.address.empty()))
        return {};
    return out;
}

inline void group_roster(BrowseItem& item, const Values& raw, uint32_t cp) {
    auto read = [&](const char* key) -> std::optional<Entries> {
        auto it = raw.find(key);
        if (it == raw.end())
            return {};
        auto v = member_entries(it->second.bytes);
        if (!v)
            item.structured_partial = true;
        return v;
    };
    auto ids = read("members"), cards = read("oneOffMembers");
    if (!ids && !cards)
        return;
    // MS-OXOCNTC: correspondence is positional, not a name or address join.
    // Never associate an unsynchronized cached card with another member.
    if (ids && cards && ids->size() != cards->size()) {
        cards.reset();
        item.structured_partial = true;
    }
    const size_t count = ids ? ids->size() : cards->size();
    auto& rows = item.group_members.emplace();
    rows.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        auto m = cards ? one_off_member((*cards)[i], cp) : std::nullopt;
        if (!m && ids)
            m = one_off_member((*ids)[i], cp);
        if (m)
            rows.push_back(std::move(*m));
        else {
            rows.emplace_back();
            item.structured_partial = true;
        }
    }
}
} // namespace openmailstudio::msg::structured
