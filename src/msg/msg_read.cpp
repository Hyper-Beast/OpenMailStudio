#define NOMINMAX
#include <algorithm>
#include <cwchar>
#include <objbase.h>
#include <set>
#include <windows.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include "openmailstudio/msg/standalone_file.h"

#include "group_members.h"
#include "attachment_bytes.h"
#include "inline_images.h"

#include "mapped_storage.h"

namespace openmailstudio::msg {
util::Status read_eml(StandaloneFile&, std::shared_ptr<const uint8_t>, size_t, BrowseCancel);
namespace {
using Microsoft::WRL::ComPtr;
using Bytes = std::vector<uint8_t>;
constexpr DWORD rd = STGM_READ | STGM_SHARE_EXCLUSIVE,
                wr = STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE;
auto invalid(const char* k) {
    return util::make_error(util::ErrorKind::kBadField, k, 0);
}
uint32_t u32(const uint8_t* b) {
    return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
}
uint16_t u16(const uint8_t* b) {
    return uint16_t(b[0] | unsigned(b[1]) << 8);
}
std::wstring stream_name(uint32_t tag) {
    wchar_t n[32];
    swprintf_s(n, L"__substg1.0_%08X", tag);
    return n;
}
ComPtr<IStorage> storage(IStorage* s, const wchar_t* name) {
    ComPtr<IStorage> child;
    if (s)
        s->OpenStorage(name, nullptr, rd, nullptr, 0, &child);
    return child;
}
struct Reader {
    StandaloneFile& file;
    BrowseCancel cancel;
    size_t remaining = 128 * 1024 * 1024, entries = 0;
    bool stopped() const { return cancel && cancel(); }
    std::optional<Bytes> stream(IStorage* s, const wchar_t* name, size_t cap) {
        ComPtr<IStream> in;
        STATSTG st{};
        if (stopped() || !s || FAILED(s->OpenStream(name, nullptr, rd, 0, &in)) ||
            FAILED(in->Stat(&st, STATFLAG_NONAME)) || st.cbSize.QuadPart > std::min(cap, remaining))
            return {};
        Bytes out(static_cast<size_t>(st.cbSize.QuadPart));
        remaining -= out.size();
        ULONG n = 0;
        if (!out.empty() &&
            (FAILED(in->Read(out.data(), ULONG(out.size()), &n)) || n != out.size()))
            return {};
        return out;
    }
    bool list(IStorage* s, std::map<std::wstring, DWORD>& out) {
        ComPtr<IEnumSTATSTG> en;
        if (FAILED(s->EnumElements(0, nullptr, 0, &en)))
            return false;
        for (;;) {
            STATSTG st{};
            ULONG n = 0;
            auto hr = en->Next(1, &st, &n);
            if (hr == S_FALSE)
                return true;
            if (hr != S_OK || n != 1 || !st.pwcsName)
                return false;
            std::wstring name(st.pwcsName);
            CoTaskMemFree(st.pwcsName);
            if (++entries > 16384 || stopped() || !out.emplace(std::move(name), st.type).second)
                return false;
        }
    }
};
// MS-OXMSG 2.4.1-2.4.2: the property table is authoritative. Do not
// accidentally display unreferenced streams or interpret padding as a value.
struct Props {
    Reader& r;
    IStorage* s;
    std::map<uint32_t, uint64_t> props;
    unsigned cp = 0;
    uint32_t recipients = 0, attachments = 0;
    bool load(size_t header) {
        auto b = r.stream(s, L"__properties_version1.0", header + 4096 * 16);
        if (!b || b->size() < header || (b->size() - header) % 16)
            return false;
        if (header >= 24) {
            recipients = u32(b->data() + 16);
            attachments = u32(b->data() + 20);
        }
        for (size_t i = header; i < b->size(); i += 16) {
            auto p = b->data() + i;
            uint64_t value = u32(p + 8) | (uint64_t(u32(p + 12)) << 32);
            if ((u32(p + 4) & 2) && !props.emplace(u32(p), value).second)
                return false;
        }
        if (auto v = number(0x3ffd0003); v && *v)
            cp = uint32_t(*v);
        else if (!cp && header >= 24) {
            // Only use the source locale's ANSI fallback when corroborated by
            // the stored Internet CP. Never consult the viewing user's ACP.
            auto language = number(0x3ff10003), inet = number(0x3fde0003);
            DWORD ansi = 0;
            if (language && *language && inet &&
                GetLocaleInfoW(LCID(*language),
                               LOCALE_IDEFAULTANSICODEPAGE | LOCALE_RETURN_NUMBER |
                                   LOCALE_NOUSEROVERRIDE,
                               reinterpret_cast<wchar_t*>(&ansi), sizeof(ansi) / sizeof(wchar_t)) &&
                ansi && ansi == *inet) {
                cp = ansi;
                r.file.locale_encoding = std::any_of(
                    props.begin(), props.end(), [](auto& v) { return uint16_t(v.first) == 0x1e; });
            }
        }
        return true;
    }
    std::optional<uint64_t> number(uint32_t tag) const {
        auto i = props.find(tag);
        if (i == props.end())
            return {};
        return (tag & 0xffff) == 0x40 ? i->second : static_cast<uint32_t>(i->second);
    }
    std::optional<Bytes> bytes(uint32_t tag, size_t cap) {
        auto i = props.find(tag);
        if (i == props.end())
            return {};
        auto b = r.stream(s, stream_name(tag).c_str(), cap);
        auto type = uint16_t(tag);
        size_t terminator = type == 0x1f ? 2 : type == 0x1e ? 1 : 0;
        if (!b || b->size() + terminator != uint32_t(i->second)) {
            r.file.partial();
            return {};
        }
        return b;
    }
    std::string text(uint16_t id, size_t cap = kDetailHeaderBytes) {
        for (uint16_t t : {uint16_t(0x1f), uint16_t(0x1e)}) {
            uint32_t tag = uint32_t(id) << 16 | t;
            if (!props.contains(tag))
                continue;
            if (auto b = bytes(tag, cap * 2)) {
                auto value = decode_source_string(*b, id, t, cp, cap * 2);
                if (value.ok())
                    return value.take();
                r.file.partial();
            }
        }
        return {};
    }
};
using Named = std::map<std::pair<structured::Set, uint16_t>, uint16_t>;
Named names(Reader& r, IStorage* root) {
    Named n;
    auto s = storage(root, L"__nameid_version1.0");
    if (!s)
        return n;
    auto g = r.stream(s.Get(), L"__substg1.0_00020102", 512 * 1024),
         e = r.stream(s.Get(), L"__substg1.0_00030102", 32768 * 8);
    if (!e || !g || e->size() % 8 || g->size() % 16) {
        r.file.partial();
        return n;
    }
    // MS-OXMSG 2.2.3.1: full GUID + numeric LID; string names cannot match LIDs.
    for (size_t i = 0; i < e->size(); i += 8) {
        auto p = e->data() + i;
        auto key = u16(p + 4), index = u16(p + 6);
        auto guid = key >> 1;
        if ((key & 1) || guid < 3)
            continue;
        size_t off = (guid - 3) * 16;
        if (off + 16 > g->size() || index >= 0x8000) {
            r.file.partial();
            continue;
        }
        auto set = structured::property_set(Bytes(g->begin() + off, g->begin() + off + 16));
        if (set != structured::tag && u32(p) <= 0xffff &&
            !n.emplace(std::pair{set, uint16_t(u32(p))}, uint16_t(0x8000 + index)).second)
            r.file.partial();
    }
    return n;
}
// Embedded objects are storages, not literal .msg byte streams. Repackage only
// a bounded subtree, with the required root header and inherited NameID mapping.
bool copy_tree(Reader& r, IStorage* src, IStorage* dest, size_t depth, size_t& budget,
               bool embeddedRoot) {
    if (depth > 12)
        return false;
    std::map<std::wstring, DWORD> children;
    if (!r.list(src, children))
        return false;
    for (auto& [name, type] : children) {
        if (type == STGTY_STORAGE) {
            auto child = storage(src, name.c_str());
            ComPtr<IStorage> out;
            if (!child || FAILED(dest->CreateStorage(name.c_str(), wr, 0, 0, &out)) ||
                !copy_tree(r, child.Get(), out.Get(), depth + 1, budget, false))
                return false;
        } else if (type == STGTY_STREAM) {
            auto b = r.stream(src, name.c_str(), budget);
            if (!b)
                return false;
            if (embeddedRoot && name == L"__properties_version1.0") {
                if (b->size() < 24 || (b->size() - 24) % 16 || b->size() + 8 > budget)
                    return false;
                b->insert(b->begin() + 24, 8, 0);
            }
            budget -= b->size();
            ComPtr<IStream> out;
            ULONG n = 0;
            if (FAILED(dest->CreateStream(name.c_str(), wr, 0, 0, &out)) ||
                (!b->empty() &&
                 (FAILED(out->Write(b->data(), ULONG(b->size()), &n)) || n != b->size())))
                return false;
        } else
            return false;
    }
    return true;
}
std::optional<Bytes> embedded(Reader& r, IStorage* att, IStorage* root) {
    auto inner = storage(att, L"__substg1.0_3701000D");
    if (!inner)
        return {};
    Props p{r, inner.Get()};
    if (!p.load(24) || p.text(0x1a).empty())
        return {};
    ComPtr<ILockBytes> lock;
    ComPtr<IStorage> dest;
    if (FAILED(CreateILockBytesOnHGlobal(nullptr, TRUE, &lock)) ||
        FAILED(StgCreateDocfileOnILockBytes(lock.Get(), wr, 0, &dest)))
        return {};
    size_t budget = viewer_limits::embedded_storage;
    auto map = storage(root, L"__nameid_version1.0");
    if (!copy_tree(r, inner.Get(), dest.Get(), 0, budget, true))
        return {};
    if (map) {
        ComPtr<IStorage> target;
        if (FAILED(dest->CreateStorage(L"__nameid_version1.0", wr, 0, 0, &target)) ||
            !copy_tree(r, map.Get(), target.Get(), 0, budget, false))
            return {};
    }
    constexpr CLSID message{0x00020d0b, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
    if (FAILED(dest->SetClass(message)) || FAILED(dest->Commit(STGC_DEFAULT)))
        return {};
    dest.Reset();
    STATSTG stat{};
    if (FAILED(lock->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart > viewer_limits::embedded_storage)
        return {};
    Bytes bytes(static_cast<size_t>(stat.cbSize.QuadPart));
    ULONG n = 0;
    if (FAILED(lock->ReadAt({}, bytes.data(), ULONG(bytes.size()), &n)) || n != bytes.size())
        return {};
    return bytes;
}
void structured_fields(Props& p, const Named& map) {
    auto& file = p.r.file;
    auto& it = file.record;
    structured::Values raw;
    auto field = [&](const structured::Field& f) {
        uint16_t id = f.id;
        if (f.set != structured::tag) {
            auto a = map.find({f.set, f.id});
            if (a == map.end())
                return;
            id = a->second;
        }
        for (auto entry = p.props.lower_bound(uint32_t(id) << 16);
             entry != p.props.end() && entry->first >> 16 == id; ++entry) {
            uint32_t tag = entry->first;
            uint16_t type = uint16_t(tag);
            if (!structured::accepts(f.key, type)) {
                it.structured_partial = true;
                continue;
            }
            if (type == 0x1f || type == 0x1e) {
                auto s = p.text(id);
                if (s.size() > 8192)
                    it.structured_partial = true;
                else if (!s.empty())
                    it.fields.emplace_back(f.key, s);
                break;
            }
            Bytes b;
            if (type == 0x102) {
                auto v = p.bytes(tag, 2 * 1024 * 1024);
                if (!v) {
                    it.structured_partial = true;
                    continue;
                }
                b = std::move(*v);
            } else if (type == 0x40 || type == 3 || type == 0xb) {
                auto n = entry->second;
                unsigned count = type == 0x40 ? 8 : 4;
                if (type == 0xb)
                    n &= 0xffff;
                for (unsigned i = 0; i < count; ++i)
                    b.push_back(uint8_t(n >> (8 * i)));
            } else {
                it.structured_partial = true;
                continue;
            }
            raw[f.key] = {type, std::move(b)};
        }
    };
    if (it.item_kind == "contact") {
        for (auto f : structured::contacts)
            field(f);
        it.display_name = p.text(0x3001);
    } else if (it.item_kind == "group") {
        it.display_name = p.text(0x3001);
        // MS-OXMSG 2.1.4.2: a binary length/reserved pair per numbered
        // stream. Adapt the checked segments to the stage-3 roster decoder.
        for (auto& f : structured::group_fields) {
            auto e = map.find({f.set, f.id});
            if (e == map.end())
                continue;
            auto tag = uint32_t(e->second) << 16 | 0x1102;
            if (!p.props.contains(tag))
                continue;
            auto lengths = p.bytes(tag, 8192);
            if (!lengths || lengths->size() % 8) {
                it.structured_partial = true;
                continue;
            }
            size_t n = lengths->size() / 8;
            Bytes b((n + 1) * 4);
            auto put = [&](size_t pos, size_t value) {
                for (unsigned j = 0; j < 4; ++j)
                    b[pos + j] = uint8_t(value >> (8 * j));
            };
            put(0, n);
            bool ok = true;
            for (size_t i = 0; i < n; ++i) {
                wchar_t suffix[12];
                swprintf_s(suffix, L"-%08X", unsigned(i));
                auto part = p.r.stream(p.s, (stream_name(tag) + suffix).c_str(), 32768);
                if (!part || part->size() != u32(lengths->data() + 8 * i) ||
                    b.size() + part->size() > 1024 * 1024) {
                    ok = false;
                    break;
                }
                put((i + 1) * 4, b.size());
                b.insert(b.end(), part->begin(), part->end());
            }
            if (ok)
                raw[f.key] = {0x1102, std::move(b)};
            else
                it.structured_partial = true;
        }
        structured::group_roster(it, raw, p.cp);
    } else if (!it.item_kind.empty()) {
        for (auto f : structured::events)
            field(f);
        file.calendar = [v = std::move(raw)](BrowseItem& r, uint32_t day) {
            structured::calendar(r, v, day);
        };
    }
}
bool child_id(const std::wstring& n, std::wstring_view prefix) {
    return n.size() == prefix.size() + 8 && !_wcsnicmp(n.c_str(), prefix.data(), prefix.size()) &&
           n.find_first_not_of(L"0123456789ABCDEFabcdef", prefix.size()) == n.npos;
}
} // namespace
util::Status read_msg(StandaloneFile& file, std::shared_ptr<const uint8_t> input, size_t size,
                      BrowseCancel cancel) {
    // [MS-CFB] 2.1, 2.2: header and data occupy whole 512 or 4096 byte sectors.
    // Structured Storage can open a short last sector if no requested stream
    // reaches the missing bytes. Keep the readable data but flag the file.
    if (size < 32)
        return invalid("msg.storage");
    const auto shift = u16(input.get() + 30);
    const bool incomplete = (shift != 9 && shift != 12) || size % (size_t{1} << shift) != 0;
    // Use the same read-only pages as the snapshot digest. Do not instantiate OLE objects.
    auto lock = Microsoft::WRL::Make<MappedStorage>(std::move(input), size);
    ComPtr<IStorage> root;
    if (!lock || FAILED(StgOpenStorageOnILockBytes(lock.Get(), nullptr, rd, nullptr, 0, &root)))
        return invalid("msg.storage");
    Reader r{file, cancel};
    Props p{r, root.Get()};
    if (!p.load(32))
        return invalid("msg.properties");
    auto cls = p.text(0x1a);
    if (cls.empty())
        return invalid("msg.message_class");
    auto& it = file.record;
    it.item_kind = structured::kind(cls);
    it.subject = p.text(0x37);
    it.sender = p.text(0x0c1a);
    auto sender = p.text(0x5d01);
    if (sender.empty())
        sender = p.text(0x0c1f);
    if (it.sender.empty())
        it.sender = sender;
    else if (!sender.empty() && sender != it.sender)
        it.sender += " <" + sender + ">";
    it.date = p.number(0x0e060040).value_or(p.number(0x00390040).value_or(0));
    if (p.props.contains(0x1000001f) || p.props.contains(0x1000001e)) {
        it.body = p.text(0x1000, kBodyInputBytes);
        it.plain_available = !it.body.empty() || it.state == "ok";
        it.body_state = !it.plain_available ? "unavailable" : it.body.empty() ? "empty" : "plain";
    }
    auto cp = uint32_t(p.number(0x3fde0003).value_or(0));
    if (!cp)
        cp = p.cp;
    if (auto html = p.bytes(0x10130102, kBodyInputBytes)) {
        bool fallback = false;
        auto text = decode_html_source({html->data(), html->size()}, cp, false, &fallback);
        if (text.ok() && text.value().size() <= kBodyInputBytes) {
            it.html_available = true;
            file.rich = {"html", Bytes(text.value().begin(), text.value().end()), 65001, fallback};
        } else
            file.partial();
    }
    if (!it.html_available && (p.props.contains(0x1013001f) || p.props.contains(0x1013001e))) {
        auto html = p.text(0x1013, kBodyInputBytes);
        if (!html.empty() && html.size() <= kBodyInputBytes) {
            it.html_available = true;
            file.rich = {"html", Bytes(html.begin(), html.end()), 65001};
        } else if (!html.empty())
            file.partial();
    }
    if (auto compressed = p.bytes(0x10090102, kBodyInputBytes)) {
        auto raw = decompress_rtf({compressed->data(), compressed->size()}, cancel);
        if (raw.ok()) {
            it.rtf_available = true;
            if (!it.plain_available) {
                auto text = extract_raw_rtf(
                    {reinterpret_cast<const char*>(raw.value().data()), raw.value().size()}, cp,
                    cancel);
                if (text.ok()) {
                    it.body = text.value().text;
                    it.body_state = text.value().complete ? "rtf-text" : "rtf-text-partial";
                }
            }
            if (!it.html_available)
                file.rich = {"rtf", raw.take(), cp};
        } else
            file.partial();
    }
    if (!it.plain_available && it.html_available)
        it.body_state = "html-only";
    structured_fields(p, names(r, root.Get()));
    std::map<std::wstring, DWORD> dirs;
    if (!r.list(root.Get(), dirs))
        return invalid("msg.directory");
    unsigned nr = 0, na = 0;
    for (const auto& [name, kind] : dirs) {
        bool rec = child_id(name, L"__recip_version1.0_#"),
             att = child_id(name, L"__attach_version1.0_#");
        if (!rec && !att)
            continue;
        if (rec)
            ++nr;
        else
            ++na;
        if ((rec && nr > 2048) || (att && na > viewer_limits::attachments)) {
            if (rec)
                file.partial_recipients = true;
            else
                it.attachments_state = "truncated";
            continue;
        }
        auto dir = storage(root.Get(), name.c_str());
        Props child{r, dir.Get()};
        child.cp = p.cp;
        if (kind != STGTY_STORAGE || !dir || !child.load(8)) {
            file.partial();
            if (rec)
                file.partial_recipients = true;
            else
                it.attachments_state = "unavailable";
            continue;
        }
        if (rec) {
            auto role = child.number(0x0c150003);
            auto n = child.text(0x3001), addr = child.text(0x39fe);
            if (addr.empty())
                addr = child.text(0x3003);
            file.recipient({role == 1   ? "to"
                            : role == 2 ? "cc"
                            : role == 3 ? "bcc"
                                        : "other",
                            n, addr, bool(child.number(0x5ffd0003).value_or(0) & 2)});
        } else {
            auto method = uint32_t(child.number(0x37050003).value_or(0));
            auto filename = child.text(0x3707);
            if (filename.empty())
                filename = child.text(0x3704);
            if (filename.empty())
                filename = child.text(0x3001);
            auto cid = child.text(0x3712);
            bool hidden = (child.number(0x7ffe000b).value_or(0) & 1) ||
                          (child.number(0x37140003).value_or(0) & 4); // ATT_MHTML_REF
            const bool image =
                method == 1 && !cid.empty() &&
                inline_image_candidate(filename, MailQuery::folded(child.text(0x370e)),
                                       MailQuery::folded(child.text(0x3716)));
            util::SharedBytes data;
            if (method == 1 && child.props.contains(0x37010102)) {
                ComPtr<IStream> in;
                STATSTG st{};
                if (SUCCEEDED(dir->OpenStream(L"__substg1.0_37010102", nullptr, rd, 0, &in)) &&
                    SUCCEEDED(in->Stat(&st, STATFLAG_NONAME)) &&
                    st.cbSize.QuadPart == uint32_t(child.props.at(0x37010102))) {
                    data = std::make_shared<AttachmentBytes>(
                        size_t(st.cbSize.QuadPart),
                        [root, dir, in](size_t pos, uint8_t* dst, size_t n) -> util::Status {
                            LARGE_INTEGER p{};
                            p.QuadPart = pos;
                            ULONG got = 0;
                            if (FAILED(in->Seek(p, STREAM_SEEK_SET, nullptr)) ||
                                FAILED(in->Read(dst, ULONG(n), &got)) || got != n)
                                return invalid("msg.attachment_read");
                            return {};
                        });
                } else
                    file.partial();
            } else if (method == 5 && child.props.contains(0x3701000d)) {
                if (auto bytes = embedded(r, dir.Get(), root.Get()))
                    data = owned_part(std::move(*bytes));
                else
                    file.partial();
                if (data && (filename.size() < 4 ||
                             _stricmp(filename.c_str() + filename.size() - 4, ".msg")))
                    filename += ".msg";
            }
            file.attach(std::move(filename), std::move(data), std::move(cid), hidden, method,
                        image);
        }
    }
    if (nr != p.recipients)
        file.partial_recipients = true;
    if (na != p.attachments)
        it.attachments_state = "unavailable";
    if (!_stricmp(cls.c_str(), "IPM.Note.SMIME.MultipartSigned")) {
        file.security = "unverified";
        // MS-OXOSMIME: clear-signed MSG may store the complete MIME entity
        // as its one by-value attachment. Keep that original; use the MIME
        // reader for the signed content and its own CID resources.
        if (file.parts.size() == 1 && file.parts[0].payload && file.parts[0].payload->size() &&
            file.parts[0].payload->size() <= viewer_limits::embedded_storage) {
            auto orig = std::make_shared<Bytes>(size_t(file.parts[0].payload->size()));
            auto loaded = file.parts[0].payload->read_at(0, orig->data(), orig->size());
            if (!loaded.ok())
                return loaded;
            StandaloneFile mime;
            auto opened = read_eml(mime, {orig, orig->data()}, orig->size(), cancel);
            if (opened.ok() && mime.security == "unverified") {
                if (mime.record.html_available || mime.record.rtf_available) {
                    file.rich = std::move(mime.rich);
                    it.html_available = mime.record.html_available;
                    it.rtf_available = mime.record.rtf_available;
                    if (!it.plain_available && !mime.record.plain_available) {
                        it.body_state = mime.record.body_state;
                        it.body = std::move(mime.record.body);
                    }
                }
                if (!it.plain_available && mime.record.plain_available) {
                    if (file.rich.kind.empty() && mime.rich.kind == "plain")
                        file.rich = std::move(mime.rich);
                    it.body = std::move(mime.record.body);
                    it.body_state = "plain";
                    it.plain_available = true;
                }
                for (size_t i = 0; i < mime.parts.size(); ++i) {
                    auto& a = mime.record.attachments[i];
                    if (i == 0 && mime.signed_root)
                        continue;
                    auto& part = mime.parts[i];
                    file.attach(a.name, std::move(part.payload), part.cid, a.hidden, a.method,
                                part.image);
                }
                if (it.attachments_state == "ok" && mime.record.attachments_state != "ok")
                    it.attachments_state = mime.record.attachments_state;
                it.truncated |= mime.record.truncated;
                if (mime.record.state != "ok")
                    file.partial();
            }
        }
    }
    // Preserve the full body before StandaloneFile::open clips the wire preview.
    if (file.rich.kind.empty() && it.body.size() > kBrowseBodyBytes)
        file.rich = {"plain", Bytes(it.body.begin(), it.body.end()), 65001};
    if (!_stricmp(cls.c_str(), "IPM.Note.SMIME"))
        file.security = "protected";
    if (incomplete)
        file.partial();
    return r.stopped() ? util::Status(invalid("browse.canceled")) : util::Status{};
}
} // namespace openmailstudio::msg
