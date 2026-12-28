#pragma once
#include <cstring>
#include <filesystem>
#include <stdexcept>

#include "openmailstudio/msg/browse.h"
#include "openmailstudio/util/workspace.h"

namespace openmailstudio::cli {
// Session-only scratch. Fixed offsets refer to our own records, never to source bytes.
class CenterIndex {
    struct Header {
        uint64_t date, size;
        uint32_t folder, message, child, method, address_slot;
        uint32_t names, sender, address, subject;
        bool hidden, known, value, possible, from_row, mime, conflict;
    };
    std::vector<uint32_t> offsets{0};
    std::shared_ptr<const std::vector<std::string>> resolved;
    std::shared_ptr<util::Workspace> workspace;
    std::unique_ptr<util::SpillBuffer> records;
    uint64_t maximum = 0, limit = 0;

  public:
    void resolve(const msg::CenterPage& page) { resolved = page.resolved_addresses; }
    void open(uint64_t bytes, uint64_t disk = 512ull << 20) {
        maximum = std::min<uint64_t>(1000000, bytes / 48);
        limit = disk;
        workspace = std::make_shared<util::Workspace>(
            std::filesystem::temp_directory_path().wstring(), bytes / 2);
        workspace->monitor_pressure = true;
        records = std::make_unique<util::SpillBuffer>(workspace);
    }
    uint64_t resident() const {
        return workspace ? workspace->memory->used() + offsets.capacity() * 4 : 0;
    }
    uint64_t disk() const { return records && records->spilled() ? records->size() : 0; }
    size_t size() const { return offsets.size() - 1; }
    bool append(const msg::CenterEntry& e) {
        auto& a = e.file;
        Header h{e.date,
                 a.size,
                 e.folder,
                 e.message,
                 a.nid,
                 a.method,
                 e.address_slot,
                 uint32_t(a.name.size()),
                 uint32_t(e.sender.size()),
                 uint32_t(e.address.size()),
                 uint32_t(e.subject.size()),
                 a.hidden,
                 a.size_known,
                 a.by_value,
                 a.possible_inline,
                 a.name_from_row,
                 a.mime_from_row,
                 a.metadata_conflict};
        std::string s(reinterpret_cast<const char*>(&h), sizeof(h));
        s += a.name;
        s += e.sender;
        s += e.address;
        s += e.subject;
        s += a.state;
        if (size() >= maximum || records->size() + s.size() > limit)
            return false;
        if (records->size() + s.size() > workspace->memory->target() / 2 &&
            (!disk() || size() % 256 == 0)) {
            std::error_code ec;
            auto space = std::filesystem::space(workspace->directory, ec);
            if (ec || space.available < (disk() ? 0 : records->size()) + s.size() + (1 << 20))
                return false;
        }
        if (!records->append(util::ByteView(reinterpret_cast<const uint8_t*>(s.data()), s.size()))
                 .ok())
            return false;
        offsets.push_back(uint32_t(records->size()));
        return true;
    }
    msg::CenterEntry operator[](size_t index) const {
        auto start = offsets.at(index);
        std::string s(offsets.at(index + 1) - start, '\0');
        Header h{};
        if (s.size() < sizeof(h) ||
            !records->read_at(start, reinterpret_cast<uint8_t*>(s.data()), s.size()).ok())
            throw std::runtime_error("center.scratch");
        std::memcpy(&h, s.data(), sizeof(h));
        msg::CenterEntry e;
        e.folder = h.folder;
        e.message = h.message;
        e.date = h.date;
        auto& a = e.file;
        a.size = h.size;
        a.nid = h.child;
        a.method = h.method;
        a.hidden = h.hidden;
        a.size_known = h.known;
        a.by_value = h.value;
        a.possible_inline = h.possible;
        a.name_from_row = h.from_row;
        a.mime_from_row = h.mime;
        a.metadata_conflict = h.conflict;
        size_t p = sizeof(h);
        a.name = s.substr(p, h.names);
        p += h.names;
        e.sender = s.substr(p, h.sender);
        p += h.sender;
        e.address = s.substr(p, h.address);
        if (h.address_slot && resolved && h.address_slot < resolved->size())
            e.address = (*resolved)[h.address_slot];
        p += h.address;
        e.subject = s.substr(p, h.subject);
        p += h.subject;
        a.state = s.substr(p);
        return e;
    }
};
} // namespace openmailstudio::cli
