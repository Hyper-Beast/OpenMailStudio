#include "workspace_session.h"

namespace ost2pst::gui::ws {
// A result preview borrows the parked reader without switching the main
// WebView to single-mailbox mode. Resume only after the child has detached.
void Session::finishWorkspacePreview() {
    if (!previewHit.id || opening || !views.empty() || !pending.empty() || fileBusy())
        return;
    previewHit = {};
    workspaceSource = 0;
    release("replacing");
    dashboard = true;
    multi.bind(window, worker, resources);
    multi.resume();
    reply(0, "workspace_return", multi.status(previewOffset));
}
bool Session::workspaceWriting() const {
    return multi.writing();
}
void Session::revokeWorkspace() {
    if (workspacePicker)
        reply(workspacePicker->uint_at("id").value_or(0), "canceled");
    workspacePicker.reset();
    multi.reset();
    stagedWorkspace = false;
    previewHit = {};
    dashboard = false;
    workspaceSource = 0;
}
void Session::workspaceDialog() {
    if (!workspacePicker)
        return;
    auto j = *workspacePicker;
    auto id = *j.uint_at("id");
    bool saving = j.string_at("action") == "save";
    std::wstring directory;
    std::vector<std::wstring> files;
    std::string status = "ok";
    if (saving) {
        status = choose_attachment_folder(window, directory);
    } else {
        std::vector<wchar_t> buf(65536);
        OPENFILENAMEW f{sizeof(f)};
        f.hwndOwner = window;
        f.lpstrFile = buf.data();
        f.nMaxFile = static_cast<DWORD>(buf.size());
        f.lpstrFilter = L"Outlook (*.ost;*.pst)\0*.ost;*.pst\0\0";
        f.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
                  OFN_DONTADDTORECENT | OFN_ALLOWMULTISELECT;
        if (!GetOpenFileNameW(&f))
            status = CommDlgExtendedError() ? "error" : "dismissed";
        else {
            std::filesystem::path first(buf.data());
            auto p = buf.data() + wcslen(buf.data()) + 1;
            if (!*p)
                files.push_back(first.wstring());
            else
                for (; *p; p += wcslen(p) + 1)
                    files.push_back((first / p).wstring());
        }
    }
    if (!workspacePicker || !IsWindow(window))
        return;
    workspacePicker.reset();
    if (status != "ok")
        return reply(id, status);
    try {
        bool ok = saving ? multi.extract(j, directory)
                         : multi.add(files, multi.valid(j) && wire::bool_at(j, "extend"));
        return reply(id, ok ? "ok" : "busy", multi.status(j.uint_at("offset").value_or(0)));
    } catch (const std::exception&) {
        return reply(id, "error");
    }
}
void Session::workspaceRequest(uint64_t id, const Json& j) {
    auto action = j.string_at("action");
    if (action == "query" && j.at("scope") && j.at("scope")->array.size() > multi.queryLimit)
        return reply(id, "workspace.resource_limit");
    if (workspacePicker || picking || opening || fileBusy() || resource_client || j.at("path") ||
        j.at("paths") || j.at("directory"))
        return reply(id, "busy");
    try {
        if (previewHit.id) {
            if (action == "list" || action == "page" || action == "sort" || action == "select" ||
                action == "visibility" || action == "clear_search") {
                if (!multi.command(j))
                    return reply(id, "stale");
                previewOffset = j.uint_at("offset").value_or(0);
                return reply(id, "ok", multi.status(previewOffset));
            }
            if (action == "preview" || action == "original") {
                auto hit = multi.locate(j);
                if (hit.id && hit.src == workspaceSource && !previewFile &&
                    (action == "original" || !multi.attachmentResults()))
                    return reply(id, openReader && openReader(static_cast<uint32_t>(hit.message),
                                                              j.string_at("lang"), wire::array())
                                         ? "ok"
                                         : "busy");
            }
            return reply(id, "busy");
        }
        if ((action == "enter" || action == "inspect") && !dashboard) {
            if (quickPreview || recovering || centerBatch)
                return reply(id, "busy");
            if (std::any_of(views.begin(), views.end(),
                            [](auto* view) { return !!IsWindow(view->window); }))
                return reply(id, "reader_open");
            if (!centerPending.empty())
                return reply(id, "center_pending");
            if (generation)
                multi.attach(sourcePath, generation, snapshot);
            // Viewing the source list does not need the shared worker. Keep the
            // single-mailbox reader until a workspace operation actually needs it.
            if (action == "inspect" && generation && !multi.waiting()) {
                stagedWorkspace = !workspaceSource;
                auto data = multi.status(j.uint_at("offset").value_or(0));
                data.object["retained"] = wire::boolean(true);
                return reply(id, "ok", std::move(data));
            }
            stagedWorkspace = false;
            release("replacing");
            workspaceSource = 0;
            dashboard = true;
            refresh_resources();
            multi.bind(window, worker, resources);
            multi.resume();
        } else if (!dashboard)
            return reply(id, "stale");
        else if (action == "leave") {
            if (multi.exporting())
                return reply(id, "busy");
            revokeWorkspace();
            primeWorker();
            return reply(id, "ok");
        } else if (action == "add" || action == "save") {
            if (multi.running() || (action == "save" && !multi.valid(j)) ||
                !PostMessageW(window, workspace_dialog, 0, 0))
                return reply(id, "busy");
            workspacePicker = j;
            return;
        } else if (action == "activate" || action == "preview" || action == "original") {
            auto source = WorkspaceResults::decimal(j.string_at("source"));
            auto s = multi.get(source);
            if (multi.exporting() || !multi.valid(j) || !s || s->ref.snapshot.empty() ||
                s->state == "invalid" || s->state == "error")
                return reply(id, "stale");
            auto hit = multi.locate(j);
            if (action == "activate" ? j.at("ref") != nullptr
                                     : (!hit.id || s->state == "active" || s->state == "queued" ||
                                        !hit.message || hit.message > UINT32_MAX))
                return reply(id, "stale");
            multi.readerLanguage = j.string_at("lang");
            if (multi.readerLanguage.size() > 32)
                return reply(id, "error");
            multi.park();
            previewHit = hit;
            previewFile = action == "preview" && multi.attachmentResults();
            previewOffset = j.uint_at("offset").value_or(0);
            workspaceSource = source;
            if (!hit.id)
                multi.foreground = source;
            dashboard = false;
            return startSource(id, s->path, false, false);
        } else if (!multi.command(j))
            return reply(id, "stale");
        reply(id, "ok", multi.status(j.uint_at("offset").value_or(0)));
    } catch (const std::exception&) {
        reply(id, "error");
    }
}
void Session::previewAttachment(uint64_t id, uint64_t job) {
    if (!centerEnabled || !previewHit.part || !chargeCenter(true))
        return reply(id, "error");
    wire::Request r;
    r.op = "center";
    r.generation = generation;
    r.snapshot = snapshot;
    r.args = wire::object();
    auto& a = r.args.object;
    if (job) {
        a["action"] = wire::string("open");
        a["job"] = wire::number(job);
        a["key"] = wire::number(1);
    } else {
        auto target = wire::object();
        target.object = {{"folder", wire::number(previewHit.folder)},
                         {"message", wire::number(previewHit.message)},
                         {"part", wire::number(previewHit.part)}};
        a["action"] = wire::string("start");
        a["workspaceHit"] = std::move(target);
    }
    auto req = submit(r);
    if (!req)
        return reply(id, "busy");
    if (!job)
        centerLease = host.sources.start(origin, wire::QueryKind::attachments, req);
    centerPending.insert(id);
    pending.emplace(req, id);
}
} // namespace ost2pst::gui::ws
