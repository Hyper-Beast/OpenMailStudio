#pragma once
#include "openmailstudio/util/output_directory.h"

#include "conversion_prompt.h"
#include "localization.h"
#include "process_host.h"
#include "source_stamp.h"
#include "workspace_session.h"

namespace openmailstudio::gui::ws {
inline constexpr UINT conversion_dialog = WM_APP + 47;

// Separate OpenMailStudio window. Only this native owner holds paths, chooses destinations and starts a
// worker.
struct Conversion {
    HWND window{};
    std::wstring worker, source, output;
    std::optional<SourceStamp> inputStamp;
    std::optional<util::DirectoryStamp> outputStamp;
    std::string lang, phase = "conversion", error;
    bool running = false, stopping = false, closing = false, docked = false, resume = false;
    uint64_t run = 0, picking = 0, last = 0;
    enum class Dialog { source, destination, compatibility };
    Dialog dialog = Dialog::source;
    bool outlookCompatibility = false;
    int percent = -1;
    ProcessHost process;
    Snapshot snapshot;
    std::function<void(uint64_t, const std::string&, Json)> reply;
    std::function<void(Json)> dockStatus;

    Json summary() const {
        auto d = wire::object();
        d.object = {{"phase", wire::string(phase)}, {"docked", wire::boolean(docked)}};
        if (percent >= 0)
            d.object["percent"] = wire::number(percent);
        return d;
    }
    Json state() const {
        auto d = summary();
        d.object.emplace("lang", wire::string(lang));
        d.object.emplace("run", wire::number(run));
        d.object.emplace("source", wire::string(utf8(source)));
        d.object.emplace("output", wire::string(utf8(output)));
        d.object.emplace("error", wire::string(error));
        d.object.emplace("running", wire::boolean(running));
        d.object.emplace("stopping", wire::boolean(stopping));
        d.object.emplace("resume", wire::boolean(resume));
        d.object.emplace("outlook_compatibility", wire::boolean(outlookCompatibility));
        d.object.emplace("finished", wire::boolean(snapshot.finished));
        d.object.emplace("processed", wire::number(snapshot.session.counts.terminal));
        if (snapshot.finished && !snapshot.session.error_detail.empty())
            d.object["failure_detail"] = wire::string(snapshot.session.error_detail);
        if (accepted()) {
            const auto& report = snapshot.session.result->document;
            auto counts = wire::object();
            for (auto field :
                 {"converted_normal", "converted_fai", "skipped_corrupt", "skipped_unsupported",
                  "failed", "unknown_source_populations", "source_gaps"})
                if (auto n = report.uint_at(field))
                    counts.object[field] = wire::number(*n);
            d.object["outcomes"] = std::move(counts);
        }
        return d;
    }
    bool accepted() const {
        return snapshot.finished && snapshot.session.result &&
               (snapshot.verdict == Verdict::kComplete || snapshot.verdict == Verdict::kIncomplete);
    }
    void publish() {
        reply(0, "conversion", state());
        if (docked)
            dockStatus(summary());
    }
    void dock(bool hide) {
        docked = hide;
        ShowWindow(window, hide ? SW_HIDE : IsIconic(window) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(hide ? GetWindow(window, GW_OWNER) : GetLastActivePopup(window));
        dockStatus(summary());
    }
    static bool exists(const std::wstring& path) {
        return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    }
    bool recovery() const {
        return outputStamp && outputStamp->current() && exists(output + L".work");
    }
    void requestDialog(uint64_t id, Dialog kind) {
        dialog = kind;
        picking = id;
        if (!PostMessageW(window, conversion_dialog, 0, 0)) {
            picking = 0;
            reply(id, "error", wire::object());
        }
    }
    void pick() {
        const auto id = picking;
        if (!id)
            return;
        // Run the modal loop outside the WebView2 callback. The same pending
        // request guard as the file picker pins the source and owner window.
        if (dialog == Dialog::compatibility) {
            const auto enabled =
                confirm_outlook_compatibility(window, Strings({wide(lang)}, productName));
            if (picking != id || !IsWindow(window))
                return;
            picking = 0;
            outlookCompatibility = enabled;
            return reply(id, "ok", state());
        }
        const bool pickingSource = dialog == Dialog::source;
        std::vector<wchar_t> pathStorage(32768);
        auto* path = pathStorage.data();
        OPENFILENAMEW f{sizeof(f)};
        f.hwndOwner = window;
        f.lpstrFile = path;
        f.nMaxFile = 32768;
        std::wstring directory;
        if (!pickingSource) {
            const std::filesystem::path previous(output);
            const auto name =
                output.empty() ? recovery_pst_filename(source) : previous.filename().wstring();
            std::copy(name.begin(), name.end(), path);
            directory = previous.parent_path().wstring();
            if (!directory.empty())
                f.lpstrInitialDir = directory.c_str();
        }
        f.lpstrFilter =
            pickingSource ? L"Outlook OST (*.ost)\0*.ost\0\0" : L"Outlook PST (*.pst)\0*.pst\0\0";
        f.lpstrDefExt = pickingSource ? L"ost" : L"pst";
        f.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_EXPLORER |
                  (pickingSource ? OFN_FILEMUSTEXIST : OFN_NOTESTFILECREATE);
        const BOOL ok = pickingSource ? GetOpenFileNameW(&f) : GetSaveFileNameW(&f);
        if (picking != id || !IsWindow(window))
            return;
        picking = 0;
        if (!ok)
            return reply(id, CommDlgExtendedError() ? "error" : "dismissed", wire::object());
        selected(path, pickingSource);
        reply(id, "ok", state());
        publish();
    }
    void selected(const std::wstring& path, bool pickingSource) {
        const auto ext = std::filesystem::path(path).extension().wstring();
        error.clear();
        if (_wcsicmp(ext.c_str(), pickingSource ? L".ost" : L".pst"))
            error = pickingSource ? "invalid_source" : "invalid_destination";
        else {
            if (pickingSource) {
                auto stamp = SourceStamp::metadata(path, true);
                if (!stamp) {
                    error = "invalid_source";
                    return;
                }
                if (source != path || stamp != inputStamp) {
                    output.clear();
                    outputStamp.reset();
                    outlookCompatibility = false;
                }
                source = path;
                inputStamp = stamp;
            } else {
                auto stamp = util::DirectoryStamp::read(
                    std::filesystem::path(path).parent_path().native(), true);
                if (!stamp) {
                    error = "invalid_destination";
                    return;
                }
                output = path;
                outputStamp = std::move(stamp);
            }
            snapshot = {};
            phase = "conversion";
            percent = -1;
            resume = recovery();
        }
    }
    void changed() {
        auto next = process.snapshot();
        if (!running || next.run != run)
            return;
        snapshot = std::move(next);
        const auto& s = snapshot.session;
        percent = -1;
        if (snapshot.finished) {
            running = stopping = false;
            phase = snapshot.verdict == Verdict::kComplete     ? "complete"
                    : snapshot.verdict == Verdict::kIncomplete ? "incomplete"
                    : snapshot.verdict == Verdict::kStopped    ? "stopped"
                                                               : "failed";
            resume = phase != "complete" && recovery();
            if (phase == "failed")
                error = snapshot.destination_changed ? "destination_changed"
                        : snapshot.launch_error      ? "worker_missing"
                        : s.error_scope == "input"   ? "input_error"
                                                     : "operation_error";
        } else {
            phase = stopping ? "stopping" : "phase_" + s.phase;
            if (!stopping && s.phase == "items" && s.total.value_or(0))
                percent = std::min(100, static_cast<int>(100.L * s.counts.terminal / *s.total));
        }
        publish();
        if (closing && !running)
            PostMessageW(window, WM_CLOSE, 0, 0);
    }
    bool mayClose() {
        if (!running)
            return !picking;
        if (closing)
            return false;
        const auto requestedRun = run;
        const auto answer = confirm_stop_conversion(window, Strings({wide(lang)}, productName));
        // The modal loop dispatches worker notifications, including the final verdict.
        if (!answer || run != requestedRun || picking || closing)
            return false;
        if (!running)
            return true;
        closing = stopping = true;
        process.stop();
        phase = "stopping";
        percent = -1;
        publish();
        return false;
    }
    void receive(const Json& j) {
        const auto id = j.uint_at("id").value_or(0);
        if (id <= last || id > UINT32_MAX || j.object.size() != 2)
            return;
        last = id;
        auto op = j.string_at("op");
        if (op == "convert_info")
            return reply(id, "ok", state());
        if (op == "convert_report" && accepted()) {
            auto d = wire::object();
            d.object["report"] = snapshot.session.result->document;
            d.object["path"] = wire::string(utf8(output + L".report.json"));
            d.object["items"] = wire::string(utf8(output + L".items.jsonl"));
            return reply(id, "ok", std::move(d));
        }
        if (op == "convert_details") {
            auto d = wire::object();
            d.object["text"] =
                wire::string(snapshot.diagnostics + "\n" + snapshot.session.error_detail);
            return reply(id, "ok", std::move(d));
        }
        if (op == "convert_stop" && running) {
            stopping = true;
            phase = "stopping";
            percent = -1;
            process.stop();
            publish();
            return reply(id, "ok", state());
        }
        if (running || picking)
            return reply(id, "busy", wire::object());
        if (op == "convert_compatibility") {
            if (source.empty() || phase == "complete")
                return reply(id, "error", wire::object());
            if (outlookCompatibility) {
                outlookCompatibility = false;
                return reply(id, "ok", state());
            }
            return requestDialog(id, Dialog::compatibility);
        }
        if (op == "convert_source" || op == "convert_output")
            return requestDialog(id, op == "convert_source" ? Dialog::source : Dialog::destination);
        if (op != "convert_start" && op != "convert_resume")
            return reply(id, "error", wire::object());
        error.clear();
        std::error_code ec;
        if (source.empty() || !std::filesystem::is_regular_file(source, ec))
            error = "invalid_source";
        else if (!inputStamp || inputStamp != SourceStamp::metadata(source, true))
            error = "viewer_source_changed";
        else if (output.empty())
            error = "invalid_destination";
        else if (!outputStamp || !outputStamp->current())
            error = "destination_changed";
        else if (std::filesystem::equivalent(source, output, ec))
            error = "collision";
        else if (recovery() != (op == "convert_resume") ||
                 (!recovery() && (exists(output) || exists(output + L".report.json") ||
                                  exists(output + L".items.jsonl"))))
            error = "collision";
        if (error.empty()) {
            running = true;
            stopping = false;
            percent = -1;
            snapshot = {};
            phase = "phase_identity";
            process.start(window, ++run, worker, source, output, op == "convert_resume",
                          outlookCompatibility);
        } else
            resume = recovery();
        publish();
        reply(id, "ok", state());
    }
};
} // namespace openmailstudio::gui::ws
