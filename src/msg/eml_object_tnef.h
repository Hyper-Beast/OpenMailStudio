#pragma once
#include <algorithm>
#include <cstring>
#include <set>

#include "openmailstudio/msg/message_export.h"

namespace openmailstudio::msg::eml_object {
// MS-OXTNEF 2.1.3: preserve Outlook item properties by identity, including
// recipient rows and embedded messages. Only called for archive object classes.
class Encoder {
    using Data = std::string;
    static constexpr size_t cap = 32u << 20;
    const ExportCancel& cancel;
    size_t charged = 0, records = 0;
    [[noreturn]] static void invalid() {
        throw util::make_error(util::ErrorKind::kUnsupported, "eml_export.object_tnef", 0);
    }
    void check() {
        if (cancel && cancel())
            throw util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
    }
    static void num(Data& d, uint32_t n, size_t width = 4) {
        for (size_t j = 0; j < width; ++j)
            d.push_back(char(n >> (8 * j)));
    }
    static uint32_t u32(const Data& d, size_t at) {
        if (at > d.size() || d.size() - at < 4)
            invalid();
        uint32_t n;
        std::memcpy(&n, d.data() + at, 4);
        return n;
    }
    static void pad(Data& d) { d.append((4 - d.size() % 4) % 4, 0); }
    static void sized(Data& d, std::string_view data) {
        num(d, static_cast<uint32_t>(data.size()));
        d.append(data);
        pad(d);
    }
    Data read(const SubsetValue& v) {
        if (!v.readable || v.byte_count() > cap - charged)
            invalid();
        charged += static_cast<size_t>(v.byte_count());
        Data d(static_cast<size_t>(v.byte_count()), 0);
        if (v.source) {
            auto s = v.source->read_at(0, reinterpret_cast<uint8_t*>(d.data()), d.size());
            if (!s.ok())
                throw s.error();
        } else if (!d.empty())
            std::memcpy(d.data(), v.bytes.data(), d.size());
        return d;
    }
    static void append_attr(Data& output, int level, uint32_t tag, const Data& value) {
        if (output.size() > cap || value.size() + 11 > cap - output.size())
            invalid();
        uint16_t sum = 0;
        for (unsigned char c : value)
            sum = uint16_t(sum + c);
        output.push_back(char(level));
        num(output, tag);
        num(output, static_cast<uint32_t>(value.size()));
        output += value;
        num(output, sum, 2);
    }
    static Data unicode(std::string_view bytes) {
        if (bytes.size() % 2)
            invalid();
        Data d(bytes);
        if (d.size() < 2 || d[d.size() - 2] || d.back())
            d.append(2, 0);
        return d;
    }
    Data properties(const std::vector<SubsetValue>& values, const SubsetAttachment* attachment,
                    unsigned depth) {
        Data d(4, 0);
        uint32_t count = 0;
        std::set<uint16_t> ids;
        for (const auto& v : values) {
            check();
            if (++records > 65536 || !ids.insert(v.prop_id).second)
                invalid();
            if (v.absent &&
                ((v.prop_type != 31 && !(attachment && v.tag == 0x37020102)) || v.byte_count()))
                invalid();
            num(d, v.tag);
            ++count;
            if (v.prop_id >= 0x8000) {
                if (!v.named || !v.guid_resolved || !v.name_resolved || v.guid.size() != 16)
                    invalid();
                d.append(reinterpret_cast<const char*>(v.guid.data()), 16);
                num(d, v.name_is_string ? 1 : 0);
                if (v.name_is_string)
                    sized(d, unicode({reinterpret_cast<const char*>(v.name.data()),
                                      v.name.size() * 2}));
                else
                    num(d, v.numeric_name);
            }
            Data x;
            if (v.tag == 0x3701000d && attachment && attachment->embedded_read &&
                attachment->object_form && v.object_named &&
                v.object_nid == attachment->embedded_nid) {
                // PR_ATTACH_DATA_OBJ: IID_IMessage followed by the attached TNEF message.
                const unsigned char iid[] = {7, 3, 2, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
                x.assign(reinterpret_cast<const char*>(iid), 16);
                x += message(attachment->embedded, depth + 1);
                num(d, 1);
                sized(d, x);
                continue;
            }
            if (!v.absent)
                x = read(v);
            const auto t = v.prop_type;
            if (t == 31 || t == 0x102 || t == 30) {
                if (t == 31)
                    x = unicode(x);
                if (t == 30 && (x.empty() || x.back()))
                    x.push_back(0);
                num(d, 1);
                sized(d, x);
            } else if (t == 0x1102 || t == 0x101f) {
                auto n = u32(x, 0);
                if (n > 4096 || n > (x.size() - 4) / 4)
                    invalid();
                num(d, n);
                size_t start = 4 + n * 4;
                for (uint32_t j = 0; j < n; ++j) {
                    size_t a = u32(x, 4 + 4 * j), z = j + 1 < n ? u32(x, 8 + 4 * j) : x.size();
                    if (a != start || z < a || z > x.size())
                        invalid();
                    std::string_view value(x.data() + a, z - a);
                    if (t == 0x101f)
                        sized(d, unicode(value));
                    else
                        sized(d, value);
                    start = z;
                }
                if (start != x.size())
                    invalid();
            } else if (t == 0x1003) {
                if (x.size() % 4 || x.size() / 4 > 4096)
                    invalid();
                num(d, static_cast<uint32_t>(x.size() / 4));
                d += x;
            } else {
                auto width = t == 2 || t == 11                                  ? 2u
                             : t == 3 || t == 4 || t == 10                      ? 4u
                             : t == 5 || t == 6 || t == 7 || t == 20 || t == 64 ? 8u
                             : t == 72                                          ? 16u
                                                                                : 0u;
                if (!width || (x.size() != width && !(width == 2 && x.size() == 4) &&
                               !(t == 11 && x.size() == 1)))
                    invalid();
                x.resize(width);
                d += x;
                pad(d);
            }
            if (d.size() > cap)
                invalid();
        }
        std::memcpy(d.data(), &count, 4);
        return d;
    }
    Data message(const SubsetMessage& m, unsigned depth) {
        if (depth > 4 || !m.pc_read || !m.subnodes_complete ||
            (m.recipient_table && !m.recipient_table_read) ||
            (m.attachment_table && !m.attachment_table_read))
            invalid();
        Data out;
        num(out, 0x223e9f78);
        num(out, 1, 2);
        Data version, cp;
        num(version, 0x10000);
        num(cp, 1252);
        num(cp, 0);
        append_attr(out, 1, 0x89006, version);
        append_attr(out, 1, 0x69007, cp);
        auto cls = std::find_if(m.values.begin(), m.values.end(),
                                [](auto& v) { return v.tag == 0x001a001f; });
        if (cls == m.values.end())
            invalid();
        auto wide = read(*cls);
        Data name;
        if (wide.empty() || wide.size() % 2 || wide.size() > 512)
            invalid();
        for (size_t j = 0; j < wide.size(); j += 2) {
            if (wide[j + 1] || wide[j] < 33 || wide[j] > 126)
                invalid();
            name += wide[j];
        }
        name += char(0);
        append_attr(out, 1, 0x78008, name);
        if (!m.recipients.empty()) {
            Data table;
            num(table, static_cast<uint32_t>(m.recipients.size()));
            for (const auto& row : m.recipients) {
                auto v = properties(row.values, nullptr, depth);
                if (v.size() > cap - table.size())
                    invalid();
                table += v;
            }
            append_attr(out, 1, 0x69004, table);
        }
        append_attr(out, 1, 0x69003, properties(m.values, nullptr, depth));
        for (const auto& a : m.attachments) {
            if (!a.pc_read || (!a.payload_read && !a.embedded_read) || a.object_data_read)
                invalid();
            Data rend;
            num(rend, 1, 2);
            num(rend, 0xffffffff);
            num(rend, 0, 2);
            num(rend, 0, 2);
            num(rend, 0);
            append_attr(out, 2, 0x69002, rend);
            append_attr(out, 2, 0x69005, properties(a.values, &a, depth));
        }
        return out;
    }

  public:
    explicit Encoder(const ExportCancel& c) : cancel(c) {}
    util::Result<Data> encode(const SubsetMessage& m) {
        try {
            return message(m, 0);
        } catch (const util::DataError& e) {
            return e;
        }
    }
};
} // namespace openmailstudio::msg::eml_object
