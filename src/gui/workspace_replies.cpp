#include "workspace_session.h"

namespace ost2pst::gui::ws {
void Session::pump() {
    if (dashboard) {
        if (multi.running())
            multi.pump();
        return;
    }
    auto updates = host.snapshot();
    if (!updates.failure.empty()) {
        if (priming != Priming::none) {
            // No source was chosen. A later open can start a fresh worker.
            priming = Priming::none;
            canExportEml = false;
            host.stop();
            unloaded();
        } else if (generation || opening)
            release("worker_failed");
        return;
    }
    for (auto& result : updates.replies) {
        if (auto d = result.at("data"); d && d->string_at("code") == "browse.source_changed") {
            release("source_changed");
            return;
        }
        if (auto it = routes.find(*result.uint_at("id")); it != routes.end()) {
            auto* owner = it->second;
            if (wire::bool_at(result, "done"))
                routes.erase(it);
            owner->process(result);
        } else
            process(result);
        if (dashboard)
            return;
    }
    for (auto* view : views)
        view->advance();
    advance();
}
void Session::advance() {
    next_chunk();
    body.pump();
}
void Session::process(Json& result) {
    // One reply, exclusively routed by the worker's monotonic request id.
    if (body.receive(result))
        return;
    auto op = result.string_at("op"), status = result.string_at("status");
    Json data = std::move(result.object.at("data"));
    if (op == "unload" && result.uint_at("id") == unloadRequest) {
        if (status != "ok")
            release("worker_failed");
        else
            unloaded();
        return;
    }
    if (op == "export_prepare" || op == "export_commit" || op == "export_abort") {
        if (data.string_at("code") == "browse.source_changed") {
            release("source_changed");
            return;
        }
        if (op == "export_abort")
            return;
        if (!mailExport.id || result.uint_at("id") != mailExport.request) {
            if (op == "export_prepare" && status == "ok")
                abort_mail_export(*data.uint_at("token"));
            return;
        }
        auto id = mailExport.id;
        if (status == "progress") {
            reply(id, status, std::move(data));
            return;
        }
        if (status != "ok") {
            if (batch.tree && mailExport.batch && mailExport.nid && status != "canceled" &&
                data.string_at("code") != "browse.canceled" &&
                !batch.folders.record_failure(mailExport.nid, batch.subject,
                                              data.string_at("code")) &&
                data.string_at("kind") != "io") {
                data.object["code"] = wire::string("export.report_write");
                data.object["kind"] = wire::string("io");
            }
            if (mailExport.format == "pst" && data.string_at("code") == "recovery.low_space" &&
                !mailExport.allowSpace && data.uint_at("estimated") && data.uint_at("available")) {
                spaceWarning = {id, mailExport.destination};
                data.object["ticket"] = wire::number(id);
                data.object["destination"] = wire::string(utf8(mailExport.destination));
            }
            mailExport = {};
            reply(id, status, std::move(data));
            return;
        }
        if (op == "export_prepare") {
            mailExport.token = *data.uint_at("token");
            if (mailExport.batch && batch.id && !batch.folders.connected()) {
                abort_mail_export(mailExport.token);
                mailExport = {};
                return reply(id, "export.destination_changed");
            }
            if (!mailExport.batch && mailExport.nid != itemNid) {
                cancel_mail_export();
                return;
            }
            wire::Request r;
            r.op = "export_commit";
            r.token = mailExport.token;
            r.generation = generation;
            r.snapshot = snapshot;
            mailExport.request = submit(r);
            if (!mailExport.request) {
                abort_mail_export(mailExport.token);
                mailExport = {};
                auto failure = wire::object();
                failure.object["code"] = wire::string("export.commit_unavailable");
                reply(id, "error", std::move(failure));
            } else
                mailExport.committing = true;
        } else {
            if (mailExport.format == "pst") {
                data.object["destination"] = wire::string(utf8(mailExport.destination));
                rebuiltFile = {id, std::move(mailExport.destination)};
            }
            mailExport = {};
            reply(id, "ok", std::move(data));
        }
        return;
    }
    if (op == "configure") {
        if (status == "ok")
            applied_threads = static_cast<unsigned>(*data.uint_at("decode_threads"));
        if (origin.id)
            refreshBudget();
        if (result.uint_at("id") == resource_request) {
            resource_request = 0;
            auto id = resource_client;
            resource_client = 0;
            if (id)
                reply(id, status, status == "ok" ? resource_info() : std::move(data));
        }
        if (opening) {
            wire::Request r;
            r.op = "open";
            r.workspace = workspaceSource != 0;
            r.recover = recovering;
            r.auto_preview = tryPreview;
            r.path = utf8(sourcePath);
            r.progress = true;
            if (status != "ok" || !send(opening, r)) {
                release("worker_failed");
                return;
            }
        }
        return;
    }
    if (op == "attachment_chunk" && pdf && pdf->attachmentRequest &&
        result.uint_at("id") == pdf->attachmentRequest)
        return pdfAttachment(data, status);
    if (op == "attachment_chunk" ||
        (op == "center" && save.centerJob && result.uint_at("id") == save.request)) {
        if (data.string_at("code") == "browse.source_changed") {
            release("source_changed");
            return;
        }
        if (!save.id || result.uint_at("id") != save.request)
            return;
        save.request = 0;
        if (save.centerJob && status == "ok" &&
            (data.uint_at("job") != save.centerJob ||
             wide(data.string_at("name")) != save.centerName ||
             !host.sources.job(origin, wire::QueryKind::attachments, save.centerJob))) {
            auto id = save.id;
            save = {};
            return reply(id, "stale");
        }
        auto total = data.uint_at("total");
        if (status != "ok" || !total || (save.bytes && *total != save.total) ||
            !append_attachment(data)) {
            if (save.op == "save_all") {
                advance_batch(false);
                return;
            }
            auto id = save.id;
            save = {};
            if (data.at("hex"))
                reply(id, "error");
            else
                reply(id, "error", std::move(data));
            return;
        }
        save.total = *total;
        if (save.bytes->size() == save.total) {
            save.ready = true;
            if (!PostMessageW(window, attachment_action, static_cast<WPARAM>(save.id), 0)) {
                auto id = save.id;
                save = {};
                reply(id, "error");
            }
        }
        return;
    }
    if (op == "hello" && (opening || priming == Priming::starting)) {
        if (workspaceSource && !wire::bool_at(data, "workspace"))
            return release("worker_failed");
        workerExportEml = canExportEml = status == "ok" && wire::bool_at(data, "export_eml");
        centerEnabled = status == "ok" && wire::bool_at(data, "center");
        if (!opening)
            priming = status == "ok" ? Priming::ready : Priming::none;
        else if (status != "ok")
            release("worker_failed");
        else
            configureForOpen();
        return;
    }
    auto it = pending.find(*result.uint_at("id"));
    if (it == pending.end())
        return;
    const auto id = it->second;
    if (status == "progress") {
        reply(id, status, std::move(data));
        return;
    }
    pending.erase(it);
    if (op == "center") {
        centerPending.erase(id);
        if (data.string_at("code") == "center.resource_limit") {
            centerBatch = false;
            centerLease = 0;
        }
        if (status == "ok" && data.at("finished"))
            centerBatch = !wire::bool_at(data, "finished");
        refreshBudget();
    }
    if (op == "center" && status == "ok") {
        auto job =
            host.sources.job(origin, wire::QueryKind::attachments, data.uint_at("job").value_or(0));
        if (!job)
            return reply(id, "stale");
        if (previewHit.id && previewFile && data.string_at("action") == "start") {
            auto rows = data.at("rows");
            if (!rows || rows->array.size() != 1)
                return reply(id, "stale");
            auto& row = rows->array.front();
            if (row.uint_at("folderId") != previewHit.folder ||
                row.uint_at("messageId") != previewHit.message ||
                row.uint_at("partId") != previewHit.part || !wire::bool_at(row, "supported"))
                return reply(id, "stale");
            return previewAttachment(id, *data.uint_at("job"));
        }
        if (data.string_at("action") == "release") {
            host.sources.cancel(origin, job);
            centerLease = 0;
            centerBatch = false;
            refreshBudget();
        }
        if (data.string_at("action") == "open" || data.string_at("action") == "save_as") {
            const bool launch = data.string_at("action") == "open";
            if (fileBusy())
                return reply(id, "busy");
            auto filename = wide(data.string_at("name"));
            if (launch && !can_open_attachment(filename))
                return reply(id, "save_only");
            save.centerName = std::move(filename);
            save.id = id;
            save.child = *data.uint_at("key");
            save.centerJob = *data.uint_at("job");
            save.op = launch ? "open_attachment" : "save_attachment";
            next_chunk();
            return;
        }
        if (data.string_at("action") == "locate") {
            auto nid = data.uint_at("nid").value_or(0);
            return reply(id,
                         nid && nid <= UINT32_MAX && openReader &&
                                 openReader(static_cast<uint32_t>(nid), centerLang, wire::array())
                             ? "ok"
                             : "busy");
        }
    }
    if (status == "ok" && (op == "search" || op == "search_step" || op == "search_page") &&
        !host.sources.job(origin, wire::QueryKind::mail, data.uint_at("token").value_or(0)))
        return reply(id, "stale");
    if (op == "check_pst")
        pstCheck = 0;
    if (op == "render") {
        if (pdf && pdf->renderRequest == id) {
            pdf->renderRequest = 0;
            if (status == "ok")
                pdf->token = data.uint_at("token").value_or(0);
        } else if (status == "ok") {
            closeRenderToken(*data.uint_at("token"));
        }
    }
    if (op == "item" && pdf && pdf->itemRequest == id && status == "ok") {
        pdf->subject = wide(data.string_at("subject"));
        // Bind IDs and names to the worker's item, never to a WebView-supplied attachment list.
        for (auto& f : data.object.at("attachments").array) {
            if (wire::bool_at(f, "hidden") || !wire::bool_at(f, "by_value") ||
                f.string_at("state") == "unavailable" ||
                (wire::bool_at(f, "size_known") && f.uint_at("size") > wire::kAttachmentLimit))
                continue;
            auto leaf = pdf->attachments.add(pdf->nid, *f.uint_at("nid"), wide(f.string_at("name")));
            f.object["pdf_name"] = wire::string(utf8(leaf));
            f.object["pdf_index"] = wire::number(pdf->attachments.count());
        }
    }
    if (op == "render_resource" && pdf && pdf->chunkRequest == id && status == "ok" &&
        data.string_at("mime").starts_with("image/")) {
        auto& bytes = pdf->imageBytes;
        if (data.uint_at("offset") == 0)
            bytes.clear();
        const auto hex = data.string_at("hex");
        if (data.uint_at("offset") != bytes.size() ||
            data.uint_at("total").value_or(UINT64_MAX) > msg::viewer_limits::image_file)
            return reply(id, "pdf.image_limit");
        auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
        for (size_t i = 0; i + 1 < hex.size(); i += 2)
            bytes.push_back(uint8_t(16 * digit(hex[i]) + digit(hex[i + 1])));
        if (!wire::bool_at(data, "more")) {
            auto pixels = preview_image_pixels(bytes);
            bytes.clear();
            if (!pixels || pixels > msg::viewer_limits::image_pixels)
                return reply(id, "pdf.image_limit");
            data.object["pixels"] = wire::number(pixels);
        }
    }
    if (op == "item" && id == latestItem && status == "ok") {
        itemNid = static_cast<uint32_t>(*data.uint_at("nid"));
        itemSubject = wide(data.string_at("subject"));
        for (auto& f : data.object.at("attachments").array) {
            if (wire::bool_at(f, "hidden"))
                continue;
            auto child = *f.uint_at("nid");
            auto filename = f.string_at("name");
            visibleIds.insert(child);
            // libpff format notes, "Attachment": method 5 is an embedded PFF item.
            // Use its type for the icon even when its display name has no .msg suffix.
            f.object["icon"] = wire::string(
                shellFiles.icon(f.uint_at("method") == 5 ? L"message.msg" : wide(filename)));
            if (f.string_at("state") == "unavailable")
                continue;
            if (f.uint_at("method") == 5 &&
                (wire::bool_at(f, "by_value") ||
                 (!quickPreview && !recoveryWindow && !recovering &&
                  (sourceKind == "ost" || sourceKind == "pst")))) {
                auto stem = wide(filename);
                if (stem.size() >= 4 && !_wcsicmp(stem.c_str() + stem.size() - 4, L".msg"))
                    stem.resize(stem.size() - 4);
                fileNames.emplace(child, utf8(mail_file_suggestion(stem, true)));
                f.object["embedded_available"] = wire::boolean(true);
            } else if (wire::bool_at(f, "by_value"))
                fileNames.emplace(child, filename);
        }
        if (wire::bool_at(data, "html_available") || wire::bool_at(data, "rtf_available") ||
            data.string_at("body_state").starts_with("html") ||
            data.string_at("body_state") == "truncated")
            body.select(itemNid);
    }
    if (op == "open") {
        opening = 0;
        if (workspaceSource) {
            auto source = multi.get(workspaceSource);
            if (status != "ok" || !source || source->ref.snapshot != result.string_at("snapshot")) {
                multi.invalidate(workspaceSource,
                                 status == "ok" ? "browse.source_changed" : data.string_at("code"));
                workspaceSource = 0;
                previewHit = {};
                release("closed");
                dashboard = true;
                multi.resume();
                return reply(id, "stale");
            }
            data.object["workspace"] = wire::boolean(true);
        }
        if (status == "ok") {
            generation = *result.uint_at("generation");
            snapshot = result.string_at("snapshot");
            origin = host.sources.open(generation, snapshot);
            refreshBudget();
            sourceKind = data.string_at("source_kind");
            quickPreview = data.at("preview") != nullptr;
            data.object["center"] = wire::boolean(centerEnabled && !quickPreview &&
                                                  !recoveryWindow && !boundNid && !recovering);
            canExportEml = workerExportEml && !quickPreview;
            if (standaloneWindow) {
                canExportEml = false;
                if ((sourceKind != "eml" && sourceKind != "msg") ||
                    data.uint_at("nid") != boundNid) {
                    reply(id, "error");
                    release("closed");
                    return;
                }
                data.object["lang"] = wire::string(readerLang);
            }
            canExportMsg =
                (sourceKind == "pst" || sourceKind == "ost") && wire::bool_at(data, "export_msg");
            data.object["name"] = wire::string(name);
            data.object["export_eml"] = wire::boolean(canExportEml);
            if (previewHit.id) {
                if (previewFile)
                    return previewAttachment(id, 0);
                auto opened = openReader && openReader(static_cast<uint32_t>(previewHit.message),
                                                       multi.readerLanguage, wire::array());
                return reply(id, opened ? "ok" : "busy");
            }
            if (recordOpened && !embeddedCopy && !recovering && !workspaceSource)
                recordOpened(sourcePath);
        } else {
            std::wstring retry;
            const auto code = data.string_at("code");
            if (tryPreview && status == "error" &&
                (code == "browse.index" || code == "recovery.shared_page")) {
                retry = sourcePath;
                data.object["recoverable"] = wire::boolean(true);
                data.object["source_name"] = wire::string(name);
            }
            reply(id, status, std::move(data));
            release("closed");
            failedPst = std::move(retry);
            return;
        }
    } else if (data.string_at("code") == "browse.source_changed") {
        release("source_changed");
        reply(id, "stale");
        return;
    }
    reply(id, status, std::move(data));
}
} // namespace ost2pst::gui::ws
