#pragma once
#include <atomic>
#include <cstdint>
#include <map>
#include <string>

namespace openmailstudio::gui::browse {
struct SourceRef {
    uint64_t id = 0, generation = 0, worker_generation = 0;
    std::string snapshot;
    bool operator==(const SourceRef&) const = default;
};
struct ItemRef {
    SourceRef source;
    uint32_t folder = 0, message = 0, attachment = 0;
    bool operator==(const ItemRef&) const = default;
};
enum class QueryKind { mail, attachments };

// STA-owned. The native source generation survives worker replacement and ID reuse.
class SourceRouter {
    struct Entry {
        SourceRef source;
        std::map<QueryKind, std::pair<uint64_t, uint64_t>> jobs;
    };
    std::map<uint64_t, Entry> sources_;
    static uint64_t issue() {
        static std::atomic<uint64_t> sequence{};
        return ++sequence;
    }

  public:
    SourceRef open(uint64_t generation, std::string snapshot) {
        SourceRef ref{issue(), 1, generation, std::move(snapshot)};
        sources_[ref.id].source = ref;
        return ref;
    }
    bool live(const SourceRef& ref) const {
        auto i = sources_.find(ref.id);
        return i != sources_.end() && i->second.source == ref;
    }
    SourceRef reopen(SourceRef ref, uint64_t generation, std::string snapshot) {
        if (!live(ref))
            return {};
        ++ref.generation;
        ref.worker_generation = generation;
        ref.snapshot = std::move(snapshot);
        sources_[ref.id] = {ref, {}};
        return ref;
    }
    void close(const SourceRef& ref) {
        if (live(ref))
            sources_.erase(ref.id);
    }
    uint64_t start(const SourceRef& ref, QueryKind kind, uint64_t request) {
        if (!live(ref) || !request)
            return 0;
        auto id = issue();
        sources_.at(ref.id).jobs[kind] = {id, request};
        return id;
    }
    uint64_t job(const SourceRef& ref, QueryKind kind, uint64_t request) const {
        if (!live(ref))
            return 0;
        auto& jobs = sources_.at(ref.id).jobs;
        auto i = jobs.find(kind);
        return i != jobs.end() && i->second.second == request ? i->second.first : 0;
    }
    bool matches(const SourceRef& ref, QueryKind kind, uint64_t id) const {
        if (!live(ref))
            return false;
        auto& jobs = sources_.at(ref.id).jobs;
        auto i = jobs.find(kind);
        return i != jobs.end() && i->second.first == id;
    }
    void cancel(const SourceRef& ref, uint64_t id) {
        if (live(ref))
            std::erase_if(sources_.at(ref.id).jobs, [&](auto& j) { return j.second.first == id; });
    }
};
} // namespace openmailstudio::gui::browse
