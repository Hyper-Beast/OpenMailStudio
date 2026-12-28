#include "mail_address.h"
#include "msg_candidate_internal.h"
#include "msg_contents_revision.h"
#include "msg_html_plain.h"
#include "msg_html_rtf.h"

namespace openmailstudio::msg::candidate_detail {
uint32_t flags(Role role, uint32_t tag) {
    // MS-OXMSG 2.4.2.1: read-only for computed metadata of the output object.
    // Scope matters: attachment timestamps are preserved source values, not the
    // writer's top-level save timestamps. All other ordinary entries retain the default.
    if (role != Role::recipient && (tag == 0x0ff40003 || tag == 0x0ff70003 || tag == 0x340d0003))
        return 2;
    if (role == Role::message && (tag == 0x30070040 || tag == 0x30080040 || tag == 0x0e1b000b ||
                                  tag == 0x0e1d001f || tag == 0x0e04001f))
        return 2;
    if (role == Role::attachment && (tag == 0x0e210003 || tag == 0x0ffe0003 || tag == 0x0ff90102))
        return 2;
    // MS-PST 2.5.2.5, 2.5.3.3: method and rendering position use PC/PC/N.
    // Preserve readable/writable but nondeletable via MS-OXMSG 2.4.2.1.
    if (role == Role::attachment && (tag == 0x37050003 || tag == 0x370b0003))
        return 7;
    return 6;
}
// [MS-OXCMAIL] Recipients and MAPI SMTP Addresses. Classic Outlook reads
// the address type and email address as a pair. PR_SMTP_ADDRESS alone
// leaves Recipient.Address empty. An EntryID or conflicting route wins.
static Values recipient_address_fields(const Values& source) {
    auto type = prop(source, 0x3002), email = prop(source, 0x3003);
    if ((type && email) || prop(source, 0x0fff))
        return {};
    auto text = [](const SubsetValue* v) {
        std::u16string s;
        if (!v || v->prop_type != 31 || v->absent || !v->readable || !v->byte_count() ||
            v->byte_count() % 2 || v->byte_count() > 2 * (mail_syntax::max_address_bytes + 1))
            return s;
        s.resize(static_cast<size_t>(v->byte_count() / 2));
        get(*v, 0, reinterpret_cast<uint8_t*>(s.data()), s.size() * 2);
        if (s.back() == 0)
            s.pop_back();
        return s;
    };
    const auto smtp = text(prop(source, 0x39fe));
    if (smtp.empty() || (type && text(type) != u"SMTP") || (email && text(email) != smtp))
        return {};
    std::string ascii;
    for (auto c : smtp) {
        if (c > 127)
            return {};
        ascii.push_back(static_cast<char>(c));
    }
    if (!mail_syntax::address(ascii))
        return {};
    Values fields;
    if (!type)
        fields.push_back(generated(0x3002001f, {'S', 0, 'M', 0, 'T', 0, 'P', 0}));
    if (!email) {
        auto data = reinterpret_cast<const uint8_t*>(smtp.data());
        fields.push_back(generated(0x3003001f, Bytes(data, data + smtp.size() * 2)));
    }
    return fields;
}

// [MS-OXMSG] 2.2.3: assign IDs file-wide by identity, including reverse lookup buckets.
ComPtr<IStorage> Writer::object(IStorage* st, const Values& values, const Values& extra,
                                Bytes header, Role role, const std::string& label,
                                unsigned display_mask, IStream* precreated,
                                const SubsetAttachment* embedded_owner,
                                const SubsetValue* projected_pc, bool retain_html) {
    bool root = role == Role::message;
    ComPtr<IStorage> embedded_storage;
    // A store-projected named field is enumerated at its source NPID within
    // the PC, before the calculated fields. Share this order with name allocation
    // (§2.2.3.1.2); do not copy the message or reorder supplied properties.
    std::span<const SubsetValue> pc(values);
    size_t split = pc.size();
    if (projected_pc) {
        if (!std::is_sorted(pc.begin(), pc.end(),
                            [](const auto& a, const auto& b) { return a.prop_id < b.prop_id; }))
            reject("candidate.pc_order");
        split = std::lower_bound(pc.begin(), pc.end(), projected_pc->prop_id,
                                 [](const auto& v, uint16_t id) { return v.prop_id < id; }) -
                pc.begin();
    }
    struct Batch {
        std::span<const SubsetValue> items;
        bool computed;
    };
    Values route;
    if (journal && !partial && role == Role::recipient) {
        route = recipient_address_fields(values);
        for (const auto& v : route)
            journal->push_back(label + ":" + std::to_string(v.tag) + " derived_from=39FE001F");
    }
    const Batch batches[] = {{pc.first(split), false},
                             {{projected_pc, size_t(projected_pc != nullptr)}, false},
                             {pc.subspan(split), false},
                             {extra, true},
                             {route, true}};
    // MS-OXMSG 2.2.1: each recipient owns its property stream. Bound one
    // object's entries separately from the work for the entire message tree,
    // including computed fields. Reserve before enumerating names or streams.
    size_t entries = 0;
    for (const auto& batch : batches) {
        if (batch.items.size() > max_object_properties - entries)
            reject("candidate.object_property_limit");
        entries += batch.items.size();
    }
    if (entries > max_item_properties - count)
        reject("candidate.item_property_limit");
    count += entries;
    auto child_props = journal && !root ? stream(st, L"__properties_version1.0") : nullptr;
    ComPtr<IStream> record_key;
    if (journal && role == Role::attachment) {
        // Stage the empty property stream before resolving names in the
        // shared mapping storage. The independent file provider commits
        // this part of the attachment before creating its record key.
        if (!preserve_times)
            checked(st->Commit(STGC_DEFAULT));
        const auto* v = prop(values, 0x0ff9);
        if (!v)
            v = prop(extra, 0x0ff9);
        if (v && v->tag == 0x0ff90102 && v->readable && !v->absent)
            record_key = stream(st, L"__substg1.0_0FF90102");
    }
    // A synthetic IMessage::CopyTo resolves an object's names before
    // transferring its ordinary value streams. No reference bytes are used.
    if (journal)
        for (const auto& batch : batches)
            for (const auto& v : batch.items)
                if (v.prop_id >= 0x8000 &&
                    ((!v.absent && v.readable) ||
                     (role != Role::recipient && v.absent && v.named && v.prop_type == 31)))
                    names.id(v);
    const size_t header_bytes = header.size();
    Bytes props = std::move(header);
    // A synthetic file-provider copy replaces its display streams after copying
    // ordinary fields, then finalizes the normalized subject. Recreating each
    // stream through IStorage lets Windows update the directory tree and miniFAT.
    constexpr std::array<uint32_t, 4> final_tags{0x0e04001f, 0x0e03001f, 0x0e02001f, 0x0e1d001f};
    std::array<const SubsetValue*, final_tags.size()> pending{};
    bool staged_sent_folder = false;
    std::set<uint16_t> ids;
    auto fixed = [&](uint32_t tag, const uint8_t* data, size_t n) {
        add32(props, tag);
        add32(props, flags(role, tag));
        props.insert(props.end(), data, data + n);
        props.resize(props.size() + 8 - n, 0);
    };
    for (const auto& batch : batches)
        for (const auto& v : batch.items) {
            if (!content.add(v.byte_count()))
                reject("candidate.item_limit");
            // PR_ATTACH_DATA_BIN goes directly from the source/spool to
            // IStream in 64 KiB chunks; charge its bytes only to the item.
            if (role != Role::attachment || v.tag != 0x37010102) {
                if (v.byte_count() > max_property_bytes - property_bytes)
                    reject("candidate.property_bytes_limit", v.tag);
                property_bytes += v.byte_count();
            }
            if (!ids.insert(v.prop_id).second)
                reject("candidate.duplicate_property", v.tag);
            if (root && ((v.prop_id == 0x340d && v.prop_type != 3) ||
                         ((v.prop_id == 0x3007 || v.prop_id == 0x3008) && v.prop_type != 64)))
                reject("candidate.property_type", v.tag);
            // Only a present PC record for PR_ATTACH_ENCODING with a null HNID:
            // there is no encoding OID. The source provider exposes a present
            // zero-byte binary value; MS-OXMSG 2.1.3/2.4.2.2 represents that
            // with an empty stream. A missing record or broken reference is distinct.
            const bool null_encoding = role == Role::attachment && v.tag == 0x37020102 && v.absent;
            const bool empty_named = journal && role != Role::recipient && v.named &&
                                     v.prop_id >= 0x8000 && v.prop_type == 31 && v.absent;
            // Matched-version SaveAs retains these explicit PC null-HNID
            // strings as zero-byte PtypString streams (a 2.4.2.2 exception).
            // Missing records and unreadable non-null references remain distinct.
            const bool empty_string =
                journal && v.absent &&
                ((role == Role::attachment && (v.tag == 0x3712001f || v.tag == 0x3703001f ||
                                               v.tag == 0x3708001f || v.tag == 0x370d001f)) ||
                 (root && v.prop_type == 31 && prop(values, 0x001a) &&
                  class_is(*prop(values, 0x001a), u"IPM.DistList") &&
                  (v.prop_id == 0x3a00 || (v.prop_id >= 0x3a0b && v.prop_id <= 0x3a0d) ||
                   (v.prop_id >= 0x3a16 && v.prop_id <= 0x3a18) ||
                   (v.prop_id >= 0x3a26 && v.prop_id <= 0x3a28) || v.prop_id == 0x3a45)) ||
                 (root && (v.tag == 0x0070001f || v.tag == 0x0072001f || v.tag == 0x0073001f ||
                           v.tag == 0x1039001f || v.tag == 0x1042001f)));
            const bool empty_preview =
                journal && root && v.absent && (v.tag == 0x3fd9001f || v.tag == 0x6619001f);
            if ((null_encoding || empty_named || empty_string || empty_preview) &&
                (v.byte_count() || v.declared_bytes))
                reject("candidate.conflicting_empty_encoding", v.tag);
            if (empty_preview) {
                // Independent matched saves omit both empty cache-only previews.
                // There are no source value bytes to replace or discard.
                journal->push_back(label + ":" + std::to_string(v.tag) +
                                   " source_only=empty_preview");
                continue;
            }
            if (v.absent && !null_encoding && !empty_named && !empty_string) {
                if (!partial)
                    reject("candidate.no_source_value", v.tag);
                omitted.push_back(label + ":" + std::to_string(v.tag));
                continue;
            }
            if (embedded_owner && v.tag == 0x3701000d && !batch.computed && v.object_named &&
                v.object_nid == embedded_owner->object_nid) {
                // MS-OXMSG 2.2.2.1 and 2.4.2.2: its value is the child
                // storage. Never serialize the source subnode ID as payload.
                embedded_storage = sub(st, L"__substg1.0_3701000D");
                add32(props, v.tag);
                add32(props, flags(role, v.tag));
                add32(props, 0xffffffffu);
                add32(props, embedded_owner->object_data_read ? 4 : 1);
                continue;
            }
            if (!v.readable && !null_encoding && !empty_named && !empty_string)
                reject("candidate.unreadable", v.tag);
            if (omit_sent_folder && root && label == "message" && v.tag == 0x0e0a0102) {
                // The verified source EntryID was read by cached_exchange. A native
                // copy clears this directory entry before its first SaveChanges.
                // Reserve only the name: no omitted payload enters the output.
                stream(st, L"__substg1.0_0E0A0102");
                staged_sent_folder = true;
                continue;
            }
            // The Exchange OST provider does not expose these two PC fields
            // on IMessage. Explicit SetProps/CopyProps and full CopyTo on
            // independent unsaved store objects confirm the distinction from
            // the standalone file provider. Do not filter an ID range.
            if ((cached_store || synchronized_store) && root && label == "message" &&
                (v.tag == 0x661a0014 || v.tag == 0x67f40014 ||
                 (synchronized_store && v.tag == 0x67430014))) {
                if (v.byte_count() != 8)
                    reject("candidate.fixed_width", v.tag);
                std::array<uint8_t, 8> original;
                get(v, 0, original.data(), original.size());
                journal->push_back(label + ":" + std::to_string(v.tag) +
                                   " source_only=cached_store_private_i8");
                continue;
            }
            // These source properties are readable via GetProps and explicit
            // CopyProps, but the provider excludes them in full IMessage::CopyTo.
            if (synchronized_store && root && label == "message" &&
                (v.tag == 0x40760003 || v.tag == 0x65c60003 ||
                 (v.tag == 0x30100102 && v.byte_count() == 70))) {
                bool confirmed = true;
                if (v.tag == 0x30100102) {
                    std::array<uint8_t, 70> eid;
                    get(v, 0, eid.data(), eid.size());
                    // MS-OXCDATA 2.2.4.2: private Message EntryID.
                    confirmed = !eid[0] && !eid[1] && !eid[2] && !eid[3] && eid[20] == 7 &&
                                !eid[21] && !eid[44] && !eid[45] && !eid[68] && !eid[69];
                } else
                    (void)integer(v);
                if (confirmed) {
                    journal->push_back(label + ":" + std::to_string(v.tag) +
                                       " source_only=store_copy_exclusion");
                    continue;
                }
            }
            if (journal && root && !retain_html && v.tag == 0x10130102 && prop(extra, 0x1009)) {
                journal->push_back(label +
                                   ":10130102 represented_by=10090102 verified_html_encapsulation");
                continue;
            }
            // MS-OXPROPS 1.3.3: 6600..67FF is provider-owned; that alone
            // does NOT exclude a property from MSG. The bound store does
            // not expose this exact Unicode tag but exposes PR_PREVIEW.
            // Its full CopyTo skips both previews; explicit CopyProps can still
            // return PR_PREVIEW. Only project both when every source byte is
            // independently recoverable as the same prefix of the emitted body.
            if (journal && root && (v.tag == 0x6619001f || v.tag == 0x3fd9001f)) {
                auto preview = prop(values, 0x3fd9);
                auto internal = prop(values, 0x6619);
                auto body = prop(extra, 0x1000);
                if (!body)
                    body = prop(values, 0x1000);
                auto n = v.byte_count();
                if (preview && preview->tag == 0x3fd9001f && preview->readable &&
                    !preview->absent && internal && internal->tag == 0x6619001f &&
                    internal->readable && !internal->absent && body && body->tag == 0x1000001f &&
                    body->readable && !body->absent && n && !(n % 2) &&
                    n == preview->byte_count() && n == internal->byte_count() &&
                    n <= body->byte_count()) {
                    Bytes a(4096), b(4096), plain(4096);
                    size_t begin = 0;
                    // Meeting previews omit leading blank paragraphs. Accept
                    // the offset only if every skipped WCHAR is whitespace
                    // and the complete remaining preview matches both sources.
                    auto peek =
                        static_cast<size_t>(std::min<uint64_t>(body->byte_count(), plain.size()));
                    get(*body, 0, plain.data(), peek);
                    get(*preview, 0, b.data(), 2);
                    if (b[0] != ' ' && b[0] != '\r' && b[0] != '\n' && b[0] != '\t')
                        while (begin + 2 <= peek && !plain[begin + 1] &&
                               (plain[begin] == ' ' || plain[begin] == '\r' ||
                                plain[begin] == '\n' || plain[begin] == '\t'))
                            begin += 2;
                    size_t at = 0;
                    while (at < n && n <= body->byte_count() - begin) {
                        auto len = std::min(a.size(), static_cast<size_t>(n) - at);
                        get(*internal, at, a.data(), len);
                        get(*preview, at, b.data(), len);
                        get(*body, begin + at, plain.data(), len);
                        if (std::memcmp(a.data(), b.data(), len) ||
                            std::memcmp(a.data(), plain.data(), len))
                            break;
                        at += len;
                    }
                    if (at == n) {
                        journal->push_back(
                            label + (v.tag == 0x6619001f ? ":6619001F" : ":3FD9001F") +
                            " represented_by=1000001F plain_offset=" + std::to_string(begin) +
                            " bytes=" + std::to_string(n));
                        continue;
                    }
                }
            }
            // These exact columns describe the old server's storage consumption
            // (MS-OXCMSG 2.2.1.7, 2.2.2.5) or the source TC's bookkeeping
            // (MS-PST 2.3.4.4.1). They are not values of the new standalone object.
            if ((role == Role::message && v.tag == 0x0e080003) ||
                (role == Role::attachment && v.tag == 0x0e200003) ||
                (role == Role::recipient && (v.tag == 0x67f20003 || v.tag == 0x67f30003))) {
                (void)integer(v); // never conceal malformed source metadata
                continue;
            }
            const uint16_t t = v.prop_type;
            auto tag = (uint32_t(names.id(v)) << 16) | t;
            const size_t sz = static_cast<size_t>(v.byte_count());
            if (root && (tag == 0x30070040 || tag == 0x30080040))
                continue;
            if (root && tag == 0x340d0003) {
                if (sz != 4)
                    reject("candidate.mask_width", tag);
                std::array<uint8_t, 4> b{};
                get(v, 0, b.data(), 4);
                b[2] |= 4;
                fixed(tag, b.data(), 4);
                continue;
            }
            if (t == 2) {
                // A PC stores the short in a four-byte dwValueHnid slot, whereas
                // a table row can supply just the two bytes (MS-PST 2.3.3.3).
                if (sz != 2 && sz != 4)
                    reject("candidate.fixed_width", tag);
                std::array<uint8_t, 4> b{};
                get(v, 0, b.data(), sz);
                fixed(tag, b.data(), 2); // MS-OXMSG 2.4.2.1.1: remaining bytes reserved
                continue;
            }
            // MS-OXMSG 2.1.2 / 2.4.2.1.1: copy fixed scalar representations
            // verbatim, including Floating32/64, Currency, FloatingTime and Error.
            if (t == 3 || t == 4 || t == 5 || t == 6 || t == 7 || t == 10 || t == 11 || t == 20 ||
                t == 64) {
                const size_t n = (t == 3 || t == 4 || t == 10) ? 4 : t == 11 ? 1 : 8;
                if (sz != n && !(t == 11 && sz == 4))
                    reject("candidate.fixed_width", tag);
                std::array<uint8_t, 8> b{};
                get(v, 0, b.data(), sz);
                if (t == 11 && (b[0] > 1 || b[1] || b[2] || b[3]))
                    reject("candidate.boolean", tag);
                fixed(tag, b.data(), n);
                // Contrary to MS-OXMSG 2.4.2.1.1, the local file provider writes
                // this DWORD on first save after removing the destination route.
                // Confirmed independently with synthetic CopyTo/DeleteProps.
                if (staged_sent_folder && batch.computed && tag == 0x0e1b000b && b[0]) {
                    props[props.size() - 4] = 3;
                    journal->push_back(label +
                                       ":0E1B000B fixed_reserved=3 after_sent_folder_removal");
                }
                continue;
            }
            if (t == 0x101f || t == 0x1102) {
                const auto length_bytes = write_multi_variable(st, v, tag, multi_string_members);
                add32(props, tag);
                add32(props, flags(role, tag));
                add32(props, length_bytes); // MS-OXMSG 2.4.2.2: size of the length stream
                add32(props, 0);
                continue;
            }
            // MS-OXMSG 2.1.3: a GUID goes in its own 16-byte value stream.
            if (t == 0x48 && sz != 16)
                reject("candidate.guid_width", tag);
            if (t == 0x1003 && (sz % 4 || sz / 4 > max_multi_string_members))
                reject("candidate.mv_long_width", tag);
            if (t != 31 && t != 0x0102 && t != 0x48 && t != 0x1003)
                reject("candidate.property_type", tag);
            size_t skip = 0;
            const bool computed_empty =
                journal && root && batch.computed &&
                (tag == 0x003d001f || tag == 0x0e04001f || tag == 0x0e03001f || tag == 0x0e02001f);
            if (t == 31 &&
                ((sz == 0 && !empty_named && !empty_string && !computed_empty) || sz % 2))
                reject("candidate.unicode_width", tag); // §2.4.2.2
            if (root && tag == 0x0037001f && sz >= 2) {
                // [MS-PST] §2.5.3.1.1.1: first two WCHARs are prefix metadata if first is 1.
                std::array<uint8_t, 4> prefix{};
                get(v, 0, prefix.data(), std::min(sz, size_t(4)));
                if (prefix[0] == 1 && !prefix[1]) {
                    auto length = uint32_t(prefix[2]) + (uint32_t(prefix[3]) << 8);
                    if (sz <= 4 || !length || length - 1 > (sz - 4) / 2)
                        reject("candidate.subject_prefix", tag);
                    skip = 4;
                }
            }
            add32(props, tag);
            add32(props, journal && root && (tag == 0x0e03001f || tag == 0x0e02001f)
                             ? 2
                             : flags(role, tag));
            const bool terminate = t == 31 && v.prop_id >= 0x0e02 && v.prop_id <= 0x0e04 &&
                                   (display_mask & (1u << (0x0e04 - v.prop_id)));
            size_t end = sz;
            if (journal && (v.named || tag == 0x1000001f) && t == 31 && sz >= 4) {
                std::array<uint8_t, 2> last;
                get(v, sz - 2, last.data(), 2);
                if (last == std::array<uint8_t, 2>{}) {
                    // MS-OXMSG 2.4.2.2 includes the implicit terminator in
                    // Size. Preserve ambiguous strings with interior NULs.
                    bool single = true;
                    Bytes block(4096);
                    for (size_t pos = 0; pos < sz - 2 && single;) {
                        auto len = std::min(block.size(), sz - 2 - pos);
                        get(v, pos, block.data(), len);
                        for (size_t j = 0; j < len; j += 2)
                            if (!block[j] && !block[j + 1])
                                single = false;
                        pos += len;
                    }
                    if (single) {
                        end -= 2;
                        journal->push_back(label + ":" + std::to_string(tag) +
                                           " implicit_unicode_terminator");
                    }
                }
            }
            add32(props, uint32_t(end - skip) + (t == 31 ? 2 : 0) + (terminate ? 2 : 0));
            // Independently reproducible in the local standalone file provider, including
            // synthetic named strings. Never serialize process memory or unknown padding.
            // The Microsoft file provider also writes 3 for a top-level named
            // PtypGuid (independent synthetic SetProps/SaveChanges). Its 16-byte
            // stream is always copied verbatim. Strict mode keeps zero.
            const bool provider_guid =
                journal && root && header_bytes == 32 && v.named && t == 0x48;
            add32(props, (journal && t == 31) || provider_guid ? 3 : 0);
            if (provider_guid)
                journal->push_back(label + ":" + std::to_string(tag) + " guid_reserved=3");
            if (journal && t == 31) {
                const auto field = label + ":" + std::to_string(tag);
                journal->push_back(field + " unicode_reserved=3");
                if (!sz)
                    journal->push_back(field + " zero_length_unicode");
            }
            if (journal && root) {
                auto it = std::find(final_tags.begin(), final_tags.end(), tag);
                // In a leaf exception the computed normalized subject is written
                // before its computed conversation topic, on the child itself.
                if (it != final_tags.end() &&
                    !(header_bytes == 24 && batch.computed && tag == 0x0e1d001f)) {
                    pending[it - final_tags.begin()] = &v;
                    if (tag == 0x0e1d001f && !batch.computed)
                        stream(st, L"__substg1.0_" + hex(tag));
                    continue;
                }
            }
            ComPtr<IStream> out;
            if (record_key && tag == 0x0ff90102)
                out = std::move(record_key);
            else
                out = stream(st, L"__substg1.0_" + hex(tag));
            write_value_range(out.Get(), v, skip, end, terminate);
        }
    if (staged_sent_folder) {
        checked(st->DestroyElement(L"__substg1.0_0E0A0102"));
        journal->push_back(label + ":0E0A0102 omitted_by_request=sent_folder");
    }
    for (size_t i = 0; i < pending.size(); ++i)
        if (const auto* v = pending[i]) {
            auto out = stream(st, L"__substg1.0_" + hex(final_tags[i]), true);
            write_value(out.Get(), *v, 0, i < 3 && (display_mask & (1u << i)));
        }
    if (root) {
        if (!ids.contains(0x340d)) {
            const uint8_t mask[] = {uint8_t(journal ? 0x79 : 0), uint8_t(journal ? 0x0e : 0), 4, 0};
            fixed(0x340d0003, mask, 4);
            if (journal)
                journal->push_back(label + ":340D0003 provider_mask=0x40E79");
        }
        for (auto tag : {0x30070040u, 0x30080040u}) {
            FILETIME time = now;
            auto original = prop(values, uint16_t(tag >> 16));
            if (preserve_times && original && original->tag == tag && original->readable &&
                !original->absent && original->byte_count() == 8)
                get(*original, 0, reinterpret_cast<uint8_t*>(&time), 8);
            fixed(tag, reinterpret_cast<const uint8_t*>(&time), 8);
        }
    }
    if (journal && role != Role::recipient) {
        // On independent synthetic Outlook saves, output-object metadata leads
        // the property stream. Move only complete MS-OXMSG 2.4.2 entries;
        // absent properties are not synthesized and all other order is stable.
        constexpr std::array<uint32_t, 8> message_prefix{0x30070040, 0x30080040, 0x0ff70003,
                                                         0x0ff40003, 0x340d0003, 0x0e04001f,
                                                         0x0e03001f, 0x0e02001f};
        constexpr std::array<uint32_t, 8> attachment_prefix{0x0e210003, 0x0ffe0003, 0x0ff40003,
                                                            0x0ff70003, 0x37050003, 0x370b0003,
                                                            0x340d0003, 0x0ff90102};
        auto next = props.begin() + header_bytes;
        for (auto tag : root ? message_prefix : attachment_prefix) {
            for (auto it = next; it != props.end(); it += 16) {
                uint32_t stored;
                std::memcpy(&stored, &*it, sizeof(stored)); // Windows little-endian
                if (stored == tag) {
                    std::rotate(next, it, it + 16);
                    next += 16;
                    break;
                }
            }
        }
    }
    if (child_props)
        write(child_props.Get(), props.data(), props.size());
    else if (precreated)
        write(precreated, props.data(), props.size());
    else
        put(st, L"__properties_version1.0", props);
    return embedded_storage;
}
} // namespace openmailstudio::msg::candidate_detail
