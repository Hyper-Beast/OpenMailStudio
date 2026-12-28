#include "msg_candidate_internal.h"
#include "msg_contents_revision.h"
#include "mapped_storage.h"
#include "msg_html_plain.h"
#include "msg_html_rtf.h"

namespace openmailstudio::msg::candidate_detail {
[[noreturn]] void reject(const char* field, uint32_t tag) {
    throw util::make_error(util::ErrorKind::kUnsupported, field, 0, tag);
}
void checked(HRESULT hr) {
    if (FAILED(hr))
        throw util::make_error(util::ErrorKind::kIo, "candidate.storage", 0, ULONG(hr));
}
void add32(Bytes& b, uint32_t x) {
    for (unsigned i = 0; i < 4; ++i)
        b.push_back(uint8_t(x >> (i * 8)));
}
std::wstring hex(uint32_t x) {
    wchar_t s[9];
    swprintf_s(s, L"%08X", x);
    return s;
}
ComPtr<IStorage> sub(IStorage* st, const std::wstring& name, bool transacted) {
    ComPtr<IStorage> out;
    checked(st->CreateStorage(name.c_str(), mode | (transacted ? STGM_TRANSACTED : 0), 0, 0, &out));
    return out;
}
ComPtr<IStream> stream(IStorage* st, const std::wstring& name, bool replace) {
    ComPtr<IStream> out;
    checked(st->CreateStream(name.c_str(), mode | (replace ? STGM_CREATE : STGM_FAILIFTHERE), 0, 0,
                             &out));
    return out;
}
void write(IStream* s, const uint8_t* data, size_t size) {
    if (!size)
        return;
    ULONG wrote = 0;
    checked(s->Write(data, static_cast<ULONG>(size), &wrote));
    if (wrote != size)
        checked(STG_E_WRITEFAULT);
}
void put(IStorage* s, const std::wstring& name, const Bytes& bytes) {
    auto out = stream(s, name);
    write(out.Get(), bytes.data(), bytes.size());
}
void get(const SubsetValue& v, size_t off, uint8_t* dst, size_t n) {
    if (!n)
        return;
    if (v.source) {
        auto r = v.source->read_at(off, dst, n);
        if (!r.ok())
            throw r.error();
    } else
        std::copy_n(v.bytes.data() + off, n, dst);
}
const SubsetValue& require(const std::vector<SubsetValue>& vs, uint32_t tag) {
    for (auto& v : vs)
        if (v.tag == tag && v.readable && !v.absent)
            return v;
    reject("candidate.required", tag);
}
void write_value_range(IStream* out, const SubsetValue& v, size_t start, size_t end,
                       bool terminate) {
    std::vector<uint8_t> buf(65536);
    bool pair = false;
    for (size_t at = start; at < end;) {
        auto n = std::min(buf.size(), end - at);
        get(v, at, buf.data(), n);
        if (v.prop_type == 31 || v.prop_type == 0x101f)
            for (size_t j = 0; j < n; j += 2) {
                auto u = unsigned(buf[j]) | (unsigned(buf[j + 1]) << 8);
                if (v.prop_type == 0x101f && !u)
                    reject("candidate.mv_string_nul", v.tag);
                if (pair) {
                    if (u < 0xdc00 || u > 0xdfff)
                        reject("candidate.utf16", v.tag);
                    pair = false;
                } else if (u >= 0xd800 && u <= 0xdbff)
                    pair = true;
                else if (u >= 0xdc00 && u <= 0xdfff)
                    reject("candidate.utf16", v.tag);
            }
        write(out, buf.data(), n);
        at += n;
    }
    if (pair)
        reject("candidate.utf16", v.tag);
    if (terminate) {
        constexpr uint8_t nul[2]{};
        write(out, nul, sizeof(nul));
    }
}
void write_value(IStream* out, const SubsetValue& v, size_t skip, bool terminate) {
    write_value_range(out, v, skip, static_cast<size_t>(v.byte_count()), terminate);
}
// MS-PST 2.3.3.4.2: count followed by record-relative ULONG offsets. The
// last value ends at the end of the allocation. No offset table goes into MSG.
uint32_t write_multi_variable(IStorage* st, const SubsetValue& v, uint32_t tag,
                              size_t& member_total) {
    const bool binary = v.prop_type == 0x1102;
    const auto size = static_cast<uint32_t>(v.byte_count()); // bounded by max_property_bytes
    if (size < 4)
        reject("candidate.mv_string_table", tag);
    uint32_t n = 0;
    get(v, 0, reinterpret_cast<uint8_t*>(&n), sizeof(n)); // Windows little-endian
    if (n > (size - 4) / 4 || n > max_multi_string_members - member_total)
        reject("candidate.mv_string_table", tag);
    member_total += n;
    std::vector<uint32_t> offsets(n + 1);
    get(v, 4, reinterpret_cast<uint8_t*>(offsets.data()), n * 4);
    offsets.back() = size;
    if (offsets.front() != 4 + 4 * n)
        reject("candidate.mv_string_offset", tag);
    Bytes lengths;
    for (uint32_t i = 0; i < n; ++i) {
        if (offsets[i + 1] > size || offsets[i + 1] < offsets[i] ||
            (!binary && (offsets[i + 1] - offsets[i]) % 2))
            reject("candidate.mv_string_offset", tag);
        add32(lengths, offsets[i + 1] - offsets[i] + (binary ? 0 : 2));
        if (binary)
            add32(lengths, 0); // MS-OXMSG: length plus four reserved bytes per binary member
    }
    // MS-OXMSG 2.1.4.2: lengths include the UTF-16 NUL in each indexed
    // member. Even an empty member therefore has its own two-byte stream.
    const auto name = L"__substg1.0_" + hex(tag);
    put(st, name, lengths);
    for (uint32_t i = 0; i < n; ++i) {
        auto out = stream(st, name + L"-" + hex(i));
        write_value_range(out.Get(), v, offsets[i], offsets[i + 1], !binary);
    }
    return static_cast<uint32_t>(lengths.size());
}
void reserve_displays(IStorage* storage, const Values& pc, const Values& computed) {
    for (auto group : std::array<uint16_t, 3>{0x0e04, 0x0e03, 0x0e02}) {
        const auto* v = prop(pc, group);
        if (!v)
            v = prop(computed, group);
        if (v && v->prop_type == 31 && v->readable && !v->absent)
            stream(storage, L"__substg1.0_" + hex(v->tag));
    }
}
void require_embedded(const SubsetAttachment& a) {
    const auto* value = prop(a.values, 0x3701);
    if (!a.pc_read || !a.object_form || !a.embedded_read || !a.object_nid ||
        a.object_nid != a.embedded_nid || !value || value->absent || value->tag != 0x3701000d ||
        !value->object_named || value->object_nid != a.object_nid || !a.embedded.pc_read ||
        !a.embedded.subnodes_complete)
        reject("candidate.embedded_source");
}
// A method-6 object in an OST can be a complete compound document. Copy its
// streams, storage classes and state into the MSG storage without activating it.
void copy_object_tree(IStorage* from, IStorage* to, uint64_t& remaining, size_t& entries,
                      unsigned depth) {
    if (depth > 32)
        reject("candidate.ole_depth");
    STATSTG root{};
    checked(from->Stat(&root, STATFLAG_NONAME));
    checked(to->SetClass(root.clsid));
    checked(to->SetStateBits(root.grfStateBits, 0xffffffffu));
    ComPtr<IEnumSTATSTG> items;
    checked(from->EnumElements(0, nullptr, 0, &items));
    for (;;) {
        STATSTG s{};
        ULONG fetched = 0;
        auto hr = items->Next(1, &s, &fetched);
        checked(hr);
        if (!fetched)
            break;
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> name(s.pwcsName, CoTaskMemFree);
        if (!name || ++entries > 4096)
            reject("candidate.ole_directory");
        if (s.type == STGTY_STORAGE) {
            ComPtr<IStorage> child;
            checked(from->OpenStorage(name.get(), nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE,
                                      nullptr, 0, &child));
            auto dst = sub(to, name.get());
            copy_object_tree(child.Get(), dst.Get(), remaining, entries, depth + 1);
        } else if (s.type == STGTY_STREAM && s.cbSize.QuadPart <= remaining) {
            remaining -= s.cbSize.QuadPart;
            ComPtr<IStream> src;
            checked(
                from->OpenStream(name.get(), nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &src));
            auto dst = stream(to, name.get());
            ULARGE_INTEGER nr{}, nw{};
            checked(src->CopyTo(dst.Get(), s.cbSize, &nr, &nw));
            if (nr.QuadPart != s.cbSize.QuadPart || nw.QuadPart != nr.QuadPart)
                reject("candidate.ole_stream");
        } else
            reject("candidate.ole_directory");
    }
}
void write_ole_object(Writer& w, const SubsetAttachment& a, IStorage* target) {
    const uint64_t size = object_payload_size(a);
    if (!target || !a.pc_read || !a.payload_read || !a.object_form || !a.object_data_read ||
        a.embedded_read || !a.object_nid || size < 512 || size != a.object_ul_size ||
        !w.content.add(size))
        reject("candidate.ole_source");
    auto lb = Microsoft::WRL::Make<MappedStorage>(a.object_source, a.object_data);
    if (!lb)
        checked(E_OUTOFMEMORY);
    ComPtr<IStorage> src;
    checked(StgOpenStorageOnILockBytes(lb.Get(), nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, nullptr,
                                       0, &src));
    uint64_t remaining = size;
    size_t entries = 0;
    copy_object_tree(src.Get(), target, remaining, entries, 0);
}
// MS-OXMSG 2.2.2.1 / 2.4.1.2: each attached message has its own child
// storages and 24-byte header, while all levels share the root NameID map.
void write_embedded_message(Writer& w, const SubsetMessage& m, IStorage* storage,
                            const std::string& label, unsigned depth) {
    if (!depth || depth > 4)
        reject("candidate.embedded_depth");
    if (!m.pc_read || !m.subnodes_complete)
        reject("candidate.embedded_source");
    (void)require(m.values, 0x001a001f);
    if (m.recipients.size() > 2048 || m.attachments.size() > 2048)
        reject("candidate.object_limit");
    auto fields = message_fields(m, w.journal != nullptr);
    const bool retain_html =
        w.journal && (complete_html_fields(m, fields, true) || prop(m.values, 0x1013));
    auto properties = stream(storage, L"__properties_version1.0");
    reserve_displays(storage, m.values, fields);
    auto row_ids = local_numbers(m.recipients, 0x3000);
    auto attach_nos = local_numbers(m.attachments, 0x0e21);
    const bool row_keys = std::none_of(m.recipients.begin(), m.recipients.end(),
                                       [](const auto& row) { return prop(row.values, 0x0ff6); });
    const bool attach_keys =
        std::none_of(m.attachments.begin(), m.attachments.end(), [](const auto& a) {
            return prop(a.values, 0x0ff9) || prop(a.row_values, 0x0ff9);
        });
    std::set<uint32_t> source_rows;
    for (size_t j = 0; j < m.recipients.size(); ++j) {
        const auto& row = m.recipients[j];
        if (integer(require(row.values, 0x67f20003)) != row.row_id ||
            !source_rows.insert(row.row_id).second)
            reject("candidate.recipient_row_identity", 0x67f20003);
        auto target = sub(storage, L"__recip_version1.0_#" + hex(static_cast<uint32_t>(j)));
        Values extra;
        if (!prop(row.values, 0x3000))
            extra.push_back(number(0x30000003, row_ids[j]));
        if (row_keys) {
            const auto key = row.row_id;
            extra.push_back(generated(0x0ff60102, {uint8_t(key >> 24), uint8_t(key >> 16),
                                                   uint8_t(key >> 8), uint8_t(key)}));
        }
        w.object(target.Get(), row.values, extra, Bytes(8), Role::recipient,
                 label + "/recipient/" + std::to_string(j));
    }
    for (size_t j = 0; j < m.attachments.size(); ++j) {
        const auto& a = m.attachments[j];
        const auto method = integer(require(a.values, 0x37050003));
        const bool embedded = method == 5;
        if (embedded)
            require_embedded(a);
        else if (method != 6) {
            if (method != 1 || !a.pc_read || !a.payload_read || a.object_form)
                reject("candidate.attachment_method");
            (void)require(a.values, 0x37010102);
        }
        auto target = sub(storage, L"__attach_version1.0_#" + hex(static_cast<uint32_t>(j)),
                          w.journal != nullptr);
        Values extra;
        snapshot_access(a.values, extra);
        if (!prop(a.values, 0x340d))
            extra.push_back(number(0x340d0003, w.journal ? 0x00040e79 : 0x00040000));
        if (!prop(a.values, 0x0e21))
            extra.push_back(number(0x0e210003, attach_nos[j]));
        if (attach_keys) {
            Bytes key;
            add32(key, attach_nos[j]);
            extra.push_back(generated(0x0ff90102, std::move(key)));
        }
        if (!prop(a.values, 0x0ffe))
            extra.push_back(number(0x0ffe0003, 7));
        const auto child_label = label + "/attachment/" + std::to_string(j);
        auto child = w.object(target.Get(), a.values, extra, Bytes(8), Role::attachment,
                              child_label, 0, nullptr, embedded || method == 6 ? &a : nullptr);
        if (method == 6)
            write_ole_object(w, a, child.Get());
        else if (embedded) {
            if (!child)
                reject("candidate.embedded_source");
            write_embedded_message(w, a.embedded, child.Get(), child_label + "/message", depth + 1);
            child.Reset();
        }
        if (w.journal)
            checked(target->Commit(STGC_ONLYIFCURRENT));
    }
    Bytes header(8);
    const auto recipients = static_cast<uint32_t>(m.recipients.size());
    const auto attachments = static_cast<uint32_t>(m.attachments.size());
    for (auto n : {recipients, attachments, recipients, attachments})
        add32(header, n);
    w.object(storage, m.values, fields, std::move(header), Role::message, label,
             unsigned(terminate_display(m, 1)) | (unsigned(terminate_display(m, 2)) << 1) |
                 (unsigned(terminate_display(m, 3)) << 2),
             properties.Get(), nullptr, nullptr, retain_html);
}
} // namespace openmailstudio::msg::candidate_detail
