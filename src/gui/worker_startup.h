#pragma once
#include <filesystem>
#include <string>
#include <utility>
#include <vector>
#include <windows.h>

namespace openmailstudio::gui {
// Owns one kernel handle. The UI only borrows worker/job handles under the host mutex.
class WorkerHandle {
  public:
    HANDLE value = nullptr;
    WorkerHandle() = default;
    WorkerHandle(const WorkerHandle&) = delete;
    WorkerHandle& operator=(const WorkerHandle&) = delete;
    ~WorkerHandle() { close(); }
    void close() {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
        value = nullptr;
    }
};
// Only these three pipes/handles may cross the process boundary.
class WorkerStartup {
  public:
    STARTUPINFOEXW info{};
    WorkerStartup() = default;
    WorkerStartup(const WorkerStartup&) = delete;
    WorkerStartup& operator=(const WorkerStartup&) = delete;
    ~WorkerStartup() {
        if (info.lpAttributeList)
            DeleteProcThreadAttributeList(info.lpAttributeList);
    }
    bool prepare(HANDLE in, HANDLE out, HANDLE err) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        if (!size || GetLastError() != ERROR_INSUFFICIENT_BUFFER)
            return false;
        storage.resize(size);
        auto list = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!list || !InitializeProcThreadAttributeList(list, 1, 0, &size))
            return false;
        info.lpAttributeList = list;
        info.StartupInfo.cb = sizeof(info);
        info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        info.StartupInfo.hStdInput = in;
        info.StartupInfo.hStdOutput = out;
        info.StartupInfo.hStdError = err;
        handles[0] = in;
        handles[1] = out;
        handles[2] = err;
        return UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                         sizeof(handles), nullptr, nullptr) != FALSE;
    }

    // Start only after the child is in the owner's private job. Neither a closed
    // window nor a crashed stdio host should leave a writer holding an output.
    bool launch_owned(const std::wstring& exe, std::wstring command, HANDLE& process,
                      HANDLE& group) {
        WorkerHandle job;
        job.value = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job.value || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation,
                                                   &limit, sizeof(limit)))
            return false;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE,
                            CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                            nullptr, nullptr, &info.StartupInfo, &pi))
            return false;
        WorkerHandle thread;
        thread.value = pi.hThread;
        if (!AssignProcessToJobObject(job.value, pi.hProcess) ||
            ResumeThread(pi.hThread) == DWORD(-1)) {
            TerminateProcess(pi.hProcess, ERROR_PROCESS_ABORTED);
            CloseHandle(pi.hProcess);
            return false;
        }
        process = pi.hProcess;
        group = std::exchange(job.value, nullptr);
        return true;
    }

  private:
    HANDLE handles[3]{};
    std::vector<unsigned char> storage;
};

// Return the launch error before releasing the temporary attribute list.
inline DWORD launch_suspended_worker(const std::wstring& worker, std::wstring command, HANDLE in,
                                     HANDLE out, HANDLE err, WorkerHandle& process,
                                     WorkerHandle& primary) {
    WorkerStartup startup;
    PROCESS_INFORMATION info{};
    if (!startup.prepare(in, out, err) ||
        !CreateProcessW(worker.c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                        std::filesystem::path(worker).parent_path().c_str(),
                        &startup.info.StartupInfo, &info))
        return GetLastError();
    process.value = info.hProcess;
    primary.value = info.hThread;
    return ERROR_SUCCESS;
}
} // namespace openmailstudio::gui
