#include "msg_candidate_internal.h"
#include "msg_contents_revision.h"
#include "msg_html_plain.h"
#include "msg_html_rtf.h"

namespace openmailstudio::msg::candidate_detail {
const SubsetValue* prop(const Values& vs, uint16_t id) {
    for (const auto& v : vs)
        if (v.prop_id == id)
            return &v;
    return nullptr;
}
bool class_is(const SubsetValue& cls, std::u16string_view value, bool allow_terminator) {
    const auto bytes = value.size() * sizeof(char16_t);
    if (cls.byte_count() != bytes &&
        !(allow_terminator && cls.byte_count() == bytes + sizeof(char16_t)))
        return false;
    Bytes raw(static_cast<size_t>(cls.byte_count()));
    get(cls, 0, raw.data(), raw.size());
    return std::memcmp(raw.data(), value.data(), bytes) == 0 &&
           (raw.size() == bytes || (raw[bytes] == 0 && raw[bytes + 1] == 0));
}
// MS-OXOCAL: preserve the actual global object ID and appointment interval
// for these meeting message classes. A matching class string alone is insufficient.
bool meeting_source(const SubsetMessage& m) {
    constexpr std::array<uint8_t, 16> meeting{0x90, 0xda, 0xd8, 0x6e, 0x0b, 0x45, 0x1b, 0x10,
                                              0x98, 0xda, 0x00, 0xaa, 0x00, 0x3f, 0x13, 0x05};
    auto appointment = kMsgPsetCommon;
    appointment[0] = 2;
    auto has = [&](const auto& guid, uint32_t lid, uint16_t type, size_t min) {
        return std::any_of(m.values.begin(), m.values.end(), [&](const auto& v) {
            const bool match = v.named && v.guid_resolved && v.name_resolved && !v.name_is_string &&
                               v.numeric_name == lid && v.prop_type == type && v.readable &&
                               !v.absent && v.byte_count() >= min &&
                               std::equal(v.guid.begin(), v.guid.end(), guid.begin(), guid.end());
            if (!match || type != 0x102)
                return match && v.byte_count() == min;
            // MS-OXOCAL 2.2.1.27: fixed GOID signature, then the byte count
            // of the application data at offset 36. Preserve the full value.
            constexpr std::array<uint8_t, 16> sig{4,    0,    0,    0,    0x82, 0,    0xe0, 0,
                                                  0x74, 0xc5, 0xb7, 0x10, 0x1a, 0x82, 0xe0, 8};
            std::array<uint8_t, 40> header;
            get(v, 0, header.data(), header.size());
            uint32_t size;
            std::memcpy(&size, header.data() + 36, sizeof(size));
            return std::equal(sig.begin(), sig.end(), header.begin()) &&
                   size == v.byte_count() - 40;
        });
    };
    return m.pc_read && m.subnodes_complete && (!m.recipient_table || m.recipient_table_read) &&
           (!m.attachment_table || m.attachment_table_read) && has(meeting, 3, 0x102, 40) &&
           has(appointment, 0x820d, 64, 8) && has(appointment, 0x820e, 64, 8);
}
SubsetValue generated(uint32_t tag, Bytes data) {
    SubsetValue v;
    v.prop_id = uint16_t(tag >> 16);
    v.prop_type = uint16_t(tag);
    v.tag = tag;
    v.readable = true;
    v.bytes = std::move(data);
    return v;
}
SubsetValue number(uint32_t tag, uint32_t val) {
    Bytes b;
    add32(b, val);
    return generated(tag, std::move(b));
}
uint32_t integer(const SubsetValue& v) {
    if (!v.readable || v.absent || v.prop_type != 3 || v.byte_count() != 4)
        reject("candidate.integer", v.tag);
    std::array<uint8_t, 4> b{};
    get(v, 0, b.data(), 4);
    return b[0] | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
}
// [MS-OXCMSG] 2.2.1.38 and 2.2.2.6: row/attachment numbers are local to this
// table or message. Keep supplied numbers and never collide with a later source ID.
void subject_fields(const Values& vs, Values& out, bool outlook) {
    const auto* v = prop(vs, 0x0037);
    if (!v || v->tag != 0x0037001f || !v->readable || v->absent || prop(vs, 0x003d) ||
        !v->byte_count() || v->byte_count() % 2 || v->byte_count() > 128 * 1024)
        return;
    Bytes s(size_t(v->byte_count()));
    get(*v, 0, s.data(), s.size());
    size_t start = 0, cut = 0;
    if (s[0] == 1 && !s[1]) {
        if (s.size() < 4)
            reject("candidate.subject_prefix", v->tag);
        size_t chars = unsigned(s[2]) + (unsigned(s[3]) << 8);
        if (!chars || chars - 1 > (s.size() - 4) / 2)
            reject("candidate.subject_prefix", v->tag);
        start = 4;
        cut = start + 2 * (chars - 1);
    } else {
        for (size_t i = 0; i < s.size(); i += 2)
            if (s[i] == ':' && !s[i + 1])
                return;
    }
    if (cut > start || (outlook && start == 4 && cut == start))
        out.push_back(generated(0x003d001f, Bytes(s.begin() + start, s.begin() + cut)));
    if (!prop(vs, 0x0e1d) && cut < s.size())
        out.push_back(generated(0x0e1d001f, Bytes(s.begin() + cut, s.end())));
}
// A conversation topic by itself need not equal the normalized subject. For
// a meeting only use it if it also exactly partitions this subject, with
// the existing prefix delimiter (or the complete strings are identical).
void meeting_subject(const Values& vs, const SubsetValue* topic, Values& fields) {
    auto subject = prop(vs, 0x0037);
    if (!subject || !topic || topic->prop_type != 31 || subject->prop_type != 31 ||
        !subject->readable || subject->absent || !topic->readable || topic->absent ||
        !topic->byte_count() || topic->byte_count() > subject->byte_count() ||
        subject->byte_count() > 128 * 1024 || (topic->byte_count() | subject->byte_count()) % 2 ||
        prop(vs, 0x003d) || prop(vs, 0x0e1d) || prop(fields, 0x003d))
        return;
    Bytes a(static_cast<size_t>(subject->byte_count())),
        b(static_cast<size_t>(topic->byte_count()));
    get(*subject, 0, a.data(), a.size());
    get(*topic, 0, b.data(), b.size());
    size_t n = a.size() - b.size();
    if ((n && (n < 6 || n > 32 || a[n - 4] != ':' || a[n - 3] || a[n - 2] != ' ' || a[n - 1])) ||
        (a[0] == 1 && !a[1]) || !std::equal(b.begin(), b.end(), a.begin() + n))
        return;
    fields.push_back(generated(0x003d001f, Bytes(a.begin(), a.begin() + n)));
    if (!prop(fields, 0x0e1d))
        fields.push_back(generated(0x0e1d001f, b));
    if (!prop(vs, 0x0070))
        fields.push_back(generated(0x0070001f, std::move(b)));
}
void snapshot_access(const Values& source, Values& extra) {
    // PR_ACCESS / PR_ACCESS_LEVEL describe operations available on the object, not an ACL.
    // The offline snapshot exposes only read access. Actual permissions on opening the
    // published file belong to the filesystem/provider; never mix this pair with source values.
    if (!prop(source, 0x0ff4) && !prop(source, 0x0ff7)) {
        extra.push_back(number(0x0ff40003, 2)); // MAPI_ACCESS_READ
        extra.push_back(number(0x0ff70003, 0)); // read-only access level
    }
}
Values message_fields(const SubsetMessage& m, bool outlook, bool pst_body) {
    Values extra;
    snapshot_access(m.values, extra);
    subject_fields(m.values, extra, outlook);
    if (outlook && (m.recipient_table_read ||
                    (m.subnodes_complete && !m.recipient_table && m.recipients.empty()))) {
        // Only a completely classified recipient table proves an empty display group.
        unsigned roles = 0;
        bool known = true;
        for (const auto& row : m.recipients) {
            auto v = prop(row.values, 0x0c15);
            if (!v || v->tag != 0x0c150003 || v->absent || !v->readable) {
                known = false;
                break;
            }
            auto role = integer(*v);
            if (role < 1 || role > 3) {
                known = false;
                break;
            }
            roles |= 1u << role;
        }
        if (known) {
            if (!(roles & (1u << 1)) && !prop(m.values, 0x0e04))
                extra.push_back(generated(0x0e04001f, {}));
            if (!(roles & (1u << 2)) && !prop(m.values, 0x0e03))
                extra.push_back(generated(0x0e03001f, {}));
            if (!(roles & (1u << 3)) && !prop(m.values, 0x0e02))
                extra.push_back(generated(0x0e02001f, {}));
        }
    }
    // [MS-OXCMSG] 2.2.1.2/.6: compute from mfHasAttach and cross-check the
    // actual object tree. With conflicting evidence retain the source, do not synthesize.
    if (auto f = prop(m.values, 0x0e07); !prop(m.values, 0x0e1b) && f && !f->absent) {
        bool flag = (integer(*f) & 0x10) != 0;
        if (flag == !m.attachments.empty() && (!outlook || flag))
            extra.push_back(generated(0x0e1b000b, {uint8_t(flag)}));
    }
    // [MS-OXCMSG] 2.2.1.58.2: only infer a native format when unambiguous.
    // A sole compressed RTF can itself encapsulate HTML; multiple bodies do not imply precedence.
    auto html = prop(m.values, 0x1013), plain = prop(m.values, 0x1000);
    if (!prop(m.values, 0x1016) && !prop(m.values, 0x1009) && bool(html) != bool(plain)) {
        auto body = html ? html : plain;
        // PR_HTML (binary) and PR_BODY_HTML_W (PidTagBodyHtml, Unicode) both store HTML.
        if (body->readable && !body->absent && body->byte_count() &&
            (body->tag == 0x10130102 || body->tag == 0x1013001f || body->tag == 0x1000001f))
            extra.push_back(number(0x10160003, html ? 3 : 1));
    }
    const auto* cp = prop(m.values, 0x3fde);
    auto fixed = [&](uint32_t tag, uint32_t expected) {
        const auto* v = prop(m.values, static_cast<uint16_t>(tag >> 16));
        return v && v->tag == tag && v->readable && !v->absent && v->byte_count() == 4 &&
               integer(*v) == expected;
    };
    if (outlook && !plain && !html && !prop(m.values, 0x0e1f) &&
        (!prop(m.values, 0x1016) || fixed(0x10160003, 2))) {
        const auto* rtf = prop(m.values, 0x1009);
        if (rtf && rtf->tag == 0x10090102 && rtf->readable && !rtf->absent &&
            rtf->byte_count() >= 16 && rtf->byte_count() <= kBodyInputBytes) {
            Bytes packed(static_cast<size_t>(rtf->byte_count()));
            get(*rtf, 0, packed.data(), packed.size());
            auto decoded = decompress_rtf({packed.data(), packed.size()});
            if (decoded.ok()) {
                const auto& raw = decoded.value();
                std::string_view text(reinterpret_cast<const char*>(raw.data()), raw.size());
                // Some native compressed RTF values include their terminating NUL
                // in RawSize. Inspect the RTF envelope without rewriting that byte.
                if (text.ends_with('\0'))
                    text.remove_suffix(1);
                // Outlook PST stores may include CR/LF after the closing RTF group.
                // Inspect the envelope only; the stored compressed stream is preserved.
                if (pst_body)
                    while (!text.empty() && (text.back() == '\r' || text.back() == '\n'))
                        text.remove_suffix(1);
                if (text.starts_with("{\\rtf1") && text.ends_with('}')) {
                    // MS-OXCMSG 2.2.1.58.5: do not claim synchronization of
                    // two supplied, potentially conflicting bodies. Here the sole
                    // authoritative native RTF has no cached text to contradict it.
                    // The standalone file provider lazily derives the missing body;
                    // absent sync otherwise lets it replace the RTF with empty text.
                    // Controlled copies include attached messages with no native
                    // format property: synchronization alone preserves their body
                    // on a subsequent Outlook SaveAsFile. Do not invent a native
                    // format for RTF which can itself encapsulate HTML.
                    extra.push_back(generated(0x0e1f000b, {1}));
                }
            }
        }
    }
    if (outlook && plain && plain->tag == 0x1000001f && plain->readable && !plain->absent &&
        plain->byte_count() && !(plain->byte_count() % 2) && plain->byte_count() <= 128 * 1024 &&
        !html && !prop(m.values, 0x1009) && !prop(m.values, 0x0e1f) && fixed(0x10160003, 1) &&
        ((fixed(0x3fde0003, 20127) && fixed(0x3ffd0003, 1252)) ||
         (fixed(0x3fde0003, 65001) && (fixed(0x3ffd0003, 65001) || fixed(0x3ffd0003, 1252))))) {
        Bytes text(static_cast<size_t>(plain->byte_count()));
        get(*plain, 0, text.data(), text.size());
        if (auto rtf = msg_plain_rtf(text)) {
            extra.push_back(generated(0x10090102, std::move(*rtf)));
            extra.push_back(generated(0x0e1f000b, {1}));
        }
    }
    if (outlook && !plain && !prop(m.values, 0x1009) && html && html->tag == 0x10130102 &&
        html->readable && !html->absent && html->byte_count() && html->byte_count() <= 64 * 1024 &&
        cp && cp->tag == 0x3fde0003 && cp->readable && !cp->absent) {
        auto encoding = integer(*cp);
        auto native = prop(m.values, 0x1016);
        if ((encoding == 936 || (encoding == 20127 && GetACP() == 936)) &&
            (!native || fixed(0x10160003, 3)) && !prop(m.values, 0x0e1f)) {
            Bytes in(static_cast<size_t>(html->byte_count()));
            get(*html, 0, in.data(), in.size());
            auto editor = msg_editor_html936(
                std::string_view(reinterpret_cast<const char*>(in.data()), in.size()), encoding);
            if (editor) {
                Bytes body;
                for (auto c : editor->text) {
                    body.push_back(static_cast<uint8_t>(c));
                    body.push_back(0);
                }
                auto prefix = body.size();
                while (prefix >= 2 && (body[prefix - 2] == 13 || body[prefix - 2] == 10))
                    prefix -= 2;
                auto exact = [&](uint16_t id) {
                    auto v = prop(m.values, id);
                    if (!v || v->prop_type != 31 || !v->readable || v->absent ||
                        v->byte_count() != prefix)
                        return false;
                    Bytes check(prefix);
                    get(*v, 0, check.data(), prefix);
                    return std::equal(check.begin(), check.end(), body.begin());
                };
                if (exact(0x3fd9) && exact(0x6619)) {
                    extra.push_back(generated(0x1000001f, std::move(body)));
                    extra.push_back(generated(0x10090102, std::move(editor->rtf)));
                    extra.push_back(generated(0x0e1f000b, {1}));
                    return extra;
                }
            }
        }
        if ((encoding == 936 || encoding == 1252 || (pst_body && encoding == 65001)) &&
            (!native || (native->tag == 0x10160003 && native->readable && !native->absent &&
                         integer(*native) == 3))) {
            Bytes in(static_cast<size_t>(html->byte_count()));
            get(*html, 0, in.data(), in.size());
            auto decoded = decode_mail_text({in.data(), in.size()}, encoding);
            if (decoded.ok())
                if (auto text = msg_html_plain(decoded.value(), pst_body)) {
                    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text->data(),
                                                static_cast<int>(text->size()), nullptr, 0);
                    if (n > 0) {
                        std::wstring ws(static_cast<size_t>(n), L'\0');
                        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text->data(),
                                                static_cast<int>(text->size()), ws.data(), n) != n)
                            reject("candidate.body_encoding", html->tag);
                        auto ptr = reinterpret_cast<const uint8_t*>(ws.data());
                        extra.push_back(
                            generated(0x1000001f, Bytes(ptr, ptr + ws.size() * sizeof(wchar_t))));
                        if (encoding == 936 && !prop(m.values, 0x0e1f)) {
                            std::string_view encoded(reinterpret_cast<const char*>(in.data()),
                                                     in.size());
                            if (auto rtf = msg_html_rtf936(encoded, decoded.value())) {
                                extra.push_back(generated(0x10090102, std::move(*rtf)));
                                extra.push_back(generated(0x0e1f000b, {1}));
                            }
                        }
                    }
                }
        }
    }
    return extra;
}
// Keep the source HTML stream alongside synchronized additional representations.
// The exact paragraph/editor paths in message_fields take precedence.
bool complete_html_fields(const SubsetMessage& m, Values& fields, bool embedded) {
    if (prop(m.values, 0x1000) || prop(m.values, 0x1009) || prop(m.values, 0x0e1f) ||
        prop(fields, 0x1000) || prop(fields, 0x1009))
        return false;
    const auto* html = prop(m.values, 0x1013);
    const auto* cp = prop(m.values, 0x3fde);
    const auto* native = prop(m.values, 0x1016);
    if (!native && embedded)
        native = prop(fields, 0x1016); // unambiguous sole HTML, computed above
    if (!html || html->tag != 0x10130102 || !html->readable || html->absent ||
        !html->byte_count() || html->byte_count() > kMsgEncapsulationInput || !cp ||
        cp->tag != 0x3fde0003 || !cp->readable || cp->absent || cp->byte_count() != 4 || !native ||
        native->tag != 0x10160003 || !native->readable || native->absent ||
        native->byte_count() != 4 || integer(*native) != 3)
        return false;
    Bytes in(static_cast<size_t>(html->byte_count()));
    get(*html, 0, in.data(), in.size());
    auto bodies = msg_encapsulate_html(in, static_cast<uint32_t>(integer(*cp)));
    if (!bodies)
        return false;
    if (!bodies->plain.empty())
        fields.push_back(generated(0x1000001f, std::move(bodies->plain)));
    fields.push_back(generated(0x10090102, std::move(bodies->rtf)));
    fields.push_back(generated(0x0e1f000b, {1}));
    return true;
}
bool additional_mail_class(const SubsetValue& cls) {
    return class_is(cls, u"IPM.Note.Rules.OofTemplate.Microsoft") ||
           class_is(cls, u"IPM.Note.SMIME.MultipartSigned") ||
           class_is(cls, u"IPM.Note.Microsoft.Voicemail.UM.CA") ||
           class_is(cls, u"IPM.Appointment") || class_is(cls, u"IPM.Contact") ||
           class_is(cls, u"IPM.DistList") || class_is(cls, u"REPORT.IPM.Note.NDR");
}
bool terminate_display(const SubsetMessage& m, unsigned wanted) {
    // PR_DISPLAY_TO/CC/BCC are computed, semicolon-separated lists for a role.
    // The Unicode file provider stores one trailing WCHAR NUL for its nonempty computed
    // list (scripts/probe_msg_file_provider.py). Never apply this to ordinary strings.
    auto display = prop(m.values, static_cast<uint16_t>(0x0e05 - wanted));
    if (!display || display->prop_type != 31 || display->absent || !display->readable ||
        !display->byte_count() || display->byte_count() % 2 || display->byte_count() > 128 * 1024)
        return false;
    Bytes raw(static_cast<size_t>(display->byte_count()));
    get(*display, 0, raw.data(), raw.size());
    for (size_t i = 0; i < raw.size(); i += 2)
        if (!raw[i] && !raw[i + 1])
            return false;
    size_t at = 0;
    for (const auto& row : m.recipients) {
        auto type = prop(row.values, 0x0c15);
        if (!type || type->tag != 0x0c150003 || type->absent || !type->readable)
            return false;
        auto role = integer(*type);
        if (role < 1 || role > 3)
            return false;
        if (role != wanted)
            continue;
        if (at) {
            constexpr std::array<uint8_t, 4> separator{';', 0, ' ', 0};
            if (separator.size() > raw.size() - at ||
                !std::equal(separator.begin(), separator.end(), raw.begin() + at))
                return false;
            at += separator.size();
        }
        auto name = prop(row.values, 0x3001);
        if (!name || name->tag != 0x3001001f || name->absent || !name->readable ||
            !name->byte_count() || name->byte_count() % 2 || name->byte_count() > raw.size() - at)
            return false;
        Bytes bytes(static_cast<size_t>(name->byte_count()));
        get(*name, 0, bytes.data(), bytes.size());
        if (!std::equal(bytes.begin(), bytes.end(), raw.begin() + at))
            return false;
        at += bytes.size();
    }
    return at == raw.size();
}
// Restrict the cached provider projection to an OST with independent Exchange
// identities: a private Folder EntryID [MS-OXCDATA] 2.2.4.1 and a change key
// from the same replication namespace in the selected message's contents row.
bool cached_exchange(const MessageExportView& view, const Values& values) {
    const auto* dest = prop(values, 0x0e0a);
    const auto* change = prop(view.contents_revisions, 0x65e2);
    if (!view.msg_source_ost || !dest || dest->tag != 0x0e0a0102 || !dest->readable ||
        dest->absent || dest->byte_count() != 46 || !change || change->tag != 0x65e20102 ||
        !change->readable || change->absent || change->byte_count() != 22)
        return false;
    std::array<uint8_t, 46> folder;
    std::array<uint8_t, 22> xid;
    get(*dest, 0, folder.data(), folder.size());
    get(*change, 0, xid.data(), xid.size());
    return std::all_of(folder.begin(), folder.begin() + 4, [](auto c) { return c == 0; }) &&
           folder[20] == 1 && folder[21] == 0 && folder[44] == 0 && folder[45] == 0 &&
           std::any_of(xid.begin(), xid.begin() + 16, [](auto c) { return c != 0; }) &&
           std::equal(xid.begin(), xid.begin() + 16, folder.begin() + 22);
}
// MS-OXCFXICS 2.2.2: an XID is a GUID followed by a 1..8 byte local ID;
// a PCL is a sequence of length-prefixed XIDs. Only use the cached copy
// policy on an OST with both synchronization properties on its own row.
bool cached_sync_row(const MessageExportView& view) {
    auto ck = prop(view.contents_revisions, 0x65e2), pcl = prop(view.contents_revisions, 0x65e3);
    if (!view.msg_source_ost || !ck || !pcl || ck->tag != 0x65e20102 || pcl->tag != 0x65e30102 ||
        ck->absent || pcl->absent || !ck->readable || !pcl->readable || ck->byte_count() < 17 ||
        ck->byte_count() > 24 || pcl->byte_count() < 18 || pcl->byte_count() > 64 * 1024)
        return false;
    std::array<uint8_t, 16> ns;
    get(*ck, 0, ns.data(), ns.size());
    if (std::all_of(ns.begin(), ns.end(), [](auto c) { return !c; }))
        return false;
    Bytes list(static_cast<size_t>(pcl->byte_count()));
    get(*pcl, 0, list.data(), list.size());
    bool matched = false;
    for (size_t i = 0; i < list.size();) {
        auto n = list[i++];
        if (n < 17 || n > 24 || n > list.size() - i)
            return false;
        matched |= std::equal(ns.begin(), ns.end(), list.begin() + i);
        i += n;
    }
    return matched;
}
// Observation on synchronized, delivered/sent top-level items: SaveAs preserves an
// existing binary correlator; when the PC has no record, a freshly opened Outlook
// object supplies a new v4 GUID. The UUID generation policy is not in MS-OXMSG.
std::optional<SubsetValue> export_correlator(const SubsetMessage& m, uint16_t id) {
    if (id < 0x8000 || id == 0xffff || !m.pc_read || !m.subnodes_complete)
        return {};
    const auto* f = prop(m.values, 0x0e07);
    if (!f || f->tag != 0x0e070003 || !f->readable || f->absent || (integer(*f) & 0x0c))
        return {};
    const uint32_t tag = (uint32_t(id) << 16) | 0x0102;
    if (const auto* stored = prop(m.values, id)) {
        if (stored->tag != tag || !stored->named || !stored->guid_resolved ||
            !stored->name_resolved || !stored->name_is_string ||
            stored->name != kMsgCorrelatorName ||
            !std::equal(stored->guid.begin(), stored->guid.end(), kMsgPsetCommon.begin(),
                        kMsgPsetCommon.end()) ||
            !stored->readable || stored->absent || stored->byte_count() != 16)
            reject("candidate.correlator_source", stored->tag);
        return {}; // Valid source data is opaque; never regenerate it.
    }
    GUID uuid{};
    checked(CoCreateGuid(&uuid));
    if ((uuid.Data3 >> 12) != 4 || (uuid.Data4[0] & 0xc0) != 0x80)
        reject("candidate.correlator_uuid");
    static_assert(sizeof(uuid) == 16);
    Bytes raw(sizeof(uuid));
    std::memcpy(raw.data(), &uuid, sizeof(uuid)); // Windows GUID byte order
    auto v = generated(tag, std::move(raw));
    v.named = v.name_is_string = v.name_resolved = v.guid_resolved = true;
    v.guid.assign(kMsgPsetCommon.begin(), kMsgPsetCommon.end());
    v.name = kMsgCorrelatorName;
    return v;
}
SubsetValue account_field(uint16_t id, size_t slot, Bytes bytes) {
    auto v = generated((uint32_t(id) << 16) | 31, std::move(bytes));
    v.named = v.name_resolved = v.guid_resolved = true;
    v.guid.assign(kMsgPsetCommon.begin(), kMsgPsetCommon.end());
    v.numeric_name = static_cast<uint32_t>(0x8580 + slot);
    return v;
}
// Outlook's implementation-specific Exchange account format, independently checked
// with IOlkAccount::GetProp(NAME/STAMP/SEND_STAMP). Retain both source properties.
bool exchange_account_fields(const MessageExportView& view, const Values& source, Values& extra) {
    auto ids = view.msg_account_ids;
    if (ids[0] < 0x8000 || ids[1] < 0x8000 || ids[0] == 0xffff || ids[1] == 0xffff ||
        ids[0] == ids[1] || prop(source, ids[0]) || prop(source, ids[1]))
        return false;
    auto sent = prop(source, 0x0039), flags = prop(source, 0x0e07);
    if (!sent || sent->tag != 0x00390040 || sent->absent || !sent->readable ||
        sent->byte_count() != 8 || !flags || flags->tag != 0x0e070003 || flags->absent ||
        !flags->readable || (integer(*flags) & 0x0c))
        return false;
    auto text = [&](uint16_t id) {
        std::u16string s;
        auto p = prop(source, id);
        if (!p || p->prop_type != 31 || !p->readable || p->absent || !p->byte_count() ||
            p->byte_count() > 8192 || p->byte_count() % 2)
            return s;
        s.resize(static_cast<size_t>(p->byte_count() / 2));
        get(*p, 0, reinterpret_cast<uint8_t*>(s.data()), s.size() * 2);
        return s;
    };
    auto full = text(0x0e28);
    if (full.empty() || full != text(0x0e29) || text(0x0c1e) != u"EX")
        return false;
    auto middle = full.find(char16_t{1}), last = full.rfind(char16_t{1});
    if (middle != 8 || last <= middle + 1 || last + 1 == full.size() ||
        full.find(char16_t{1}, middle + 1) != last ||
        !std::all_of(full.begin(), full.begin() + middle,
                     [](auto c) { return (c >= u'0' && c <= u'9') || (c >= u'A' && c <= u'F'); }))
        return false;
    auto name = full.substr(last + 1), dn = full.substr(middle + 1, last - middle - 1);
    if (name != text(0x3ffa) ||
        std::any_of(name.begin(), name.end(), [](auto c) { return c < 32; }))
        return false;
    auto folded = [](std::u16string s) {
        for (auto& c : s) {
            if (c < 32 || c > 126)
                return std::u16string{};
            if (c >= u'A' && c <= u'Z')
                c += u'a' - u'A';
        }
        return s;
    };
    auto identity = folded(dn);
    const auto represented = text(0x0064);
    // The sending account belongs to the actual sender. A represented SMTP
    // address can be distinct (including a Send-on-Behalf message); retain it.
    auto rep = folded(text(0x0065));
    if (!identity.starts_with(u"/o=") || identity.find(u"/ou=") == identity.npos ||
        identity.find(u"/cn=") == identity.npos || identity != folded(text(0x0c1f)) ||
        !((represented == u"EX" && rep == identity) ||
          (represented == u"SMTP" && rep.find(u'@') != rep.npos &&
           rep.find_first_of(u" <>") == rep.npos)))
        return false;
    auto add = [&](size_t i, std::u16string_view s) {
        auto b = reinterpret_cast<const uint8_t*>(s.data());
        extra.push_back(account_field(ids[i], i, Bytes(b, b + s.size() * 2)));
    };
    add(0, name);
    add(1, std::u16string_view(full).substr(0, last));
    return true;
}
unsigned apply_bound_account(const MessageExportView& view, const Values& source, Values& fields,
                             const MsgAccountValues& account) {
    const auto ids = view.msg_account_ids;
    if (ids[0] == ids[1] || !view.msg_source_ost)
        reject("candidate.account_registration");
    unsigned added = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (ids[i] < 0x8000 || ids[i] == 0xffff)
            reject("candidate.account_registration");
        const auto* existing = prop(source, ids[i]);
        if (!existing)
            existing = prop(fields, ids[i]);
        if (existing) {
            if (!existing->readable || existing->absent || !existing->named ||
                existing->name_is_string || !existing->guid_resolved || !existing->name_resolved ||
                existing->numeric_name != 0x8580 + i ||
                !std::equal(existing->guid.begin(), existing->guid.end(), kMsgPsetCommon.begin(),
                            kMsgPsetCommon.end()) ||
                existing->prop_type != 31 || existing->byte_count() != account[i].size())
                reject("candidate.account_conflict");
            Bytes bytes(account[i].size());
            get(*existing, 0, bytes.data(), bytes.size());
            if (bytes != account[i])
                reject("candidate.account_conflict");
        } else {
            fields.push_back(account_field(ids[i], i, account[i]));
            ++added;
        }
    }
    return added;
}
} // namespace openmailstudio::msg::candidate_detail
