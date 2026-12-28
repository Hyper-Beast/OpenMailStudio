#include "process_host.h"

#include <array>
#include <filesystem>

#include "openmailstudio/util/output_directory.h"

#include "worker_startup.h"

namespace openmailstudio::gui {
ProcessHost::~ProcessHost() {
    stop();
    if (thread_.joinable())
        thread_.join();
}
void ProcessHost::notify() {
    // A single pending notification coalesces snapshots; terminal/error state stays in the reducer.
    if (window_ && !notification_pending_.exchange(true))
        if (!PostMessageW(window_, kWorkerChanged, 0, 0))
            notification_pending_ = false;
}
Snapshot ProcessHost::snapshot() {
    std::lock_guard lock(mutex_);
    notification_pending_ = false;
    return state_;
}
void ProcessHost::start(HWND window, uint64_t id, const std::wstring& worker,
                        const std::wstring& input, const std::wstring& output, bool resume,
                        bool outlook_compatibility) {
    if (thread_.joinable())
        thread_.join();
    {
        std::lock_guard lock(mutex_);
        state_ = {};
        state_.run = id;
        stop_requested_ = false;
        window_ = window;
        notification_pending_ = false;
    }
    try {
        util::OutputDirectory directory;
        const auto parent = std::filesystem::path(output).parent_path();
        if (parent.is_absolute() && !directory.open(parent.native(), true)) {
            {
                std::lock_guard lock(mutex_);
                state_.destination_changed = state_.finished = true;
            }
            notify();
            return;
        }
        thread_ = std::thread(&ProcessHost::run, this, worker, input, output, resume,
                              outlook_compatibility, std::move(directory));
    } catch (const std::exception&) {
        {
            std::lock_guard lock(mutex_);
            state_.finished = true;
            state_.launch_error = ERROR_NOT_ENOUGH_MEMORY;
        }
        notify();
    }
}
void ProcessHost::stop() {
    std::lock_guard lock(mutex_);
    stop_requested_ = true;
    if (process_ && !state_.session.terminal && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT &&
        TerminateProcess(process_, ERROR_CANCELLED))
        state_.stop_observed = true;
}
void ProcessHost::run(std::wstring worker, std::wstring input, std::wstring output, bool resume,
                      bool outlook_compatibility, util::OutputDirectory directory) {
    WorkerHandle out_read, out_write, err_read, err_write, null_input, process, main_thread, job;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    DWORD failure = 0;
    bool lost = false;
    auto changed = [&] { return !directory.selected().empty() && !directory.current(); };
    auto finish = [&] {
        {
            std::lock_guard lock(mutex_);
            process_ = nullptr;
        }
        // Do not block UI snapshots on a removable-volume report read.
        lost = lost || changed();
        auto report =
            !lost && state_.session.result && state_.session.result_exit == state_.exit_code
                ? read_report(output + L".report.json")
                : std::nullopt;
        lost = lost || (report && changed());
        {
            std::lock_guard lock(mutex_);
            state_.launch_error = failure;
            state_.destination_changed = lost;
            state_.verdict =
                lost ? Verdict::kFailed
                     : state_.session.finish(state_.exit_code, state_.stop_observed, report);
            state_.finished = true;
        }
        notify();
    };
    if (!CreatePipe(&out_read.value, &out_write.value, &sa, 0) ||
        !CreatePipe(&err_read.value, &err_write.value, &sa, 0) ||
        !SetHandleInformation(out_read.value, HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(err_read.value, HANDLE_FLAG_INHERIT, 0)) {
        failure = GetLastError();
        finish();
        return;
    }
    null_input.value = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                   OPEN_EXISTING, 0, nullptr);
    if (null_input.value == INVALID_HANDLE_VALUE) {
        failure = GetLastError();
        finish();
        return;
    }
    std::wstring command = quote_argument(worker) + L" --events-json " +
                           (outlook_compatibility ? L"--outlook-compatibility " : L"") +
                           (resume ? L"--resume " : L"") + quote_argument(input) + L" " +
                           quote_argument(output);
    failure = launch_suspended_worker(worker, std::move(command), null_input.value, out_write.value,
                                      err_write.value, process, main_thread);
    if (failure != ERROR_SUCCESS) {
        finish();
        return;
    }
    job.value = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job.value ||
        !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits,
                                 sizeof(limits)) ||
        !AssignProcessToJobObject(job.value, process.value)) {
        failure = GetLastError();
        TerminateProcess(process.value, 1);
        WaitForSingleObject(process.value, INFINITE);
        finish();
        return;
    }
    null_input.close();
    out_write.close();
    err_write.close();
    {
        std::lock_guard lock(mutex_);
        process_ = process.value;
        if (stop_requested_) {
            state_.stop_observed = TerminateProcess(process.value, 1223) != FALSE;
        }
    }
    lost = changed();
    if (lost || ResumeThread(main_thread.value) == static_cast<DWORD>(-1)) {
        if (!lost)
            failure = GetLastError();
        TerminateProcess(process.value, 1);
        WaitForSingleObject(process.value, INFINITE);
        finish();
        return;
    }
    auto drain_errors = [&] {
        std::array<char, 8192> buffer{};
        DWORD count;
        while (ReadFile(err_read.value, buffer.data(), static_cast<DWORD>(buffer.size()), &count,
                        nullptr) &&
               count) {
            std::lock_guard lock(mutex_);
            state_.diagnostics.append(buffer.data(), count);
            if (state_.diagnostics.size() > kMaxDiagnosticBytes) {
                state_.diagnostics.erase(0, state_.diagnostics.size() - kMaxDiagnosticBytes);
                state_.diagnostics_truncated = true;
            }
        }
    };
    // The stdout reader can be blocked even after a terminal record. Check
    // the selected drive and enforce a grace period on late stop requests
    // independently of progress events. Do not time out a healthy long run.
    auto supervise = [&] {
        ULONGLONG stopAt = 0;
        while (WaitForSingleObject(process.value, 100) == WAIT_TIMEOUT) {
            lost = lost || changed();
            std::lock_guard lock(mutex_);
            if (!lost && !stop_requested_)
                continue;
            if (state_.session.terminal) {
                if (!stopAt)
                    stopAt = GetTickCount64() + 5000;
                if (GetTickCount64() < stopAt)
                    continue;
            }
            if (TerminateProcess(process.value, ERROR_CANCELLED)) {
                state_.stop_observed = true;
                return;
            }
        }
    };
    std::thread errors, monitor;
    try {
        errors = std::thread(drain_errors);
        monitor = std::thread(supervise);
    } catch (const std::exception&) {
        failure = ERROR_NOT_ENOUGH_MEMORY;
        TerminateProcess(process.value, failure);
        WaitForSingleObject(process.value, INFINITE);
        if (errors.joinable())
            errors.join();
        finish();
        return;
    }
    std::array<char, 8192> buffer{};
    DWORD count;
    std::string line;
    bool discard = false;
    while (ReadFile(out_read.value, buffer.data(), static_cast<DWORD>(buffer.size()), &count,
                    nullptr) &&
           count) {
        for (DWORD i = 0; i < count; ++i) {
            if (buffer[i] == '\n') {
                if (!discard) {
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();
                    std::lock_guard lock(mutex_);
                    state_.session.consume(line);
                }
                line.clear();
                discard = false;
                notify();
            } else if (!discard) {
                line += buffer[i];
                if (line.size() > kMaxJsonBytes) {
                    std::lock_guard lock(mutex_);
                    state_.session.broken = true;
                    discard = true;
                    line.clear();
                }
            }
        }
    }
    {
        std::lock_guard lock(mutex_);
        if (!line.empty() || discard)
            state_.session.broken = true;
    }
    WaitForSingleObject(process.value, INFINITE);
    errors.join();
    monitor.join();
    {
        std::lock_guard lock(mutex_);
        GetExitCodeProcess(process.value, &state_.exit_code);
        process_ = nullptr;
    }
    finish();
}
std::wstring module_directory() {
    std::wstring path(32768, L'\0');
    const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!count || count == path.size())
        return {};
    path.resize(count);
    return std::filesystem::path(path).parent_path().wstring();
}
std::wstring worker_path() {
    const auto dir = std::filesystem::path(module_directory());
    const auto packaged = dir / L"engine" / L"openmailstudio-cli.exe";
    std::error_code ec;
    if (std::filesystem::is_regular_file(packaged, ec))
        return packaged.wstring();
    return (dir / L"openmailstudio-cli.exe").wstring();
}
} // namespace openmailstudio::gui
