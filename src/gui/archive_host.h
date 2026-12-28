#pragma once
#include "openmailstudio/util/windows_filename.h"

#include "archive_receipts.h"
#include "worker_startup.h"
#include "workspace_session.h"

namespace openmailstudio::gui::ws {
// Paths and the confirmed request are private to the window. Only display names,
// selection options and the worker's public summaries cross the WebView boundary.
class ArchiveHost {
    struct Owned {
        HANDLE h = nullptr;
        Owned() = default;
        Owned(const Owned&) = delete;
        void reset() {
            if (h && h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
            h = nullptr;
        }
        ~Owned() { reset(); }
    } process, input, output, group;
    ULONGLONG cancelDeadline = 0;
    std::vector<std::wstring> sources;
    std::wstring destination;
    std::vector<std::wstring> confirmedNames;
    Json confirmed;
    ArchiveReceipts receipts;
    Json previous, terminal, progress;
    std::string pending, action;
    bool invalid = false, picking = false;
    bool launch(const std::wstring& exe, const Json& config) {
        auto data = wire::encode(config) + "\n";
        if (data.size() > wire::kCommandBytes)
            return false;
        Owned childRead, childWrite, diagnostics;
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        if (!CreatePipe(&childRead.h, &input.h, &sa, DWORD(wire::kCommandBytes + 1)) ||
            !CreatePipe(&output.h, &childWrite.h, &sa, 65536) ||
            !SetHandleInformation(input.h, HANDLE_FLAG_INHERIT, 0) ||
            !SetHandleInformation(output.h, HANDLE_FLAG_INHERIT, 0))
            return false;
        diagnostics.h = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, &sa,
                                    OPEN_EXISTING, 0, nullptr);
        if (diagnostics.h == INVALID_HANDLE_VALUE)
            return false;
        WorkerStartup startup;
        if (!startup.prepare(childRead.h, childWrite.h, diagnostics.h))
            return false;
        auto cmd = L"\"" + exe + L"\" --archive-worker";
        if (!startup.launch_owned(exe, std::move(cmd), process.h, group.h))
            return false;
        DWORD sent = 0;
        return WriteFile(input.h, data.data(), DWORD(data.size()), &sent, nullptr) &&
               sent == data.size();
    }
    static Json error(const char* code) {
        auto result = wire::object();
        result.object = {{"event", wire::string("result")},
                         {"error", wire::string(code)},
                         {"exit", wire::number(1)}};
        return result;
    }
    Json poll() {
        DWORD count = 0, n = 0;
        bool exited = WaitForSingleObject(process.h, 0) == WAIT_OBJECT_0;
        while (PeekNamedPipe(output.h, nullptr, 0, nullptr, &count, nullptr) && count) {
            char buf[8192];
            if (!ReadFile(output.h, buf, std::min<DWORD>(sizeof buf, count), &n, nullptr) || !n) {
                invalid = true;
                break;
            }
            pending.append(buf, n);
            for (auto pos = pending.find('\n'); pos != pending.npos; pos = pending.find('\n')) {
                auto row = parse_json(pending.substr(0, pos));
                pending.erase(0, pos + 1);
                if (!row || row->uint_at("schema") != 1 || terminal.at("exit"))
                    invalid = true;
                else if (row->string_at("event") == "progress") {
                    if (action == "execute" && !receipts.observe(*row, confirmed))
                        invalid = true;
                    progress = std::move(*row);
                } else if (row->string_at("event") == "result")
                    terminal = std::move(*row);
                else
                    invalid = true;
            }
            if (pending.size() > kMaxJsonBytes) {
                invalid = true;
                pending.clear();
            }
        }
        if (!exited && cancelDeadline && GetTickCount64() >= cancelDeadline) {
            // Drain a normal terminal event first. A stuck child cannot keep
            // the window busy indefinitely after explicit cancellation.
            if (TerminateJobObject(group.h, ERROR_CANCELLED))
                cancelDeadline = 0;
        }
        if (!exited)
            return progress;
        DWORD code = 1;
        if (!GetExitCodeProcess(process.h, &code) || invalid)
            terminal = error("report");
        else if (action == "execute" && code != 0 && code != 3 && !receipts.rows.array.empty() &&
                 terminal.kind == Json::Kind::kNull)
            terminal = receipts.interrupted(confirmed);
        else if (code == ERROR_CANCELLED && terminal.kind == Json::Kind::kNull) {
            terminal = error(action == "execute" ? "worker_failed" : "canceled");
            if (action != "execute")
                terminal.object["exit"] = wire::number(4);
        } else if (!pending.empty() || terminal.uint_at("exit") != code)
            terminal = error("report");
        // Keep the directory identity on the native side of the preview handshake.
        auto destinationId = terminal.string_at("destinationId");
        terminal.object.erase("destinationId");
        if (action == "preview" && terminal.uint_at("exit") == 0) {
            auto volumes = terminal.at("volumes");
            confirmedNames.clear();
            if (volumes)
                for (auto& volume : volumes->array) {
                    auto name = wide(volume.string_at("name"));
                    if (name.empty() || name.find_first_of(L"<>:\"/\\|?*") != name.npos ||
                        std::any_of(name.begin(), name.end(),
                                    [](auto c) { return c < 32 || c == 127; }) ||
                        util::windows_device_name(name) ||
                        _wcsicmp(std::filesystem::path(name).extension().c_str(), L".pst"))
                        break;
                    confirmedNames.push_back(std::move(name));
                }
            if (destinationId.empty() || !volumes || confirmedNames.empty() ||
                confirmedNames.size() != volumes->array.size())
                terminal = error("report");
            else {
                confirmed = terminal;
                previous.object["digest"] = wire::string(confirmed.string_at("digest"));
                previous.object["destinationId"] = wire::string(std::move(destinationId));
            }
        }
        if (action == "execute" &&
            (code == 0 || code == 3 || terminal.uint_at("completed").value_or(0))) {
            auto folder = std::filesystem::path(destination).parent_path();
            if (!receipts.verify(confirmed, terminal, [&](size_t i) {
                    return (folder / confirmedNames.at(i)).wstring();
                }))
                terminal = error("report");
        }
        process.reset();
        group.reset();
        cancelDeadline = 0;
        input.reset();
        output.reset();
        return terminal;
    }
    Json names() const {
        auto result = wire::object(), list = wire::array();
        for (auto& path : sources)
            list.array.push_back(
                wire::string(utf8(std::filesystem::path(path).filename().wstring())));
        result.object["paths"] = std::move(list);
        result.object["output"] =
            wire::string(utf8(std::filesystem::path(destination).filename().wstring()));
        return result;
    }

