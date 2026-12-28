#pragma once
#include <algorithm>
#include <cstdint>
#include <map>

namespace ost2pst::gui {
struct ResourceLease {
    uint64_t memory = 0, threads = 0, heavy = 0, scratch = 0;
};
class WorkspaceBudget {
    std::map<std::pair<uint64_t, uint64_t>, ResourceLease> leases;
    ResourceLease limit;
    bool pending = false;

  public:
    void configure(ResourceLease value, bool deferred) {
        limit = value;
        pending = deferred;
    }
    ResourceLease usage() const {
        ResourceLease sum;
        for (auto& [key, r] : leases) {
            sum.memory += r.memory;
            sum.threads += r.threads;
            sum.heavy += r.heavy;
            sum.scratch += r.scratch;
        }
        return sum;
    }
    bool acquire(uint64_t source, uint64_t job, ResourceLease r) {
        if (!source || pending || leases.contains({source, job}))
            return false;
        auto used = usage();
        auto fits = [](uint64_t n, uint64_t x, uint64_t cap) { return n <= cap && x <= cap - n; };
        if (!fits(used.memory, r.memory, limit.memory) ||
            !fits(used.threads, r.threads, limit.threads) ||
            !fits(used.heavy, r.heavy, limit.heavy) ||
            !fits(used.scratch, r.scratch, limit.scratch))
            return false;
        leases.emplace(std::make_pair(source, job), r);
        return true;
    }
    void release(uint64_t source, uint64_t job) { leases.erase({source, job}); }
    void release_source(uint64_t source) {
        std::erase_if(leases, [=](auto& p) { return p.first.first == source; });
    }
};
inline constexpr bool valid_resource_share(uint64_t percent) {
    return percent == 25 || percent == 50 || percent == 75;
}
struct ViewerResources {
    uint64_t memory = 0;
    unsigned threads = 1;
};
inline ViewerResources viewer_resources(uint64_t available, unsigned logical,
                                        unsigned memory_percent = 25, unsigned cpu_percent = 50) {
    constexpr uint64_t mib = 1024 * 1024;
    // Cap workstation defaults; retain headroom for WebView, the host and the OS.
    auto share = available / 100 * memory_percent + available % 100 * memory_percent / 100;
    auto memory = std::clamp(share, 512 * mib, 1536 * mib);
    return {memory / mib * mib, std::clamp(logical * cpu_percent / 100, 1u, 8u)};
}
} // namespace ost2pst::gui
