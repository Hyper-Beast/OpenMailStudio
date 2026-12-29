// Opt-in synthetic stress fixture. No real mailbox data or 20 GiB in-memory image.
#pragma once
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "openmailstudio/ltp/layout.h"
#include "openmailstudio/util/crc32.h"
#include "openmailstudio/writer/content.h"

namespace scale_fixture {
using namespace openmailstudio;
constexpr uint32_t payload_bytes = 4u << 20;

// Counter-based data: every message and every aligned 8-byte word has its own seed.
struct Payload final : util::ByteSource {
    explicit Payload(uint32_t serial) : serial(serial) {}
    uint32_t serial;
    uint64_t size() const override { return payload_bytes; }
    util::Status read_at(uint64_t pos, uint8_t* out, size_t n) const override {
        if (pos > size() || n > size() - pos)
            return util::make_error(util::ErrorKind::kTruncated, "fixture.attachment", pos, n);
        while (n) {
            uint64_t word = (uint64_t(serial) << 32) + pos / 8 + 0x9e3779b97f4a7c15ull;
            word = (word ^ (word >> 30)) * 0xbf58476d1ce4e5b9ull;
            word = (word ^ (word >> 27)) * 0x94d049bb133111ebull;
            word ^= word >> 31;
            const size_t skip = pos % 8, take = std::min(n, 8 - skip);
            std::memcpy(out, reinterpret_cast<const uint8_t*>(&word) + skip, take);
            out += take;
            pos += take;
            n -= take;
        }
        return {};
    }
};

struct Plans final : writer::StoreBlockSource {
    writer::StorePlan all;
    void append(writer::ContentPlan plan) {
        auto& p = plan.plan;
        const uint64_t base = all.blocks.size();
        auto relocate = [&](const auto& self, auto& node) -> void {
            for (auto& b : node.data_blocks)
                b += base;
            for (auto& child : node.subnodes)
                self(self, child);
        };
        for (auto& node : p.nodes) {
            relocate(relocate, node);
            all.nodes.push_back(std::move(node));
        }
        for (auto& block : p.blocks)
            all.blocks.push_back(std::move(block));
        if (!p.rgnid.empty())
            all.rgnid = std::move(p.rgnid);
    }
    uint64_t count() const override { return all.blocks.size(); }
    util::Result<uint16_t> block_size(uint64_t i) const override {
        return static_cast<uint16_t>(all.blocks[i].size());
    }
    util::Status read_block(uint64_t i, uint8_t* out, size_t n) const override {
        const auto& b = all.blocks[i];
        if (b.source)
            return b.source->read_at(b.source_offset, out, n);
        if (n)
            std::memcpy(out, b.bytes.data(), n);
        return {};
    }
};
struct Rows final : writer::TcRowSource {
    std::vector<writer::TcRow> rows;
    uint64_t count() const override { return rows.size(); }
    util::Result<writer::TcRow> read(uint64_t i) const override { return rows.at(i); }
};
inline std::u16string digits(unsigned n) {
    const auto s = std::to_string(n);
    return std::u16string(s.begin(), s.end());
}
inline std::vector<uint8_t> text(const std::u16string& s) {
    const auto* ptr = reinterpret_cast<const uint8_t*>(s.data());
    return {ptr, ptr + 2 * s.size()};
}
inline util::Status generate(const std::wstring& path, writer::ContentMessage plain, int count,
                             bool conversion, int attached_count, bool with_name_map = false,
                             bool with_fai = false) {
    Plans plans;
    std::vector<writer::FolderSummary> folders;
    // A small attached tail exercises repair beyond the old node limit
    // without requiring hundreds of GiB of attachment data.
    auto attached = plain;
    plain.attachment_objects.clear();
    plain.attachments = {};
    if (attached_count) {
        auto& att = attached.attachment_objects.front();
        att.payload.clear();
        att.properties.push_back({0x0e20, 0x0003, {0, 0, 0x40, 0}});
    }
    uint32_t folder_index = 1027, item_index = 65536, associated_index = 32768;
    for (int serial = 1; serial <= count;) {
        writer::FolderSummary folder;
        folder.nid =
            static_cast<uint32_t>(ltp::make_nid(++folder_index, ltp::kNidTypeNormalFolder));
        folder.parent_nid = writer::kNidIpmsubtree;
        folder.name = u"Scale archive " + digits(folder_index - 1027);
        Rows rows;
        for (int n = 0; n < 256 && serial <= count; ++n, ++serial) {
            const bool dense = serial <= count - attached_count;
            auto& mail = dense ? plain : attached;
            for (auto& prop : mail.properties) {
                if (prop.prop_id == 0x0037)
                    prop.value = text(u"Scale message " + digits(serial));
                if (prop.prop_id == 0x1000)
                    prop.value = text(u"Synthetic recovery test message " + digits(serial));
                if (prop.prop_id == 0x0e07)
                    prop.value[0] = dense ? 1 : 0x11;
                if (prop.prop_id == 0x0e08)
                    prop.value = {0, 4, uint8_t(dense ? 0 : 0x40), 0};
            }
            if (!dense)
                mail.attachment_objects.front().payload_source = std::make_shared<Payload>(serial);
            auto item = writer::build_item_plan(
                mail,
                static_cast<uint32_t>(ltp::make_nid(++item_index, ltp::kNidTypeNormalMessage)),
                folder.nid, 0);
            if (!item.ok())
                return item.error();
            auto built = item.take();
            rows.rows.push_back(std::move(built.row));
            plans.append(std::move(built.content));
            ++folder.content_count;
        }
        Rows hidden;
        if (with_fai) {
            auto associated = writer::build_item_plan(
                plain,
                static_cast<uint32_t>(ltp::make_nid(++associated_index, ltp::kNidTypeAssocMessage)),
                folder.nid, 0);
            if (!associated.ok())
                return associated.error();
            auto built = associated.take();
            hidden.rows.push_back(std::move(built.row));
            plans.append(std::move(built.content));
        }
        writer::FolderPlanRequest req;
        req.folder = folder;
        req.normal_rows = &rows;
        if (with_fai)
            req.associated_rows = &hidden;
        auto result = writer::build_folder_plan(req, 0);
        if (!result.ok())
            return result.error();
        plans.append(result.take());
        folders.push_back(std::move(folder));
    }
    std::vector<writer::NamedProperty> names;
    if (conversion || with_name_map)
        names.push_back({u"Scale QA"});
    auto scaffold =
        writer::build_scaffold_plan(names, folders, folder_index, item_index, associated_index);
    if (!scaffold.ok())
        return scaffold.error();
    plans.append(scaffold.take());
    auto out = util::FileWriter::create_new(path);
    if (!out.ok())
        return out.error();
    auto file = out.take();
    auto emitted = writer::write_store_to(plans, plans.all.nodes, plans.all.rgnid, file);
    if (!emitted.ok())
        return emitted.error();
    if (conversion) {
        // Not a 4K Exchange cache. The two header CRCs cover different windows.
        std::array<uint8_t, 564> head{};
        auto read = file.read_at(0, head.data(), head.size());
        if (!read.ok())
            return read;
        head[9] = 'O';
        for (auto [at, end] : {std::pair{4u, 479u}, std::pair{524u, 524u}}) {
            auto crc = util::crc32({head.data() + 8, end - 8});
            std::memcpy(head.data() + at, &crc, 4);
        }
        auto update = util::write_all(file, 0, {head.data(), head.size()});
        if (!update.ok())
            return update;
    }
    std::printf("folders=%zu messages=%d attachment_bytes=%llu file_bytes=%llu\n", folders.size(),
                count, static_cast<unsigned long long>(uint64_t(attached_count) * payload_bytes),
                static_cast<unsigned long long>(emitted.value().file_bytes));
    return file.close();
}
} // namespace scale_fixture
