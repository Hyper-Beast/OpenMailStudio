#pragma once
#include "openmailstudio/msg/msg_candidate.h"
#define NOMINMAX
#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <objbase.h>
#include <set>
#include <span>
#include <windows.h>
#include <wrl/client.h>

#include "openmailstudio/msg/body_text.h"
#include "openmailstudio/util/crc32.h"
#include "export_content_budget.h"

namespace openmailstudio::msg::candidate_detail {
using Microsoft::WRL::ComPtr;
using Bytes = std::vector<uint8_t>;
inline constexpr DWORD mode = STGM_READWRITE | STGM_SHARE_EXCLUSIVE;
inline constexpr size_t max_object_properties = 4096;
inline constexpr size_t max_item_properties = kExportMetadataBytes / kSubsetValueWorkspaceBytes;
inline constexpr size_t max_multi_string_members = 4096;
inline constexpr uint64_t max_property_bytes = 16ull
                                               << 20; // Excludes by-value attachment payloads.
using Values = std::vector<SubsetValue>;
enum class Role { message, recipient, attachment };
[[noreturn]] void reject(const char* field, uint32_t tag = 0);
void checked(HRESULT hr);
void add32(Bytes& b, uint32_t x);
std::wstring hex(uint32_t x);
ComPtr<IStorage> sub(IStorage* st, const std::wstring& name, bool transacted = false);
ComPtr<IStream> stream(IStorage* st, const std::wstring& name, bool replace = false);
void write(IStream* s, const uint8_t* data, size_t size);
void put(IStorage* s, const std::wstring& name, const Bytes& bytes);
void get(const SubsetValue& v, size_t off, uint8_t* dst, size_t n);
const SubsetValue& require(const std::vector<SubsetValue>& vs, uint32_t tag);
const SubsetValue* prop(const Values& vs, uint16_t id);
bool class_is(const SubsetValue& cls, std::u16string_view value, bool allow_terminator = false);
bool meeting_source(const SubsetMessage& m);
SubsetValue generated(uint32_t tag, Bytes data);
SubsetValue number(uint32_t tag, uint32_t val);
uint32_t integer(const SubsetValue& v);
template <class Rows> std::vector<uint32_t> local_numbers(const Rows& rows, uint16_t id) {
    std::set<uint32_t> used;
    for (const auto& row : rows)
        if (auto v = prop(row.values, id)) {
            if (v->absent)
                continue;
            if (!used.insert(integer(*v)).second)
                reject("candidate.duplicate_object_number", v->tag);
        }
    std::vector<uint32_t> numbers;
    uint32_t next = 0;
    for (const auto& row : rows) {
        if (auto v = prop(row.values, id); v && !v->absent)
            numbers.push_back(integer(*v));
        else {
            while (used.contains(next))
                ++next;
            numbers.push_back(next++);
        }
    }
    return numbers;
}
// [MS-PST] 2.5.3.1.1.1 / [MS-OXCMSG] 2.2.1.10: use an explicitly encoded
// prefix length, or a subject with no colon and no prefix property. Never infer
// a localized prefix from a display string. Empty derived strings stay unset.
void subject_fields(const Values& vs, Values& out, bool outlook);
void meeting_subject(const Values& vs, const SubsetValue* topic, Values& fields);
void snapshot_access(const Values& source, Values& extra);
Values message_fields(const SubsetMessage& m, bool outlook, bool pst_body = false);
bool complete_html_fields(const SubsetMessage& m, Values& fields, bool embedded = false);
bool additional_mail_class(const SubsetValue& cls);
bool terminate_display(const SubsetMessage& m, unsigned wanted);
bool cached_exchange(const MessageExportView& view, const Values& values);
bool cached_sync_row(const MessageExportView& view);
std::optional<SubsetValue> export_correlator(const SubsetMessage& m, uint16_t id);
SubsetValue account_field(uint16_t id, size_t slot, Bytes bytes);
bool exchange_account_fields(const MessageExportView& view, const Values& source, Values& extra);
unsigned apply_bound_account(const MessageExportView& view, const Values& source, Values& fields,
                             const MsgAccountValues& account);
void write_value_range(IStream* out, const SubsetValue& v, size_t start, size_t end,
                       bool terminate);
void write_value(IStream* out, const SubsetValue& v, size_t skip, bool terminate);
uint32_t write_multi_variable(IStorage* st, const SubsetValue& v, uint32_t tag,
                              size_t& member_total);
void reserve_displays(IStorage* storage, const Values& pc, const Values& computed);
struct Names {
    std::map<std::tuple<Bytes, bool, uint32_t, std::u16string>, uint16_t> names;
    std::map<Bytes, uint16_t> groups;
    Bytes guids, entries, strings;
    std::map<uint32_t, Bytes> buckets;
    // In comparison mode create each stream when its namespace first exists.
    // Keep only the three forward streams and at most 31 reverse streams open.
    IStorage* mapping = nullptr;
    std::array<ComPtr<IStream>, 3> forward;
    std::map<uint32_t, ComPtr<IStream>> reverse;
    void start(IStorage* st) {
        mapping = st;
        for (unsigned i = 0; i < forward.size(); ++i)
            forward[i] = stream(st, L"__substg1.0_" + hex(((2u + i) << 16) | 0x0102));
    }
    uint16_t id(const SubsetValue& v) {
        if (v.prop_id < 0x8000)
            return v.prop_id;
        if (!v.named || !v.name_resolved || !v.guid_resolved || v.guid.size() != 16 ||
            v.name.size() > 2048)
            reject("candidate.named_identity", v.tag);
        auto key = std::make_tuple(v.guid, v.name_is_string, v.name_is_string ? 0 : v.numeric_name,
                                   v.name_is_string ? v.name : u"");
        if (auto it = names.find(key); it != names.end())
            return uint16_t(0x8000 + it->second);
        if (names.size() >= 512)
            reject("candidate.named_limit");
        uint16_t i = uint16_t(names.size());
        names.emplace(key, i);
        uint16_t g = 0;
        const Bytes mapi{0x28, 3, 2, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
        auto public_strings = mapi;
        public_strings[0] = 0x29;
        if (v.guid == mapi)
            g = 1;
        else if (v.guid == public_strings)
            g = 2;
        else {
            auto [it, fresh] = groups.try_emplace(v.guid, uint16_t(3 + groups.size()));
            g = it->second;
            if (fresh)
                guids.insert(guids.end(), v.guid.begin(), v.guid.end());
        }
        uint32_t name = v.numeric_name, hash = name;
        if (v.name_is_string) {
            if (v.name.empty())
                reject("candidate.empty_name", v.tag);
            name = static_cast<uint32_t>(strings.size());
            Bytes utf;
            for (auto c : v.name) {
                utf.push_back(uint8_t(c));
                utf.push_back(uint8_t(c >> 8));
            }
            add32(strings, static_cast<uint32_t>(utf.size()));
            strings.insert(strings.end(), utf.begin(), utf.end());
            while (strings.size() % 4)
                strings.push_back(0);
            hash = util::crc32(util::ByteView(utf.data(), utf.size()));
        }
        uint32_t word = (g << 1) | uint32_t(v.name_is_string), packed = (uint32_t(i) << 16) | word;
        add32(entries, name);
        add32(entries, packed);
        const auto bucket_id = 0x1000 + ((hash ^ word) % 0x1f);
        auto [it, fresh] = buckets.try_emplace(bucket_id);
        if (fresh && mapping)
            reverse.emplace(bucket_id,
                            stream(mapping, L"__substg1.0_" + hex(bucket_id << 16 | 0x0102)));
        auto& bucket = it->second;
        add32(bucket, hash);
        add32(bucket, packed);
        return uint16_t(0x8000 + i);
    }
    void emit(IStorage* st) {
        if (mapping) {
            auto flush = [](ComPtr<IStream>& target, const Bytes& data) {
                write(target.Get(), data.data(), data.size());
                target.Reset();
            };
            flush(forward[0], guids);
            flush(forward[1], entries);
            flush(forward[2], strings);
            for (auto& [id, s] : reverse) {
                const auto& b = buckets.at(id);
                write(s.Get(), b.data(), b.size());
            }
            reverse.clear();
            mapping = nullptr;
            return;
        }
        put(st, L"__substg1.0_00020102", guids);
        put(st, L"__substg1.0_00030102", entries);
        put(st, L"__substg1.0_00040102", strings);
        for (auto& [id, b] : buckets)
            put(st, L"__substg1.0_" + hex(id << 16 | 0x0102), b);
    }
};
// Width was checked when the entry was admitted. Preserve UTF-16 validation across
// chunk boundaries for both ordinary and deferred streams.
struct Writer {
    Names names;
    bool partial;
    std::vector<std::string>& omitted;
    std::vector<std::string>* journal;
    bool omit_sent_folder;
    ExportContentBudget content;
    uint64_t property_bytes = 0;
    size_t count = 0;
    size_t multi_string_members = 0;
    FILETIME now{};
    bool preserve_times = false;
    bool cached_store = false;
    bool synchronized_store = false;
    ComPtr<IStorage> object(IStorage* st, const Values& values, const Values& extra, Bytes header,
                            Role role, const std::string& label, unsigned display_mask = 0,
                            IStream* precreated = nullptr,
                            const SubsetAttachment* embedded_owner = nullptr,
                            const SubsetValue* projected_pc = nullptr, bool retain_html = false);
};
void require_embedded(const SubsetAttachment& a);
void write_ole_object(Writer& w, const SubsetAttachment& a, IStorage* target);
void write_embedded_message(Writer& w, const SubsetMessage& m, IStorage* storage,
                            const std::string& label, unsigned depth);
} // namespace openmailstudio::msg::candidate_detail
