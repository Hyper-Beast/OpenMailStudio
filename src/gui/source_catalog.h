#pragma once
#include <optional>

#include "openmailstudio/util/sha256.h"
#include "openmailstudio/util/win32_path.h"

#include "source_router.h"
#include "viewer_resources.h"

namespace openmailstudio::gui::browse {
// Owned by one scheduler. A visitor borrows a single pinned reader, never an index or path.
class SourceCatalog {
    struct Entry {
        std::wstring path;
        SourceRef ref;
        uint64_t bytes;
        bool invalid = false;
    };
    SourceRouter router;
    WorkspaceBudget& pool;
    std::map<uint64_t, Entry> sources;
    std::optional<util::FileReader> reader;
    uint64_t active = 0;
    uint64_t peakActive = 0;
    bool borrowed = false;
    static util::DataError error(const char* field) {
        return util::make_error(util::ErrorKind::kBadField, field, 0);
    }

  public:
    explicit SourceCatalog(WorkspaceBudget& budget) : pool(budget) {}
    SourceCatalog(const SourceCatalog&) = delete;
    ~SourceCatalog() { suspend(); }
    uint64_t peak() const { return peakActive; }
    // For a remote reader the browse worker owns the stable handle and computes
    // the digest. Register its verified identity without rereading the mailbox.
    SourceRef registerReader(const std::wstring& path, uint64_t generation,
                             const std::string& digest) {
        auto ref = router.open(generation, digest);
        sources.emplace(ref.id, Entry{path, ref, 0});
        return ref;
    }
    SourceRef rebind(uint64_t id, uint64_t generation, const std::string& digest) {
        auto it = sources.find(id);
        if (it == sources.end() || it->second.invalid)
            return {};
        auto& e = it->second;
        if (digest.empty() || (!e.ref.snapshot.empty() && e.ref.snapshot != digest)) {
            e.invalid = true;
            return {};
        }
        return e.ref = router.reopen(e.ref, generation, digest);
    }
    util::Result<SourceRef> open(const std::wstring& path, const util::HashCheckpoint& check = {}) {
        if (active)
            return error("catalog.busy");
        auto file = util::FileReader::open_stable(util::win32_path(path));
        if (!file.ok())
            return file.error();
        auto hash = util::sha256_file(file.value(), check);
        if (!hash.ok())
            return hash.error();
        auto ref = router.open(1, util::sha256_hex(hash.value()));
        sources.emplace(ref.id, Entry{path, ref, file.value().size()});
        return ref;
    }
    bool suspend() {
        if (borrowed)
            return false;
        if (active) {
            reader.reset();
            pool.release(active, 1);
            auto& e = sources.at(active);
            e.ref = router.reopen(e.ref, e.ref.worker_generation + 1, e.ref.snapshot);
            active = 0;
        }
        return true;
    }
    bool close(uint64_t id) {
        if (active == id && !suspend())
            return false;
        if (auto i = sources.find(id); i != sources.end()) {
            router.close(i->second.ref);
            sources.erase(i);
        }
        return true;
    }
    template <class Fn>
    util::Status visit(uint64_t id, ResourceLease demand, Fn fn,
                       const util::HashCheckpoint& check = {}) {
        if (active || !sources.contains(id) || sources.at(id).invalid)
            return error("catalog.unavailable");
        if (!pool.acquire(id, 1, demand))
            return error("catalog.capacity");
        active = id;
        peakActive = std::max(peakActive, pool.usage().heavy);
        borrowed = true;
        struct Guard {
            SourceCatalog& owner;
            ~Guard() {
                owner.borrowed = false;
                owner.suspend();
            }
        } guard{*this};
        auto& e = sources.at(id);
        auto file = util::FileReader::open_stable(util::win32_path(e.path));
        if (!file.ok())
            return file.error();
        reader.emplace(file.take());
        auto digest = util::sha256_file(*reader, check);
        if (!digest.ok())
            return digest.error();
        if (reader->size() != e.bytes || util::sha256_hex(digest.value()) != e.ref.snapshot) {
            e.invalid = true;
            return error("catalog.changed");
        }
        return fn(e.ref, std::as_const(*reader));
    }
};
} // namespace openmailstudio::gui::browse