  public:
    bool busy() {
        // The renderer can close before its last poll.
        // Drain canceled workers even if a large final response fills the pipe.
        if (process.h && (!input.h || WaitForSingleObject(process.h, 0) == WAIT_OBJECT_0))
            poll();
        return process.h || picking;
    }
    void cancel() {
        DWORD sent = 0;
        if (input.h) {
            cancelDeadline = GetTickCount64() + archiveCancelGraceMs;
            WriteFile(input.h, "!", 1, &sent, nullptr);
            input.reset();
        }
    }
    ~ArchiveHost() { cancel(); }
    Json handle(HWND hwnd, const std::wstring& exe, const Json& j) {
        auto op = j.string_at("action");
        if (op == "reset" && busy())
            return error("busy");
        if (process.h) {
            if (op == "cancel")
                cancel();
            return op == "poll" || op == "cancel" ? poll() : error("busy");
        }
        if (picking)
            return error("busy");
        if ((op == "poll" || op == "cancel") && terminal.at("exit"))
            return terminal;
        if (op == "reset") {
            confirmedNames.clear();
            confirmed = {};
            receipts = {};
            sources.clear();
            destination.clear();
            previous = {};
            terminal = {};
            return names();
        }
        if (op == "source" || op == "output") {
            const bool save = op == "output";
            std::vector<wchar_t> path(32768);
            OPENFILENAMEW f{};
            f.lStructSize = sizeof f;
            f.hwndOwner = hwnd;
            f.lpstrFile = path.data();
            f.nMaxFile = DWORD(path.size());
            f.lpstrFilter =
                !save && j.string_at("mode") == "select" ? L"OST\0*.ost\0\0" : L"PST\0*.pst\0\0";
            f.lpstrDefExt = save ? L"pst" : nullptr;
            f.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER | OFN_DONTADDTORECENT |
                      (save ? 0 : OFN_FILEMUSTEXIST);
            picking = true;
            bool ok = save ? GetSaveFileNameW(&f) : GetOpenFileNameW(&f);
            picking = false;
            if (ok) {
                previous = {};
                terminal = {};
                if (save)
                    destination = path.data();
                else {
                    if (j.string_at("mode") != "merge")
                        sources.clear();
                    if (sources.size() >= 64 ||
                        std::find(sources.begin(), sources.end(), path.data()) != sources.end())
                        return error("inputs");
                    sources.emplace_back(path.data());
                }
            }
            return names();
        }
        if (op == "report" && !destination.empty() && terminal.at("results") &&
            !terminal.at("results")->array.empty()) {
            auto folder = std::filesystem::path(destination).parent_path();
            ShellExecuteW(hwnd, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return names();
        }
        if (op == "preview" || op == "folders") {
            previous = wire::object();
            if (!j.at("options"))
                return error("options");
            auto paths = wire::array();
            for (auto& path : sources)
                paths.array.push_back(wire::string(utf8(path)));
            previous.object = {{"options", *j.at("options")},
                               {"paths", std::move(paths)},
                               {"output", wire::string(utf8(destination))},
                               {"resume", wire::boolean(wire::bool_at(j, "resume"))}};
        } else if (op != "execute" || previous.string_at("digest").empty() ||
                   j.string_at("digest") != previous.string_at("digest"))
            return error("plan.changed");
        previous.object["action"] = wire::string(op);
        if (op == "execute")
            previous.object["confirmedOnly"] = wire::boolean(wire::bool_at(j, "confirmedOnly"));
        action = op;
        pending.clear();
        terminal = {};
        receipts = {};
        invalid = false;
        progress = wire::object();
        progress.object["event"] = wire::string("progress");
        if (!launch(exe, previous)) {
            input.reset();
            output.reset();
            process.reset();
            group.reset();
            return error("worker");
        }
        if (op == "execute")
            previous = {};
        return progress;
    }
};
} // namespace openmailstudio::gui::ws
