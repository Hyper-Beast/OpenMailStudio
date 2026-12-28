#include "browse_host.h"

#include <algorithm>
#include <chrono>
#include <psapi.h>

#include "worker_startup.h"

namespace ost2pst::gui {
BrowseHost::~BrowseHost() {
    stop();
}
void BrowseHost::notify() {
    if (window_ && !notified_.exchange(true))
        if (!PostMessageW(window_, kBrowseChanged, 0, 0))
            notified_ = false;
}
BrowseSnapshot BrowseHost::snapshot() {
    std::lock_guard lock(mutex_);
    notified_ = false;
    BrowseSnapshot result;
    result.running = state_.running;
    result.failure = state_.failure;
    result.replies.swap(state_.replies);
    return result;
}
void BrowseHost::memory_limit(uint64_t bytes) {
    std::lock_guard lock(mutex_);
    memory_limit_locked(bytes);
}
void BrowseHost::memory_limit_locked(uint64_t bytes) {
    memory_limit_ = std::clamp<uint64_t>(bytes, 512ull * 1024 * 1024, 1536ull * 1024 * 1024);
    if (!job_)
        return;
    PROCESS_MEMORY_COUNTERS_EX counters{};
    if (memory_limit_ < active_limit_ &&
        (!process_ ||
         !GetProcessMemoryInfo(process_, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                               sizeof(counters)) ||
         counters.PrivateUsage + 128ull * 1024 * 1024 > memory_limit_))
        return; // Defer unsafe reductions until the next mailbox open.
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.ProcessMemoryLimit = static_cast<SIZE_T>(memory_limit_);
    if (SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        active_limit_ = memory_limit_;
}
BrowseUsage BrowseHost::usage() {
    std::lock_guard lock(mutex_);
    PROCESS_MEMORY_COUNTERS_EX counters{};
    if (process_)
        GetProcessMemoryInfo(process_, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters));
    return {memory_limit_, job_ ? active_limit_ : memory_limit_, counters.PrivateUsage};
}
void BrowseHost::stop() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        if (process_)
            TerminateProcess(process_, ERROR_CANCELLED);
    }
    wake_.notify_all();
    monitor_.notify_one();
    if (thread_.joinable())
        thread_.join();
}
void BrowseHost::start(HWND window, const std::wstring& worker) {
    stop();
    {
        std::lock_guard lock(mutex_);
        window_ = window;
        stopping_ = false;
        state_ = {};
        client_ = {};
        commands_.clear();
        deferred_closes_.clear();
        deadlines_.clear();
        next_id_ = 0;
        notified_ = false;
        state_.running = true;
    }
    browse::Request hello;
    hello.op = "hello";
    send(hello);
    try {
        thread_ = std::thread(&BrowseHost::run, this, worker);
    } catch (const std::exception&) {
        {
            std::lock_guard lock(mutex_);
            state_.running = false;
            state_.failure = "launch";
            commands_.clear();
            deadlines_.clear();
        }
        notify();
    }
}
uint64_t BrowseHost::send(browse::Request r) {
    std::lock_guard lock(mutex_);
    return enqueue_locked(std::move(r));
}
bool BrowseHost::close_render(uint64_t generation, const std::string& snapshot, uint64_t token) {
    std::lock_guard lock(mutex_);
    browse::Request r;
    r.op = "render_close";
    r.generation = generation;
    r.snapshot = snapshot;
    r.token = token;
    if (deadlines_.size() < browse::kPending)
        return enqueue_locked(std::move(r)) != 0;
    // A reader can disappear before a slot opens. Keep cleanup on the shared worker.
    r.id = next_id_ + 1;
    if (stopping_ || !state_.running || !state_.failure.empty() ||
        deferred_closes_.size() >= browse::kPending ||
        !browse::decode_request(browse::encode(browse::request(r))))
        return false;
    deferred_closes_.push_back(std::move(r));
    return true;
}
uint64_t BrowseHost::unload_if_idle(uint64_t generation, const std::string& snapshot) {
    std::lock_guard lock(mutex_);
    if (!deadlines_.empty() || !state_.replies.empty() || !commands_.empty() ||
        !deferred_closes_.empty())
        return 0;
    browse::Request r;
    r.op = "unload";
    r.generation = generation;
    r.snapshot = snapshot;
    return enqueue_locked(std::move(r));
}
uint64_t BrowseHost::configure(unsigned threads, uint64_t worker_bytes) {
    std::lock_guard lock(mutex_);
    browse::Request r;
    r.op = "configure";
    r.decode_threads = threads;
    const auto id = enqueue_locked(std::move(r));
    // The pipe writer takes this mutex; the worker observes the effective job limit
    // when it receives configure. A rejected request must not change the current limit.
    if (id)
        memory_limit_locked(worker_bytes);
    return id;
}
uint64_t BrowseHost::enqueue_locked(browse::Request r) {
    if (stopping_ || !state_.running || !state_.failure.empty() ||
        commands_.size() >= browse::kPending)
        return 0;
    r.id = ++next_id_;
    if (r.op == "page" || r.op == "search_page" || (r.op == "export_prepare" && r.format != "pst"))
        r.progress = true;
    if (!client_.expect(r))
        return 0;
    commands_.push_back(browse::encode(browse::request(r)) + '\n');
    deadlines_[r.id] = GetTickCount64() + timeout_ms_;
    wake_.notify_one();
    monitor_.notify_one();
    return r.id;
}
void BrowseHost::run(std::wstring worker) {
    WorkerHandle out_read, out_write, err_write, in_read, in_write, process, primary, job;
    auto finish = [&](const char* failure) {
        {
            std::lock_guard lock(mutex_);
            process_ = nullptr;
            job_ = nullptr;
            active_limit_ = 0;
            state_.running = false;
            if (!stopping_ && failure)
                state_.failure = failure;
            commands_.clear();
            deferred_closes_.clear();
            deadlines_.clear();
        }
        notify();
    };
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    // Browse diagnostics are discarded. A sink also keeps a noisy worker from
    // blocking while the protocol reader is waiting for a line on stdout.
    err_write.value = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (err_write.value == INVALID_HANDLE_VALUE ||
        !CreatePipe(&out_read.value, &out_write.value, &sa, 256 * 1024) ||
        !CreatePipe(&in_read.value, &in_write.value, &sa, 256 * 1024) ||
        !SetHandleInformation(out_read.value, HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(in_write.value, HANDLE_FLAG_INHERIT, 0)) {
        finish("launch");
        return;
    }
    if (launch_suspended_worker(worker, quote_argument(worker) + L" --browse-worker", in_read.value,
                                out_write.value, err_write.value, process,
                                primary) != ERROR_SUCCESS) {
        finish("launch");
        return;
    }
    job.value = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    bool assigned = false;
    {
        std::lock_guard lock(mutex_);
        limits.ProcessMemoryLimit = static_cast<SIZE_T>(memory_limit_);
        assigned = job.value &&
                   SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits,
                                           sizeof(limits)) &&
                   AssignProcessToJobObject(job.value, process.value);
        if (assigned) {
            job_ = job.value;
            active_limit_ = memory_limit_;
        }
    }
    if (!assigned) {
        TerminateProcess(process.value, 1);
        WaitForSingleObject(process.value, INFINITE);
        finish("launch");
        return;
    }
    in_read.close();
    out_write.close();
    err_write.close();
    {
        std::lock_guard lock(mutex_);
        process_ = process.value;
        if (stopping_)
            TerminateProcess(process.value, ERROR_CANCELLED);
    }
    if (ResumeThread(primary.value) == static_cast<DWORD>(-1)) {
        TerminateProcess(process.value, 1);
        WaitForSingleObject(process.value, INFINITE);
        finish("launch");
        return;
    }
    const char* failure = nullptr;
    bool writing_done = false;
    auto fail = [&](const char* reason) {
        std::lock_guard lock(mutex_);
        if (!failure)
            failure = reason;
        monitor_.notify_one();
    };
    auto write_commands = [&] {
        for (;;) {
            std::string command_line;
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, [&] { return writing_done || stopping_ || !commands_.empty(); });
                if (writing_done || stopping_)
                    break;
                command_line = std::move(commands_.front());
                commands_.pop_front();
            }
            DWORD written = 0;
            if (!WriteFile(in_write.value, command_line.data(),
                           static_cast<DWORD>(command_line.size()), &written, nullptr) ||
                written != command_line.size()) {
                fail("pipe");
                break;
            }
        }
    };
    // Every search page depends on the previous response. A blocking reader
    // wakes on arrival without adding a Windows timer tick to each round trip.
    auto read_replies = [&]() -> const char* {
        std::string line;
        std::vector<char> buffer(65536);
        for (;;) {
            DWORD count = 0;
            if (!ReadFile(out_read.value, buffer.data(), static_cast<DWORD>(buffer.size()), &count,
                          nullptr) ||
                !count)
                return line.empty() ? "exit" : "protocol";
            for (DWORD i = 0; i < count; ++i) {
                if (buffer[i] != '\n') {
                    if (line.size() == kMaxJsonBytes)
                        return "protocol";
                    line += buffer[i];
                    continue;
                }
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                {
                    std::lock_guard lock(mutex_);
                    if (stopping_ || writing_done)
                        return "exit";
                    auto reply = client_.consume(line);
                    if (!reply)
                        return "protocol";
                    auto id = *reply->uint_at("id");
                    if (browse::bool_at(*reply, "done")) {
                        deadlines_.erase(id);
                        if (!stopping_ && !deferred_closes_.empty()) {
                            if (!enqueue_locked(std::move(deferred_closes_.front())))
                                return "protocol";
                            deferred_closes_.pop_front();
                        }
                        // The worker serves requests serially. A queued command gets its
                        // own full response interval when it becomes the first in line.
                        if (!deadlines_.empty())
                            deadlines_.begin()->second = GetTickCount64() + timeout_ms_;
                    } else {
                        deadlines_[id] = GetTickCount64() + timeout_ms_;
                        auto phase = reply->at("data")->string_at("phase");
                        if (phase == "list" || phase == "write") {
                            line.clear();
                            continue;
                        }
                    }
                    // Only the newest snapshot of an open request needs to reach the UI.
                    if (!state_.replies.empty() && state_.replies.back().uint_at("id") == id &&
                        !browse::bool_at(state_.replies.back(), "done"))
                        state_.replies.pop_back();
                    if (state_.replies.size() == 16)
                        return "protocol";
                    state_.replies.push_back(std::move(*reply));
                }
                line.clear();
                notify();
            }
        }
    };
    std::thread writer, reader;
    try {
        writer = std::thread(write_commands);
        reader = std::thread([&] {
            try {
                fail(read_replies());
            } catch (const std::exception&) {
                fail("protocol");
            }
        });
    } catch (const std::exception&) {
        fail("launch");
    }
    {
        std::unique_lock lock(mutex_);
        while (!stopping_ && !failure) {
            if (deadlines_.empty()) {
                monitor_.wait(lock);
                continue;
            }
            const auto now = GetTickCount64(), due = deadlines_.begin()->second;
            if (now >= due) {
                failure = "timeout";
                break;
            }
            monitor_.wait_for(lock, std::chrono::milliseconds(due - now));
        }
        writing_done = true;
    }
    // Terminating the private job closes the worker ends of both pipes. Never
    // hold mutex_ while joining a blocked reader or writer.
    wake_.notify_all();
    TerminateJobObject(job.value, ERROR_CANCELLED);
    WaitForSingleObject(process.value, INFINITE);
    if (reader.joinable())
        reader.join();
    if (writer.joinable())
        writer.join();
    finish(failure);
}
} // namespace ost2pst::gui
