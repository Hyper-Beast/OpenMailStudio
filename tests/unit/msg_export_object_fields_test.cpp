#define NOMINMAX
#include <algorithm>
#include <objbase.h>
#include <wrl/client.h>

#include "openmailstudio/msg/msg_candidate.h"

#include "../../src/msg/msg_contents_revision.h"
#include "../../src/msg/msg_html_rtf.h"
#include "../../src/msg/rtf_html.h"
#include "test_support.h"

using namespace openmailstudio;
using Microsoft::WRL::ComPtr;
namespace {
using Bytes = std::vector<uint8_t>;
msg::SubsetValue value(uint32_t tag, Bytes bytes) {
    msg::SubsetValue v;
    v.tag = tag;
    v.prop_id = uint16_t(tag >> 16);
    v.prop_type = uint16_t(tag);
    v.readable = true;
    v.bytes = std::move(bytes);
    return v;
}
msg::SubsetRecipient row(uint32_t id) {
    return {
        id,
        {value(0x67f20003, {uint8_t(id), uint8_t(id >> 8), uint8_t(id >> 16), uint8_t(id >> 24)})},
        {}};
}
// Fresh anonymous compound storage for each attempt. No filesystem or MAPI provider.
util::Status emit(const msg::MessageExportView& view, ComPtr<IStorage>& root,
                  bool comparison = false, bool omit_sent_folder = false,
                  const msg::MsgAccountValues* account = nullptr) {
    root.Reset();
    ComPtr<ILockBytes> mem;
    if (FAILED(CreateILockBytesOnHGlobal(nullptr, TRUE, &mem)) ||
        FAILED(StgCreateDocfileOnILockBytes(
            mem.Get(), STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &root)))
        return util::make_error(util::ErrorKind::kIo, "fixture.storage", 0);
    std::vector<std::string> warnings, journal;
    return msg::write_msg_candidate(view, root.Get(), false, warnings,
                                    comparison ? &journal : nullptr, omit_sent_folder, account);
}
Bytes read(IStorage* root, const wchar_t* folder, const wchar_t* name) {
    ComPtr<IStorage> sub;
    ComPtr<IStream> stream;
    constexpr auto mode = STGM_READ | STGM_SHARE_EXCLUSIVE;
    if (folder && FAILED(root->OpenStorage(folder, nullptr, mode, nullptr, 0, &sub)))
        return {};
    if (FAILED((folder ? sub.Get() : root)->OpenStream(name, nullptr, mode, 0, &stream)))
        return {};
    Bytes buf(1024);
    ULONG size = 0;
    if (FAILED(stream->Read(buf.data(), static_cast<ULONG>(buf.size()), &size)) ||
        size == buf.size())
        return {};
    buf.resize(size);
    return buf;
}
} // namespace
int main() {
    msg::MessageExportView view;
    auto& m = view.raw.messages.emplace_back();
    m.values = {
        value(0x001a001f, {'I', 0, 'P', 0, 'M', 0, '.', 0, 'N', 0, 'o', 0, 't', 0, 'e', 0})};
    m.recipients = {row(0xabcde412), row(0x00000201)};
    const Bytes display{'A', 0, ';', 0, ' ', 0, 'B', 0};
    m.values.push_back(value(0x0e04001f, display));
    for (size_t i = 0; i < m.recipients.size(); ++i) {
        m.recipients[i].values.push_back(value(0x0c150003, {1, 0, 0, 0}));
        m.recipients[i].values.push_back(value(0x3001001f, {uint8_t('A' + i), 0}));
    }
    auto& a = m.attachments.emplace_back();
    a.pc_read = a.payload_read = true;
    a.values = {value(0x37050003, {1, 0, 0, 0}), value(0x37010102, {42}),
                value(0x370b0003, {19, 0, 0, 0})};
    ComPtr<IStorage> st;
    auto r = emit(view, st);
    TEST_OK(r, "nonsequential source row keys");
    if (!r.ok())
        return 1;
    constexpr auto first = L"__recip_version1.0_#00000000",
                   second = L"__recip_version1.0_#00000001";
    constexpr auto key = L"__substg1.0_0FF60102";
    TEST_CHECK(read(st.Get(), first, key) == Bytes({0xab, 0xcd, 0xe4, 0x12}));
    TEST_CHECK(read(st.Get(), second, key) == Bytes({0, 0, 2, 1}));
    auto props = read(st.Get(), L"__attach_version1.0_#00000000", L"__properties_version1.0");
    bool matched = false;
    for (size_t p = 8; p + 16 <= props.size(); p += 16) {
        const Bytes expected{3, 0, 0x0b, 0x37, 7, 0, 0, 0, 19, 0, 0, 0, 0, 0, 0, 0};
        if (std::equal(expected.begin(), expected.end(), props.begin() + p))
            matched = true;
    }
    TEST_CHECK(matched);
    auto encoding_size = [&]() -> int64_t {
        ComPtr<IStorage> att;
        ComPtr<IStream> stream;
        constexpr auto mode = STGM_READ | STGM_SHARE_EXCLUSIVE;
        if (FAILED(
                st->OpenStorage(L"__attach_version1.0_#00000000", nullptr, mode, nullptr, 0, &att)))
            return -2;
        auto hr = att->OpenStream(L"__substg1.0_37020102", nullptr, mode, 0, &stream);
        if (hr == STG_E_FILENOTFOUND)
            return -1;
        STATSTG info{};
        return SUCCEEDED(hr) && SUCCEEDED(stream->Stat(&info, STATFLAG_NONAME))
                   ? static_cast<int64_t>(info.cbSize.QuadPart)
                   : -2;
    };
    TEST_CHECK(encoding_size() == -1); // no property record: no stream
    auto& enc = a.values.emplace_back(value(0x37020102, {}));
    enc.readable = false;
    r = emit(view, st);
    TEST_CHECK(!r.ok() && r.error().field == "candidate.unreadable");
    enc.absent = true; // explicit PC record with null HNID
    r = emit(view, st);
    TEST_OK(r, "explicitly empty attachment encoding");
    TEST_CHECK(encoding_size() == 0);
    enc = value(0x37020102, {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x14, 3, 11, 1});
    TEST_OK(emit(view, st), "supplied encoding");
    TEST_CHECK(read(st.Get(), L"__attach_version1.0_#00000000", L"__substg1.0_37020102") ==
               enc.bytes);
    {
        auto sample = view;
        ComPtr<IStorage> captured;
        auto& cid = sample.raw.messages.front().attachments.front().values.emplace_back(
            value(0x3712001f, {}));
        cid.readable = false;
        TEST_CHECK(!emit(sample, captured, true).ok()); // broken reference, not a known empty value
        cid.absent = true; // source PC record exists but its HNID is zero
        auto status = emit(sample, captured, true);
        TEST_OK(status, "present empty Content-ID in Outlook representation");
        if (status.ok()) {
            auto fields =
                read(captured.Get(), L"__attach_version1.0_#00000000", L"__properties_version1.0");
            const Bytes entry{31, 0, 0x12, 0x37};
            bool found = false;
            for (size_t at = 8; at + 16 <= fields.size(); at += 16)
                if (std::equal(entry.begin(), entry.end(), fields.begin() + at))
                    found = fields[at + 8] == 2 && fields[at + 12] == 3;
            TEST_CHECK(found);
            ComPtr<IStorage> storage;
            ComPtr<IStream> stream;
            STATSTG info{};
            constexpr auto mode = STGM_READ | STGM_SHARE_EXCLUSIVE;
            TEST_CHECK(SUCCEEDED(captured->OpenStorage(L"__attach_version1.0_#00000000", nullptr,
                                                       mode, nullptr, 0, &storage)) &&
                       SUCCEEDED(storage->OpenStream(L"__substg1.0_3712001F", nullptr, mode, 0,
                                                     &stream)) &&
                       SUCCEEDED(stream->Stat(&info, STATFLAG_NONAME)) && !info.cbSize.QuadPart);
        }
        TEST_CHECK(!emit(sample, captured, false).ok());
        cid.declared_bytes = 4;
        TEST_CHECK(!emit(sample, captured, true).ok());
    }
    auto terminated = display;
    terminated.resize(terminated.size() + 2);
    TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_0E04001F") == terminated);
    // A conflict is preserved exactly; never replace a source display name from a row.
    m.recipients[0].values.back().bytes[0] = 'X';
    m.recipients[1].values.push_back(value(0x0ff60102, {99, 87}));
    TEST_OK(emit(view, st), "supplied key namespace");
    TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_0E04001F") == display);
    TEST_CHECK(read(st.Get(), first, key).empty() &&
               read(st.Get(), second, key) == Bytes({99, 87}));
    // The cached Exchange provider hides these two store-private integers even
    // when explicitly set, but the standalone file provider copies both.
    {
        auto src = view;
        auto& vals = src.raw.messages.front().values;
        Bytes xid(22, 0x51), folder(46);
        folder[20] = 1;
        std::copy_n(xid.begin(), 16, folder.begin() + 22);
        vals.push_back(value(0x0e0a0102, folder));
        src.contents_revisions.push_back(value(0x65e20102, xid));
        for (auto t : {0x661a0014u, 0x67f40014u, 0x67f50014u})
            vals.push_back(value(t, Bytes(8, 42)));
        auto has = [&](uint32_t tag) {
            auto bytes = read(st.Get(), nullptr, L"__properties_version1.0");
            for (size_t i = 32; i + 16 <= bytes.size(); i += 16) {
                uint32_t t = 0;
                std::memcpy(&t, bytes.data() + i, 4);
                if (t == tag)
                    return true;
            }
            return false;
        };
        TEST_OK(emit(src, st, true), "opaque integers on non-OST source");
        TEST_CHECK(has(0x661a0014) && has(0x67f40014));
        src.msg_source_ost = true;
        TEST_OK(emit(src, st, true), "cached Exchange object projection");
        TEST_CHECK(!has(0x661a0014) && !has(0x67f40014) && has(0x67f50014));
        auto wbytes = [](std::u16string_view text) {
            Bytes v(text.size() * 2);
            std::memcpy(v.data(), text.data(), v.size());
            return v;
        };
        const auto acct =
            u"000000A3\1/o=Example/ou=TEAM/cn=Recipients/cn=Agent\1test@example.invalid";
        src.msg_account_ids = {0x8287, 0x8193};
        for (auto tag : {0x0e28001fu, 0x0e29001fu})
            vals.push_back(value(tag, wbytes(acct)));
        vals.push_back(value(0x3ffa001f, wbytes(u"test@example.invalid")));
        for (auto tag : {0x0064001fu, 0x0c1e001fu})
            vals.push_back(value(tag, wbytes(u"EX")));
        for (auto tag : {0x0065001fu, 0x0c1f001fu})
            vals.push_back(value(tag, wbytes(u"/O=EXAMPLE/OU=TEAM/CN=RECIPIENTS/CN=AGENT")));
        vals.push_back(value(0x0e070003, {0x11, 0, 0, 0}));
        vals.push_back(value(0x00390040, Bytes(8, 6)));
        TEST_OK(emit(src, st, true), "independently corroborated Exchange send stamp");
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_8000001F") ==
                   wbytes(u"test@example.invalid"));
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_8001001F") ==
                   wbytes(u"000000A3\1/o=Example/ou=TEAM/cn=Recipients/cn=Agent"));
        TEST_CHECK(has(0x0e0a0102) && read(st.Get(), nullptr, L"__substg1.0_0E0A0102") == folder);
        auto has_attach_field = [&] {
            const auto bytes = read(st.Get(), nullptr, L"__properties_version1.0");
            for (size_t i = 32; i + 16 <= bytes.size(); i += 16) {
                uint32_t tag;
                std::memcpy(&tag, bytes.data() + i, 4);
                if (tag == 0x0e1b000b)
                    return Bytes(bytes.begin() + i + 8, bytes.begin() + i + 16);
            }
            return Bytes{};
        };
        TEST_CHECK(has_attach_field() == Bytes({1, 0, 0, 0, 0, 0, 0, 0}));
        TEST_OK(emit(src, st, true, true), "omit only the selected sent-copy folder");
        TEST_CHECK(has_attach_field() == Bytes({1, 0, 0, 0, 3, 0, 0, 0}));
        ComPtr<IStream> unexpected;
        TEST_CHECK(!has(0x0e0a0102) && st->OpenStream(L"__substg1.0_0E0A0102", nullptr,
                                                      STGM_READ | STGM_SHARE_EXCLUSIVE, 0,
                                                      &unexpected) == STG_E_FILENOTFOUND);
        TEST_CHECK(has(0x8000001f) && has(0x8001001f) && has(0x00390040) && has(0x0e070003));
        msg::MsgAccountValues bound{wbytes(u"test@example.invalid"),
                                    wbytes(u"000000A3\1/o=Example/ou=TEAM/cn=Recipients/cn=Agent")};
        TEST_OK(emit(src, st, true, false, &bound), "capture agrees with source-derived pair");
        bound[1][0] ^= 1;
        auto mismatch = emit(src, st, true, false, &bound);
        TEST_CHECK(!mismatch.ok() && mismatch.error().field == "candidate.account_conflict");
        auto draft = src;
        for (auto& v : draft.raw.messages.front().values)
            if (v.tag == 0x0e070003)
                v.bytes[0] |= 8;
        TEST_CHECK(!emit(draft, st, true, true).ok());
        TEST_CHECK(!emit(src, st, false, true).ok());
        for (auto& v : vals)
            if (v.tag == 0x0c1f001f)
                v.bytes.back() ^= 1;
        TEST_OK(emit(src, st, true), "sender directory disagrees");
        TEST_CHECK(!has(0x8000001f) && !has(0x8001001f));
        src.contents_revisions.front().bytes.front() ^= 1;
        TEST_OK(emit(src, st, true), "different replication namespace");
        TEST_CHECK(has(0x661a0014) && has(0x67f40014));
    }
    // File-provider IMessage::CopyTo on synthetic messages registers attachment
    // names in attachment order, before message names, irrespective of source IDs.
    {
        auto named = [](uint32_t tag, uint32_t lid, uint8_t marker) {
            auto v = value(tag, {marker});
            v.named = v.name_resolved = v.guid_resolved = true;
            v.guid.assign(16, 0x12);
            v.numeric_name = lid;
            return v;
        };
        auto fixture = view;
        auto& source = fixture.raw.messages.front();
        auto next = source.attachments.front();
        source.attachments.push_back(std::move(next));
        source.values.push_back(named(0x80010102, 0x8200, 0xa0));
        source.attachments[0].values.push_back(named(0x80070102, 0x8210, 0xa1));
        source.attachments[1].values.push_back(named(0x80030102, 0x8211, 0xa2));
        TEST_OK(emit(fixture, st, true), "register attachment names before message names");
        TEST_CHECK(read(st.Get(), L"__attach_version1.0_#00000000", L"__substg1.0_80000102") ==
                   Bytes({0xa1}));
        TEST_CHECK(read(st.Get(), L"__attach_version1.0_#00000001", L"__substg1.0_80010102") ==
                   Bytes({0xa2}));
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_80020102") == Bytes({0xa0}));
    }
    {
        // Variable-width PST array: offsets from the record start. One empty member
        // and a non-BMP member test identity, ordinal, lengths and terminators.
        auto fixture = view;
        auto& v = fixture.raw.messages.front().values.emplace_back(
            value(0x6001101f, {3, 0,  0, 0, 16, 0,   0, 0,    18,   0,    0,
                               0, 18, 0, 0, 0,  'A', 0, 0x3d, 0xd8, 0x00, 0xde}));
        TEST_OK(emit(fixture, st), "multi-valued Unicode from PST offsets to indexed MSG streams");
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_6001101F") ==
                   Bytes({4, 0, 0, 0, 2, 0, 0, 0, 6, 0, 0, 0}));
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_6001101F-00000000") ==
                   Bytes({'A', 0, 0, 0}));
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_6001101F-00000001") == Bytes({0, 0}));
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_6001101F-00000002") ==
                   Bytes({0x3d, 0xd8, 0, 0xde, 0, 0}));
        const auto good = v.bytes;
        for (auto [pos, byte] : {std::pair<size_t, uint8_t>{0, 255},
                                 {4, 12},
                                 {8, 17},
                                 {12, 16},
                                 {12, 30},
                                 {21, 0x40}}) {
            v.bytes = good;
            v.bytes[pos] = byte;
            TEST_CHECK(!emit(fixture, st).ok());
        }
    }
    {
        auto fixture = view;
        auto& values = fixture.raw.messages.front().values;
        Bytes guid{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
        values.push_back(value(0x60020002, {0xfe, 0xff, 0xcc, 0xab}));
        values.push_back(value(0x60030048, guid));
        TEST_OK(emit(fixture, st), "16-bit PC slot and GUID stream");
        auto entries = read(st.Get(), nullptr, L"__properties_version1.0");
        bool found = false;
        for (size_t at = 32; at + 16 <= entries.size(); at += 16) {
            uint32_t tag = 0;
            std::memcpy(&tag, entries.data() + at, 4);
            if (tag == 0x60020002)
                found = Bytes(entries.begin() + at + 8, entries.begin() + at + 16) ==
                        Bytes({0xfe, 0xff, 0, 0, 0, 0, 0, 0});
        }
        TEST_CHECK(found);
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_60030048") == guid);
        auto named = value(0x849a0048, guid);
        named.named = named.name_is_string = named.name_resolved = named.guid_resolved = true;
        named.name = u"SyntheticGuid";
        named.guid.assign(16, 0x12);
        values.push_back(named);
        for (bool comparison : {false, true}) {
            TEST_OK(emit(fixture, st, comparison), "named GUID provider representation");
            auto raw = read(st.Get(), nullptr, L"__properties_version1.0");
            Bytes entry;
            for (size_t pos = 32; pos + 16 <= raw.size(); pos += 16) {
                uint32_t tag;
                std::memcpy(&tag, raw.data() + pos, 4);
                if (tag == 0x80000048)
                    entry.assign(raw.begin() + pos + 8, raw.begin() + pos + 16);
            }
            TEST_CHECK(entry == Bytes({16, 0, 0, 0, uint8_t(comparison ? 3 : 0), 0, 0, 0}));
            TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_80000048") == guid);
        }
        values.back().bytes.pop_back();
        TEST_CHECK(!emit(fixture, st).ok());
    }
    // Outlook SaveAs on a transient HTML MailItem: the *on-disk* Unicode body
    // keeps two final paragraph breaks. Read its stream, not the OOM Body view.
    {
        auto plain_from = [&](std::string html, Bytes preview = {}, Bytes internal = {}) {
            auto fixture = view;
            auto& vals = fixture.raw.messages.front().values;
            vals.push_back(value(0x3fde0003, {0xe4, 4, 0, 0})); // 1252
            vals.push_back(value(0x10130102, Bytes(html.begin(), html.end())));
            if (!preview.empty())
                vals.push_back(value(0x3fd9001f, std::move(preview)));
            if (!internal.empty())
                vals.push_back(value(0x6619001f, std::move(internal)));
            auto status = emit(fixture, st, true);
            TEST_OK(status, "export source HTML");
            return read(st.Get(), nullptr, L"__substg1.0_1000001F");
        };
        auto blocks = std::string("<!doctype html><html><head></head><body>") +
                      "<p>A</p><hr><ol><li>X<ul><li>Y</li></ul></li><li>Z</li></ol>"
                      "<table><tr><td>L</td><td>R</td></tr></table><p>B</p></body></html>";
        std::string text = "A\r\n\r\n________________________________\r\n\r\n"
                           "1.\tX\r\n\r\n\t*\tY\r\n\r\n2.\tZ\r\n\r\nL\tR\t\r\n\r\nB\r\n\r\n";
        Bytes expected;
        for (auto c : text) {
            expected.push_back(static_cast<uint8_t>(c));
            expected.push_back(0);
        }
        TEST_CHECK(plain_from(blocks) == expected);
        const Bytes partial{'A', 0, '\r', 0, '\n', 0};
        TEST_CHECK(plain_from(blocks, partial, partial) == expected);
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_3FD9001F").empty() &&
                   read(st.Get(), nullptr, L"__substg1.0_6619001F").empty());
        // Even one differing byte or the absence of the documented preview
        // means that the internal value has no proved substitute.
        TEST_CHECK(plain_from(blocks, partial, {'B', 0}) == expected);
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_6619001F") == Bytes({'B', 0}));
        TEST_CHECK(plain_from(blocks, {}, partial) == expected);
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_6619001F") == partial);
        TEST_CHECK(plain_from(blocks, {'B', 0}, {'B', 0}) == expected);
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_6619001F") == Bytes({'B', 0}));
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_3FD9001F") == Bytes({'B', 0}));
        TEST_CHECK(plain_from(blocks, partial) == expected);
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_3FD9001F") == partial);
        TEST_CHECK(plain_from("<html><body><p hidden>secret</p></body></html>").empty());
        TEST_CHECK(
            plain_from("<html><body><p style='display:none'>secret</p></body></html>").empty());
        TEST_CHECK(plain_from("<html><body><p>broken</body></html>").empty());
    }
    {
        // A synthetic olMSGUnicode save of CP936 HTML contains plain and
        // compressed HTML-in-RTF, without a duplicate PR_HTML stream.
        auto from_html = [&](std::string html) {
            auto fixture = view;
            auto& vals = fixture.raw.messages.front().values;
            vals.push_back(value(0x3fde0003, {0xa8, 3, 0, 0}));
            vals.push_back(value(0x10130102, Bytes(html.begin(), html.end())));
            TEST_OK(emit(fixture, st, true), "CP936 body export");
        };
        from_html("<html><head></head><body><p>First</p><hr><p>Last</p></body></html>");
        TEST_CHECK(!read(st.Get(), nullptr, L"__substg1.0_10090102").empty() &&
                   read(st.Get(), nullptr, L"__substg1.0_10130102").empty());
        from_html("<html><body><p>Unsupported &unknown; entity</p></body></html>");
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_10090102").empty() &&
                   !read(st.Get(), nullptr, L"__substg1.0_10130102").empty());
    }
    {
        // Independently saved synthetic Unicode MSG: compare the compressed
        // header's payload CRC and both sizes, including escaped delimiters.
        auto fixture = view;
        auto& vals = fixture.raw.messages.front().values;
        vals.push_back(value(0x3fde0003, {0x9f, 0x4e, 0, 0})); // US-ASCII
        vals.push_back(value(0x3ffd0003, {0xe4, 4, 0, 0}));    // Windows-1252
        vals.push_back(value(0x10160003, {1, 0, 0, 0}));
        Bytes body;
        for (char c : std::string("One\t{two}\\three\r\n\r\nend")) {
            body.push_back(uint8_t(c));
            body.push_back(0);
        }
        vals.push_back(value(0x1000001f, body));
        TEST_OK(emit(fixture, st, true), "ASCII fromtext conversion");
        auto rtf = read(st.Get(), nullptr, L"__substg1.0_10090102");
        const Bytes header{0xa7, 0,   0,   0,   0x34, 1,    0,    0,
                           'L',  'Z', 'F', 'u', 0xdc, 0x80, 0xf4, 0xa0};
        TEST_CHECK(rtf.size() == 171 && std::equal(header.begin(), header.end(), rtf.begin()));
        vals.back().bytes[0] = 0x80;
        TEST_OK(emit(fixture, st, true), "non-ASCII plain body retained");
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_10090102").empty());
    }
    {
        auto wide = [](std::u16string_view s) {
            const auto* b = reinterpret_cast<const uint8_t*>(s.data());
            return Bytes(b, b + s.size() * 2);
        };
        // A message class is insufficient: the meeting must have its own
        // named identity, time interval and completely enumerated children.
        msg::MessageExportView f;
        auto& meeting = f.raw.messages.emplace_back();
        meeting.pc_read = meeting.subnodes_complete = true;
        meeting.values.push_back(value(0x001a001f, wide(u"IPM.Schedule.Meeting.Request")));
        TEST_CHECK(!emit(f, st, true).ok());
        auto add = [&](uint32_t tag, uint32_t lid, Bytes guid, Bytes data) {
            auto v = value(tag, std::move(data));
            v.named = v.name_resolved = v.guid_resolved = true;
            v.numeric_name = lid;
            v.guid = std::move(guid);
            meeting.values.push_back(std::move(v));
        };
        const Bytes appt{2, 0x20, 6, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
        Bytes goid{4, 0, 0, 0, 0x82, 0, 0xe0, 0, 0x74, 0xc5, 0xb7, 0x10, 0x1a, 0x82, 0xe0, 8};
        goid.resize(48);
        goid[36] = 8;
        add(0x80010102, 3,
            {0x90, 0xda, 0xd8, 0x6e, 0x0b, 0x45, 0x1b, 0x10, 0x98, 0xda, 0, 0xaa, 0, 0x3f, 0x13, 5},
            goid);
        add(0x80020040, 0x820d, appt, Bytes(8, 1));
        add(0x80030040, 0x820e, appt, Bytes(8, 2));
        meeting.values.push_back(value(0x0037001f, wide(u"FW: Test")));
        meeting.values.push_back(value(0x0070001f, wide(u"Test")));
        auto sole_rtf =
            msg::msg_html_rtf936("<html><head></head><body><p>Meeting</p></body></html>",
                                 "<html><head></head><body><p>Meeting</p></body></html>");
        TEST_CHECK(sole_rtf.has_value());
        meeting.values.push_back(value(0x10090102, sole_rtf.value_or(Bytes{})));
        TEST_OK(emit(f, st, true), "meeting RTF fallback writes each computed property once");
        meeting.values.pop_back();
        auto& at = meeting.attachments.emplace_back();
        at.pc_read = at.object_form = at.embedded_read = true;
        at.object_nid = 0x104;
        at.embedded_nid = at.object_nid;
        at.values = {value(0x37050003, {5, 0, 0, 0}), value(0x3701000d, {})};
        at.values.back().object_named = true;
        at.values.back().object_nid = at.object_nid;
        at.values.back().readable = false;
        at.embedded.pc_read = at.embedded.subnodes_complete = true;
        at.embedded.values = {
            value(0x001a001f, wide(u"IPM.OLE.CLASS.{00061055-0000-0000-C000-000000000046}")),
            value(0x0037001f, wide(u"FW: Test"))};
        TEST_OK(emit(f, st, true), "meeting with embedded exception");
        ComPtr<IStorage> sa, child;
        auto mode = STGM_READ | STGM_SHARE_EXCLUSIVE;
        TEST_CHECK(SUCCEEDED(
            st->OpenStorage(L"__attach_version1.0_#00000000", nullptr, mode, nullptr, 0, &sa)));
        TEST_CHECK(sa && SUCCEEDED(sa->OpenStorage(L"__substg1.0_3701000D", nullptr, mode, nullptr,
                                                   0, &child)));
        if (child) {
            auto hdr = read(child.Get(), nullptr, L"__properties_version1.0");
            TEST_CHECK(hdr.size() >= 24 && (hdr.size() - 24) % 16 == 0 &&
                       std::all_of(hdr.begin(), hdr.begin() + 24, [](auto b) { return b == 0; }));
            TEST_CHECK(read(child.Get(), nullptr, L"__substg1.0_0070001F") == wide(u"Test"));
            std::vector<uint32_t> subject_and_sync;
            for (size_t pos = 24; pos + 16 <= hdr.size(); pos += 16) {
                uint32_t tag;
                std::memcpy(&tag, hdr.data() + pos, 4);
                if (tag == 0x003d001f || tag == 0x0e1f000b || tag == 0x0e1d001f ||
                    tag == 0x0070001f)
                    subject_and_sync.push_back(tag);
            }
            TEST_CHECK(subject_and_sync ==
                       std::vector<uint32_t>({0x003d001f, 0x0e1f000b, 0x0e1d001f, 0x0070001f}));
        }
        child.Reset();
        sa.Reset();
        at.embedded_read = false;
        TEST_CHECK(!emit(f, st, true).ok());
        at.embedded_read = true;
        at.embedded.recipient_table = true;
        TEST_CHECK(!emit(f, st, true).ok());
        TEST_CHECK(!emit(f, st, false).ok());
    }
    {
        // Independently generated synthetic HTML-in-RTF: do not mix up
        // the HTML destination and the RTF reader's visible fallback.
        auto packed = msg::msg_html_rtf936("<html><head></head><body><p>Alpha</p></body></html>",
                                           "<html><head></head><body><p>Alpha</p></body></html>");
        TEST_CHECK(packed.has_value());
        if (packed) {
            const Bytes expected{'A', 0,  'l', 0,  'p', 0,  'h', 0,  'a',
                                 0,   13, 0,   10, 0,   13, 0,   10, 0};
            TEST_CHECK(msg::msg_meeting_plain(*packed) == expected);
        }
        auto editor = msg::msg_editor_html936(
            "<html><head><META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=us-ascii\">"
            "<style><!--\r\np.X {color:blue;}\r\n--></style></head><body><div><p class=X>"
            "<span lang=EN-US>Example<o:p></o:p></span></p></div></body></html>",
            20127);
        TEST_CHECK(editor && editor->text == "Example\r\n\r\n" && !editor->rtf.empty());
    }
    {
        msg::MessageExportView f;
        auto& item = f.raw.messages.emplace_back();
        item.values = {m.values.front(), value(0x0e070003, Bytes(4))};
        item.pc_read = item.subnodes_complete = true;
        f.msg_source_ost = true;
        f.msg_correlator_id = 0x92ab; // Deliberately unrelated to destination ID.
        Bytes xid(22, 5), predecessor{22};
        predecessor.insert(predecessor.end(), xid.begin(), xid.end());
        f.contents_revisions = {value(0x65e20102, xid), value(0x65e30102, predecessor)};
        auto saved = [&](bool comparison = true) {
            auto result = emit(f, st, comparison);
            TEST_OK(result, "correlator fixture");
            return result.ok() ? read(st.Get(), nullptr, L"__substg1.0_80000102") : Bytes{};
        };
        auto v4 = [](const Bytes& raw) {
            return raw.size() == 16 && (raw[7] >> 4) == 4 && (raw[8] & 0xc0) == 0x80;
        };
        auto first_value = saved(), second_value = saved();
        TEST_CHECK(v4(first_value) && v4(second_value) && first_value != second_value);
        TEST_CHECK(saved(false).empty());
        f.msg_source_ost = false;
        TEST_CHECK(saved().empty());
        f.msg_source_ost = true;
        f.msg_correlator_id = 0;
        TEST_CHECK(saved().empty());
        f.msg_correlator_id = 0x92ab;
        item.values.back().bytes[0] = 8; // Draft
        TEST_CHECK(saved().empty());
        item.values.back().bytes[0] = 1;
        auto source = value(0x92ab0102, Bytes(16, 0x25)); // Opaque, not a v4 UUID.
        source.guid.assign(msg::kMsgPsetCommon.begin(), msg::kMsgPsetCommon.end());
        source.name = msg::kMsgCorrelatorName;
        source.named = source.name_is_string = source.name_resolved = source.guid_resolved = true;
        item.values.push_back(source);
        TEST_CHECK(saved() == source.bytes && saved() == source.bytes);
        item.values.back().absent = true;
        auto broken = emit(f, st, true);
        TEST_CHECK(!broken.ok() && broken.error().field == "candidate.correlator_source");
    }
    {
        // A native HTML message with no cached plain/RTF body. Include a table
        // outside the exact paragraph encoder and characters meaningful to RTF.
        const std::string html = "<html><head><style>.x{color:red}</style></head>\r\n"
                                 "<body><table><tr><td>Visible &amp; {\\} "
                                 "\xf0\x9f\x98\x80</td></tr></table></body></html>";
        msg::MessageExportView f;
        auto& v = f.raw.messages.emplace_back().values;
        v = {m.values.front(), value(0x10130102, Bytes(html.begin(), html.end())),
             value(0x10160003, {3, 0, 0, 0}), value(0x3fde0003, {0xe9, 0xfd, 0, 0})};
        TEST_OK(emit(f, st, true), "HTML-only body");
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_10130102") == v[1].bytes);
        auto packed = read(st.Get(), nullptr, L"__substg1.0_10090102");
        TEST_CHECK(!packed.empty());
        auto unpacked = msg::decompress_rtf({packed.data(), packed.size()});
        TEST_OK(unpacked, "usable compressed RTF");
        if (unpacked.ok()) {
            std::string raw(unpacked.value().begin(), unpacked.value().end());
            auto restored = msg::original_rtf_html(raw, 1252, {});
            TEST_CHECK(restored.ok() && restored.value() == html);
            auto start = raw.find("\\htmlrtf ");
            TEST_CHECK(start != raw.npos &&
                       raw.substr(start).find("Visible & \\{\\\\\\}") != raw.npos &&
                       raw.substr(start).find("color:red") == raw.npos);
        }
        const auto plain = read(st.Get(), nullptr, L"__substg1.0_1000001F");
        const std::u16string expected = u"Visible & {\\} \U0001f600\r\n";
        const auto* first_byte = reinterpret_cast<const uint8_t*>(expected.data());
        TEST_CHECK(plain == Bytes(first_byte, first_byte + expected.size() * 2));
        auto table = read(st.Get(), nullptr, L"__properties_version1.0");
        bool synchronized = false;
        for (size_t at = 32; at + 16 <= table.size(); at += 16)
            if (util::ByteView(table.data() + at, 16).u32(0).value() == 0x0e1f000b)
                synchronized = table[at + 8] == 1;
        TEST_CHECK(synchronized);
        // Existing RTF must never be replaced, even if unreadable as RTF.
        v.push_back(value(0x10090102, {1, 2, 3, 4}));
        TEST_OK(emit(f, st, true), "preserve supplied RTF");
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_10090102") == v.back().bytes);
        v.pop_back();
        v[1].bytes = {0xff, 0xc0}; // invalid UTF-8 has no certified projection
        TEST_OK(emit(f, st, true), "keep unsupported HTML unchanged");
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_10130102") == v[1].bytes &&
                   read(st.Get(), nullptr, L"__substg1.0_10090102").empty());
    }
    {
        msg::MessageExportView f;
        f.raw.messages.emplace_back().values = {
            m.values.front(), value(0x1000001f, {'A', 0, '\r', 0, '\n', 0, 'B', 0}),
            value(0x10160003, {1, 0, 0, 0}), value(0x3fde0003, {0xe9, 0xfd, 0, 0}),
            value(0x3ffd0003, {0xe9, 0xfd, 0, 0})};
        TEST_OK(emit(f, st, true), "ASCII text stored with UTF-8 code page metadata");
        auto packed = msg::msg_plain_rtf(f.raw.messages.front().values[1].bytes);
        TEST_CHECK(packed && read(st.Get(), nullptr, L"__substg1.0_10090102") == *packed);
        f.raw.messages.front().values.back().bytes = {0xe4, 4, 0, 0}; // message CP1252
        TEST_OK(emit(f, st, true), "UTF-8 internet CP with CP1252 message metadata");
        TEST_CHECK(packed && read(st.Get(), nullptr, L"__substg1.0_10090102") == *packed);
    }
    {
        auto wide = [](std::u16string_view text) {
            const auto* p = reinterpret_cast<const uint8_t*>(text.data());
            return Bytes(p, p + text.size() * 2);
        };
        const auto smtp = wide(u"Recipient+tag@example.invalid");
        constexpr auto type_stream = L"__substg1.0_3002001F",
                       address_stream = L"__substg1.0_3003001F";
        {
            msg::MessageExportView sample;
            auto& note = sample.raw.messages.emplace_back();
            note.values = {m.values.front()};
            note.recipients = {row(1), row(2)};
            auto& direct = note.recipients.front().values;
            auto& exchange = note.recipients.back().values;
            direct.push_back(value(0x39fe001f, smtp));
            exchange.push_back(value(0x39fe001f, smtp));
            exchange.push_back(value(0x3002001f, wide(u"EX")));
            exchange.push_back(value(0x3003001f, wide(u"/o=Example/cn=User")));
            TEST_OK(emit(sample, st, true), "SMTP-only recipient and separate Exchange route");
            TEST_CHECK(read(st.Get(), first, type_stream) == wide(u"SMTP"));
            TEST_CHECK(read(st.Get(), first, address_stream) == smtp);
            TEST_CHECK(read(st.Get(), first, L"__substg1.0_39FE001F") == smtp);
            TEST_CHECK(read(st.Get(), second, type_stream) == wide(u"EX"));
            TEST_CHECK(read(st.Get(), second, address_stream) == wide(u"/o=Example/cn=User"));
            TEST_OK(emit(sample, st), "strict property copy");
            TEST_CHECK(read(st.Get(), first, type_stream).empty());
            TEST_CHECK(read(st.Get(), first, address_stream).empty());
            direct.push_back(value(0x3002001f, wide(u"SMTP")));
            exchange.pop_back();
            TEST_OK(emit(sample, st, true), "complete only a matching SMTP route");
            TEST_CHECK(read(st.Get(), first, address_stream) == smtp);
            TEST_CHECK(read(st.Get(), second, address_stream).empty());
            direct.back() = value(0x3003001f, smtp);
            exchange.back() = value(0x3003001f, wide(u"elsewhere@example.invalid"));
            TEST_OK(emit(sample, st, true), "corroborated and conflicting addresses");
            TEST_CHECK(read(st.Get(), first, type_stream) == wide(u"SMTP"));
            TEST_CHECK(read(st.Get(), second, type_stream).empty());
            direct.back() = value(0x0fff0102, {1, 2, 3, 4});
            exchange.pop_back();
            exchange.back().bytes = wide(u"broken @example.invalid");
            TEST_OK(emit(sample, st, true), "preserve EntryID and malformed SMTP source");
            for (const auto* folder : {first, second}) {
                TEST_CHECK(read(st.Get(), folder, type_stream).empty());
                TEST_CHECK(read(st.Get(), folder, address_stream).empty());
            }
        }
        for (auto cls : {u"IPM.Note.Rules.OofTemplate.Microsoft", u"REPORT.IPM.Note.NDR"}) {
            msg::MessageExportView f;
            f.raw.messages.emplace_back().values = {value(0x001a001f, wide(cls)),
                                                    value(0x1000001f, wide(u"Synthetic reply"))};
            TEST_OK(emit(f, st, true), "reply/report message class");
            TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_001A001F") == wide(cls));
            TEST_CHECK(!emit(f, st, false).ok());
        }
        auto attached = [&](msg::SubsetMessage child) {
            msg::SubsetAttachment att;
            att.pc_read = att.object_form = att.embedded_read = true;
            att.object_nid = 0x104;
            att.embedded_nid = att.object_nid;
            att.values = {value(0x37050003, {5, 0, 0, 0}), value(0x3701000d, {})};
            att.values.back().object_named = true;
            att.values.back().object_nid = att.object_nid;
            att.values.back().readable = false;
            att.embedded = std::move(child);
            return att;
        };
        msg::SubsetMessage leaf;
        leaf.pc_read = leaf.subnodes_complete = true;
        leaf.values = {m.values.front(), value(0x1000001f, wide(u"Nested leaf"))};
        msg::SubsetMessage child;
        child.pc_read = child.subnodes_complete = true;
        child.values = {m.values.front(), value(0x0037001f, wide(u"Attached message"))};
        child.recipients.push_back(row(17));
        child.recipients.front().values.push_back(value(0x39fe001f, smtp));
        msg::SubsetAttachment file;
        file.pc_read = file.payload_read = true;
        file.values = {value(0x37050003, {1, 0, 0, 0}), value(0x37010102, {42, 19, 87})};
        child.attachments = {file, attached(leaf)};
        msg::MessageExportView f;
        auto& root = f.raw.messages.emplace_back();
        root.values = {m.values.front()};
        root.attachments.push_back(attached(child));
        auto status = emit(f, st, true);
        TEST_OK(status, "embedded mail with recipients, file and another embedded mail");
        if (status.ok()) {
            ComPtr<IStorage> attachment, message, nested_attachment, nested_message;
            constexpr auto mode = STGM_READ | STGM_SHARE_EXCLUSIVE;
            TEST_CHECK(SUCCEEDED(st->OpenStorage(L"__attach_version1.0_#00000000", nullptr, mode,
                                                 nullptr, 0, &attachment)));
            TEST_CHECK(attachment &&
                       SUCCEEDED(attachment->OpenStorage(L"__substg1.0_3701000D", nullptr, mode,
                                                         nullptr, 0, &message)));
            if (message) {
                TEST_CHECK(read(message.Get(), first, type_stream) == wide(u"SMTP"));
                TEST_CHECK(read(message.Get(), first, address_stream) == smtp);
                TEST_CHECK(read(message.Get(), nullptr, L"__substg1.0_0037001F") ==
                           wide(u"Attached message"));
                TEST_CHECK(read(message.Get(), L"__attach_version1.0_#00000000",
                                L"__substg1.0_37010102") == file.values.back().bytes);
                auto child_header = read(message.Get(), nullptr, L"__properties_version1.0");
                TEST_CHECK(
                    child_header.size() >= 24 && (child_header.size() - 24) % 16 == 0 &&
                    util::ByteView(child_header.data(), child_header.size()).u32(16).value() == 1 &&
                    util::ByteView(child_header.data(), child_header.size()).u32(20).value() == 2);
                TEST_CHECK(SUCCEEDED(message->OpenStorage(L"__attach_version1.0_#00000001", nullptr,
                                                          mode, nullptr, 0, &nested_attachment)));
                TEST_CHECK(nested_attachment && SUCCEEDED(nested_attachment->OpenStorage(
                                                    L"__substg1.0_3701000D", nullptr, mode, nullptr,
                                                    0, &nested_message)));
                if (nested_message)
                    TEST_CHECK(read(nested_message.Get(), nullptr, L"__substg1.0_1000001F") ==
                               wide(u"Nested leaf"));
            }
        }
        // An attached message need not carry PR_NATIVE_BODY_INFO. Its sole
        // authoritative RTF must remain usable after Outlook saves it separately.
        auto packed_child = msg::msg_lzfu_compress("{\\rtf1\\ansi Attached body\\par}");
        TEST_CHECK(packed_child.has_value());
        child.recipients.clear();
        child.attachments.clear();
        child.values = {m.values.front(), value(0x10090102, packed_child.value_or(Bytes{}))};
        auto child_sync = [&]() {
            if (!emit(f, st, true).ok())
                return false;
            ComPtr<IStorage> a, body;
            const auto mode = STGM_READ | STGM_SHARE_EXCLUSIVE;
            if (FAILED(st->OpenStorage(L"__attach_version1.0_#00000000", nullptr, mode, nullptr, 0,
                                       &a)) ||
                FAILED(a->OpenStorage(L"__substg1.0_3701000D", nullptr, mode, nullptr, 0, &body)))
                return false;
            auto header = read(body.Get(), nullptr, L"__properties_version1.0");
            for (size_t at = 24; at + 16 <= header.size(); at += 16)
                if (util::ByteView(header.data() + at, 16).u32(0).value() == 0x0e1f000b)
                    return header[at + 8] == 1 &&
                           !read(body.Get(), nullptr, L"__substg1.0_10090102").empty();
            return false;
        };
        root.attachments = {attached(child)};
        TEST_CHECK(child_sync());
        const std::string child_html = "<html><body><p>Attached HTML</p></body></html>";
        child.values = {m.values.front(),
                        value(0x10130102, Bytes(child_html.begin(), child_html.end())),
                        value(0x3fde0003, {0xe9, 0xfd, 0, 0})};
        root.attachments = {attached(child)};
        TEST_CHECK(child_sync());
        root.attachments.front().embedded_nid ^= 1;
        TEST_CHECK(!emit(f, st, true).ok());
        root.attachments.front().embedded_nid ^= 1;
        root.attachments.front().embedded.subnodes_complete = false;
        TEST_CHECK(!emit(f, st, true).ok());
    }
    {
        // Additional declared encodings and HTML beyond the old 256 KiB
        // ceiling must retain the whole document, with no truncation.
        const std::string html = "<html><body><p>Encoding &amp; body</p></body></html>";
        for (auto cp : {20127u, 1252u, 950u, 932u, 50220u, 54936u}) {
            auto bodies = msg::msg_encapsulate_html(
                {reinterpret_cast<const uint8_t*>(html.data()), html.size()}, cp);
            TEST_CHECK(bodies.has_value());
        }
        const std::string image = "<html><body><img src=\"cid:synthetic\"></body></html>";
        auto empty = msg::msg_encapsulate_html(
            {reinterpret_cast<const uint8_t*>(image.data()), image.size()}, 65001);
        TEST_CHECK(empty && empty->plain.empty() && !empty->rtf.empty());
        const std::string big = "<html><body><p>" + std::string(300000, 'X') + "</p></body></html>";
        auto bodies = msg::msg_encapsulate_html(
            {reinterpret_cast<const uint8_t*>(big.data()), big.size()}, 65001);
        TEST_CHECK(bodies.has_value());
        if (bodies) {
            auto raw = msg::decompress_rtf({bodies->rtf.data(), bodies->rtf.size()});
            TEST_CHECK(raw.ok());
            if (raw.ok()) {
                const auto& data = raw.value();
                auto restored = msg::original_rtf_html(
                    {reinterpret_cast<const char*>(data.data()), data.size()}, 1252, {});
                TEST_CHECK(restored.ok() && restored.value() == big);
            }
        }
        const std::string rtf = "{\\rtf1\\ansi " + std::string(1100000, 'Y') + "}";
        auto packed = msg::msg_lzfu_compress(rtf);
        TEST_CHECK(packed.has_value());
        if (packed) {
            auto raw = msg::decompress_rtf({packed->data(), packed->size()});
            TEST_CHECK(raw.ok() && std::string(raw.value().begin(), raw.value().end()) == rtf);
        }
        const std::u16string unicode = u"Text \u00e9 \u4f60\u597d \U0001f600\r\n";
        const auto* ubytes = reinterpret_cast<const uint8_t*>(unicode.data());
        auto text_rtf = msg::msg_plain_rtf({ubytes, unicode.size() * 2});
        TEST_CHECK(text_rtf.has_value());
        if (text_rtf) {
            auto plain = msg::extract_body_text(msg::BodyKind::rtf,
                                                {text_rtf->data(), text_rtf->size()}, 1252);
            TEST_CHECK(plain.ok() &&
                       plain.value().text ==
                           "Text \xc3\xa9 \xe4\xbd\xa0\xe5\xa5\xbd \xf0\x9f\x98\x80\n");
        }
    }
    {
        // MS-OXMSG 2.4.2.2 counts the Unicode terminator in Size but does
        // not store it in the stream. Do not turn one source terminator
        // into a visible NUL escape in Outlook's derived RTF.
        msg::MessageExportView f;
        auto& vals = f.raw.messages.emplace_back().values;
        vals = {m.values.front(), value(0x1000001f, {'B', 0, 'o', 0, 'd', 0, 'y', 0, 0, 0})};
        TEST_OK(emit(f, st, true), "body's single implicit Unicode terminator");
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_1000001F") ==
                   Bytes({'B', 0, 'o', 0, 'd', 0, 'y', 0}));
        vals.back().bytes = {'A', 0, 0, 0, 'B', 0, 0, 0};
        TEST_OK(emit(f, st, true), "ambiguous interior body NUL remains literal");
        TEST_CHECK(read(st.Get(), nullptr, L"__substg1.0_1000001F") == vals.back().bytes);
    }
    {
        // The sole native RTF is authoritative when the OST has no plain/HTML
        // cache. A standalone provider must not replace it with an empty body.
        msg::MessageExportView f;
        auto& vals = f.raw.messages.emplace_back().values;
        auto packed = msg::msg_lzfu_compress("{\\rtf1\\ansi Native body\\par}");
        TEST_CHECK(packed.has_value());
        vals = {m.values.front(), value(0x10160003, {2, 0, 0, 0}),
                value(0x10090102, packed.value_or(Bytes{}))};
        auto synchronized = [&]() {
            if (!emit(f, st, true).ok())
                return false;
            const auto p = read(st.Get(), nullptr, L"__properties_version1.0");
            for (size_t at = 32; at + 16 <= p.size(); at += 16)
                if (util::ByteView(p.data() + at, 16).u32(0).value() == 0x0e1f000b)
                    return p[at + 8] == 1;
            return false;
        };
        TEST_CHECK(synchronized());
        auto terminated_rtf = msg::msg_lzfu_compress(std::string("{\\rtf1\\ansi Body}") + '\0');
        TEST_CHECK(terminated_rtf.has_value());
        vals.back().bytes = terminated_rtf.value_or(Bytes{});
        TEST_CHECK(synchronized());
        vals.back().bytes = packed.value_or(Bytes{});
        vals.push_back(value(0x1000001f, {'X', 0}));
        TEST_CHECK(!synchronized()); // do not assert equivalence with a second body
        vals.pop_back();
        vals.push_back(value(0x0e1f000b, {0}));
        TEST_CHECK(!synchronized()); // preserve an explicit source disagreement
        vals.pop_back();
        vals.back().bytes = {1, 2, 3, 4};
        TEST_CHECK(!synchronized()); // malformed compressed source is not certified
    }
    {
        // MS-OXMSG 2.1.2 / 2.4.2.1: fixed scalar bits belong in the entry,
        // including floating NaN payloads; never convert through a C++ double.
        msg::MessageExportView f;
        auto& vals = f.raw.messages.emplace_back().values;
        vals = {m.values.front()};
        const Bytes bits{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0xf8, 0x7f};
        vals.push_back(value(0x40000005, bits));
        auto status = emit(f, st, true);
        TEST_OK(status, "floating64 source bits");
        if (status.ok()) {
            const auto p = read(st.Get(), nullptr, L"__properties_version1.0");
            bool found = false;
            for (size_t at = 32; at + 16 <= p.size(); at += 16)
                if (util::ByteView(p.data() + at, 16).u32(0).value() == 0x40000005)
                    found = std::equal(bits.begin(), bits.end(), p.begin() + at + 8);
            TEST_CHECK(found);
        }
        vals.back().bytes.pop_back();
        TEST_CHECK(!emit(f, st, true).ok());
    }
    {
        // Explicit PC null-HNID strings retained by matched Outlook saves.
        // Broken references must still fail, and strict specification mode
        // must not inherit the file provider's zero-length string exception.
        for (auto tag : {0x0070001fu, 0x0072001fu, 0x0073001fu, 0x1039001fu, 0x1042001fu,
                         0x3703001fu, 0x3708001fu, 0x370d001fu}) {
            msg::MessageExportView f;
            auto& item = f.raw.messages.emplace_back();
            item.values = {m.values.front()};
            bool attachment = (tag >> 16) >= 0x3700;
            if (attachment) {
                auto& att = item.attachments.emplace_back();
                att.pc_read = att.payload_read = true;
                att.values = {value(0x37050003, {1, 0, 0, 0}), value(0x37010102, {42})};
            }
            auto& values = attachment ? item.attachments.front().values : item.values;
            values.push_back(value(tag, {}));
            values.back().readable = false;
            TEST_CHECK(!emit(f, st, true).ok());
            values.back().absent = true;
            TEST_OK(emit(f, st, true), "known explicit empty string");
            TEST_CHECK(!emit(f, st, false).ok());
            values.back().declared_bytes = 2;
            TEST_CHECK(!emit(f, st, true).ok());
        }
    }
    {
        // MS-OXMSG 2.2.1 permits up to 2048 recipients. A source with more
        // than the former 64-person engineering limit is not corrupt.
        msg::MessageExportView f;
        auto& item = f.raw.messages.emplace_back();
        item.values = {m.values.front()};
        for (uint32_t n = 0; n < 130; ++n)
            item.recipients.push_back(row(n));
        TEST_OK(emit(f, st, true), "130 recipients");
        // Independent objects have independent property streams. Together these
        // small rows exceed 4096 entries; verify the last one's value and identity.
        for (auto& recipient : item.recipients)
            for (uint32_t p = 0; p < 32; ++p)
                recipient.values.push_back(
                    value(0x60000003 + (p << 16), {uint8_t(recipient.row_id), uint8_t(p), 0, 0}));
        auto populated = emit(f, st, true);
        TEST_OK(populated, "populated recipient rows across multiple property streams");
        if (populated.ok()) {
            const auto bytes =
                read(st.Get(), L"__recip_version1.0_#00000081", L"__properties_version1.0");
            bool found = false;
            for (size_t i = 8; i + 16 <= bytes.size(); i += 16)
                if (bytes[i] == 3 && bytes[i + 1] == 0 && bytes[i + 2] == 0x1f &&
                    bytes[i + 3] == 0x60 && bytes[i + 8] == 129 && bytes[i + 9] == 31)
                    found = true;
            TEST_CHECK(found);
            TEST_CHECK(read(st.Get(), L"__recip_version1.0_#00000081", key) ==
                       Bytes({0, 0, 0, 129}));
        }
        item.recipients.resize(2049);
        auto status = emit(f, st, true);
        TEST_CHECK(!status.ok() && status.error().field == "candidate.object_limit");
    }
    {
        msg::MessageExportView f;
        auto& item = f.raw.messages.emplace_back();
        item.values = {m.values.front()};
        auto populated = row(1);
        for (uint32_t n = 0; n < 4096; ++n)
            populated.values.push_back(value(0x40000003u + (n << 16), {0, 1, 2, 3}));
        item.recipients = {populated};
        auto single = emit(f, st, true);
        TEST_CHECK(!single.ok() && single.error().field == "candidate.object_property_limit");
        populated.values.resize(1000);
        item.recipients.clear();
        const auto ceiling = msg::kExportMetadataBytes / msg::kSubsetValueWorkspaceBytes;
        for (uint32_t j = 0; j <= ceiling / 1000; ++j) {
            auto& recipient = item.recipients.emplace_back(populated);
            recipient.row_id = j;
            recipient.values.front() = row(j).values.front();
        }
        auto total = emit(f, st, true);
        TEST_CHECK(!total.ok() && total.error().field == "candidate.item_property_limit");
    }
    m.recipients[0].row_id ^= 1;
    r = emit(view, st);
    TEST_CHECK(!r.ok() && r.error().field == "candidate.recipient_row_identity");
    m.recipients[0] = m.recipients[1];
    r = emit(view, st);
    TEST_CHECK(!r.ok() && r.error().field == "candidate.recipient_row_identity");
    return test::finish("msg_export_object_fields_test");
}
