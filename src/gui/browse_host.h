#pragma once
#define NOMINMAX
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <windows.h>

#include "browse_protocol.h"
#include "viewer_resources.h"

namespace ost2pst::gui {
inline constexpr UINT kBrowseChanged = WM_APP + 21;
struct BrowseSnapshot {
    bool running = false;
    std::string failure;
    std::deque<Json> replies;
};
struct BrowseUsage {
    uint64_t desired = 0, limit = 0, committed = 0;
};
class BrowseHost {
  public:
    browse::SourceRouter sources;
    WorkspaceBudget budget;
    explicit BrowseHost(DWORD timeout_ms = 120000) : timeout_ms_(timeout_ms) {}
    ~BrowseHost();
    void start(HWND window, const std::wstring& worker);
    uint64_t send(browse::Request request);
    bool close_render(uint64_t generation, const std::string& snapshot, uint64_t token);
    // Recycle only a quiescent worker; otherwise the caller stops the whole job.
    uint64_t unload_if_idle(uint64_t generation, const std::string& snapshot);
    uint64_t configure(unsigned threads, uint64_t worker_bytes);
    void stop();
    BrowseSnapshot snapshot();
    void memory_limit(uint64_t bytes);
    BrowseUsage usage();

  private:
    std::mutex mutex_;
    std::condition_variable wake_, monitor_; // command writer and deadline monitor
    std::thread thread_;
    BrowseSnapshot state_;
    browse::Client client_;
    std::deque<std::string> commands_;
    std::deque<browse::Request> deferred_closes_;
    std::map<uint64_t, ULONGLONG> deadlines_;
    HANDLE process_ = nullptr;
    HANDLE job_ = nullptr; // borrowed under mutex from run's owned job
    uint64_t memory_limit_ = msg::viewer_limits::worker_commit, active_limit_ = 0;
    HWND window_ = nullptr;
    uint64_t next_id_ = 0;
    bool stopping_ = false;
    DWORD timeout_ms_;
    std::atomic<bool> notified_{false};
    void notify();
    uint64_t enqueue_locked(browse::Request request);
    void memory_limit_locked(uint64_t bytes);
    void run(std::wstring worker);
};
} // namespace ost2pst::gui
