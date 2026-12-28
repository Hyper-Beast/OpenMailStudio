#include "workspace_searches.h"
#include "workspace_session.h"
#include "ost2pst/util/win32_path.h"

namespace ost2pst::gui::ws {
void Session::receive(const Json& j, HKEY settings) {
    auto id = j.uint_at("id").value_or(0);
    auto op = j.string_at("op");
    if (!id || id <= last || id > 0xffffffffu)
        return;
    last = id;
    if (op == "workspace" && !boundNid && !recoveryWindow)
        return workspaceRequest(id, j);
    if (op == "column_layout" && !boundNid && !recoveryWindow) {
        auto widths = wire::object();
        const bool ok = column_layout(j, widths);
        return reply(id, ok ? "ok" : "error", std::move(widths));
    }
    if ((dashboard || previewHit.id) && op != "resource_settings" &&
        op != "resource_info" && !op.starts_with("preset_") && !op.starts_with("center_preset_"))
        return reply(id, "busy");
    if (workspaceSource && (op == "pick" || op == "recent_open" || op == "open_rebuilt"))
        return reply(id, "busy");
    if (generation && !(mailbox ? mailbox->host : host).sources.live(origin))
        return reply(id, "stale");
    if (op == "open_rebuilt" && !boundNid && !recoveryWindow) {
        if (j.object.size() != 3 || rebuiltFile.path.empty() ||
            j.uint_at("ticket") != rebuiltFile.ticket)
            return reply(id, "stale");
        auto selected = std::exchange(rebuiltFile, {});
        if (recoveryBusy())
            return reply(id, "busy");
        return startSource(id, selected.path, false, false);
    }
    if (recoveryWindow) {
        if (op == "view_rebuilt") {
            if (j.object.size() != 4 || j.uint_at("session") != epoch || rebuiltFile.path.empty() ||
                j.uint_at("ticket") != rebuiltFile.ticket)
                return reply(id, "stale");
            if (recoveryBusy() || !viewRebuilt || !viewRebuilt(rebuiltFile.path))
                return reply(id, "busy");
            return reply(id, "ok");
        }
        if (op == "recovery_info" && j.object.size() == 2)
            return reply(id, "ok", recoveryInfo());
        if (op == "recovery_cancel" && j.object.size() == 3 &&
            j.uint_at("revision") == recoveryRevision) {
            if (opening)
                release("closed");
            return reply(id, "ok");
        }
        if (op == "recovery_pick" || op == "recovery_scan") {
            if (j.object.size() != 3 || j.uint_at("revision") != recoveryRevision)
                return reply(id, "stale");
            if (recoveryBusy())
                return reply(id, "busy");
            if (op == "recovery_scan") {
                if (recoverySource.empty())
                    return reply(id, "error");
                scanOnHandoff = false;
                return startSource(id, recoverySource, true);
            }
            picking = id;
            if (!PostMessageW(window, pick_file, 0, 0)) {
                picking = 0;
                reply(id, "error");
            }
            return;
        }
        if (op == "pick" || op == "pick_file" || op == "startup" || op == "close" ||
            op.starts_with("recent_"))
            return reply(id, "error");
    }
    if (op == "pdf_notice_ack" && j.object.size() == 2)
        return reply(id, acknowledgePdfNotice(settings) ? "ok" : "error");
    if (op.starts_with("pdf_"))
        return pdfCommand(j, id, op, settings);
    if (boundNid) {
        if (op == "reader_info" && j.object.size() == 2) {
            if (standaloneWindow && !startupPath.empty()) {
                auto chosen = std::exchange(startupPath, {});
                return startSource(id, chosen);
            }
            auto d = wire::object();
            d.object = {{"nid", wire::number(boundNid)},
                        {"lang", wire::string(readerLang)},
                        {"body_terms", readerTerms},
                        {"source_kind", wire::string(sourceKind)},
                        {"export_msg", wire::boolean(canExportMsg)},
                        {"export_eml", wire::boolean(canExportEml)}};
            return reply(id, "ok", std::move(d));
        }
        if (op == "reader_close" && j.object.size() == 2) {
            PostMessageW(window, WM_CLOSE, 0, 0);
            return reply(id, "ok");
        }
        if (op != "cancel_mail_save" &&
            (j.uint_at("nid") != boundNid ||
             (op != "item" && op != "recipients" && op != "body_rect" && op != "body_detach" &&
              op != "body_highlight" && op != "body_tables" && op != "open_attachment" &&
              op != "save_attachment" && op != "body_ocr" &&
              op != "attachment_menu" && op != "save_all" && op != "save_mail")))
            return reply(id, "stale");
    } else if (op == "recovery_open" || op == "recovery_failed" || op == "recovery_current") {
        const auto lang = j.string_at("lang");
        const bool current = op == "recovery_current";
        if (!openRecovery || j.object.size() != (current ? 4u : 3u) || lang.empty() ||
            lang.size() > 32 ||
            (current &&
             (!quickPreview || !generation || recoveryBusy() || j.uint_at("session") != epoch)) ||
            (op == "recovery_failed" && (failedPst.empty() || opening || picking)))
            return reply(id, "stale");
        return reply(id, openRecovery(lang,
                                      current                   ? sourcePath
                                      : op == "recovery_failed" ? failedPst
                                                                : L"",
                                      current)
                             ? "ok"
                             : "busy");
    } else if (op == "conversion_open" || op == "conversion_current") {
        const auto lang = j.string_at("lang");
        const bool current = op == "conversion_current";
        if (j.object.size() != (current ? 4u : 3u) || lang.empty() || lang.size() > 32 ||
            (current && (!generation || j.uint_at("session") != epoch || sourceKind != "ost" ||
                         sourcePath.empty())))
            return reply(id, "stale");
        return reply(id, openConverter && openConverter(lang, current ? sourcePath : L"") ? "ok"
                                                                                          : "busy");
    } else if (op == "reader_open") {
        auto lang = j.string_at("lang");
        const auto* terms = j.at("terms");
        if (!generation || j.uint_at("session") != epoch || !itemNid ||
            j.uint_at("nid") != itemNid || j.object.size() != (terms ? 6u : 5u) ||
            (terms && !validTerms(terms)) || lang.empty() || lang.size() > 32)
            return reply(id, "stale");
        return reply(id, openReader && openReader(itemNid, lang, terms ? *terms : wire::array())
                             ? "ok"
                             : "busy");
    }
    if (op == "resource_info" && j.object.size() == 2) {
        return reply(id, "ok", resource_info());
    }
    if (op == "resource_settings") {
        auto memory = j.uint_at("memory_percent"), cpu = j.uint_at("cpu_percent");
        auto valid = [](const auto& n) { return n && valid_resource_share(*n); };
        if (j.object.size() != 4 || !valid(memory) || !valid(cpu))
            return reply(id, "error");
        if (opening || picking || resource_request)
            return reply(id, "busy");
        auto next = viewer_resources(available_memory(), logical_processors(),
                                     static_cast<unsigned>(*memory), static_cast<unsigned>(*cpu));
        if (generation) {
            resource_request = host.configure(next.threads, next.memory);
            if (!resource_request)
                return reply(id, "busy");
            resource_client = id;
        }
        memory_percent = static_cast<unsigned>(*memory);
        cpu_percent = static_cast<unsigned>(*cpu);
        resources = next;
        if (dashboard) {
            multi.resize(next);
            return reply(id, "ok", resource_info());
        }
        if (!generation) {
            host.memory_limit(resources.memory);
            return reply(id, "ok", resource_info());
        }
        return;
    }
    if (op == "center" && !boundNid && !recoveryWindow) {
        auto p = j.at("args");
        if (!p || !centerEnabled || !generation || quickPreview || recovering ||
            j.uint_at("session") != epoch)
            return reply(id, "stale");
        auto action = p->string_at("action");
        // The WebView may request a launch, never the underlying file transfer.
        if (action == "open_chunk" || p->at("workspaceHit"))
            return reply(id, "error");
        if (((action == "open" || action == "save_as") && fileBusy()) ||
            (save.centerJob && (action == "start" || action == "release")))
            return reply(id, "busy");
        auto job = p->uint_at("job").value_or(0);
        if (action != "start" && !host.sources.job(origin, wire::QueryKind::attachments, job))
            return reply(id, "stale");
        if (action == "start" && (centerBatch || centerPicker || !centerPending.empty()))
            return reply(id, "busy");
        if ((action == "step" || action == "start" || action == "begin") && !chargeCenter(true))
            return reply(id, "busy");
        wire::Request r;
        r.op = op;
        r.snapshot = snapshot;
        r.generation = generation;
        r.args = *p;
        if (p->at("directory"))
            return reply(id, "error");
        if (action == "begin" && p->string_at("mode") != "duplicates") {
            if (centerPicker || fileBusy() ||
                !PostMessageW(window, batch_folder_dialog, WPARAM(id), 0))
                return reply(id, "busy");
            centerPicker = id;
            centerRequest = std::move(r);
            return;
        }
        if (action == "locate")
            centerLang = j.string_at("lang");
        auto requestId = submit(r);
        if (!requestId) {
            refreshBudget();
            return reply(id, "busy");
        }
        if (action == "start") {
            centerLease = host.sources.start(origin, wire::QueryKind::attachments, requestId);
        }
        centerPending.insert(id);
        pending.emplace(requestId, id);
        return;
    }
    bool attachmentPreset = op.starts_with("center_preset_");
    if (attachmentPreset)
        op.erase(0, 7);
    if (!boundNid && op.starts_with("preset_")) {
        auto data = wire::object(), list = wire::array();
        if (j.object.size() != (op == "preset_list"     ? 2u
                                : op == "preset_delete" ? 3u
                                                        : 4u) ||
            !named_searches(settings, op, wide(j.string_at("name")), j.at("preset"), list,
                            attachmentPreset))
            return reply(id, "error");
        data.object["presets"] = std::move(list);
        return reply(id, "ok", std::move(data));
    }
    if (!boundNid && op.starts_with("recent_")) {
        if (op == "recent_list" && j.object.size() == 2)
            return reply(id, "ok", recentData());
        if (picking || opening)
            return reply(id, "busy");
        if (op == "recent_clear" && j.object.size() == 2) {
            const bool ok = recent.clear();
            return reply(id, ok ? "ok" : "error", recentData());
        }
        const bool reopen = op == "recent_open" && j.object.size() == 4;
        if (!reopen && (op != "recent_remove" || j.object.size() != 3))
            return reply(id, "error");
        auto path = recent.resolve(j.uint_at("token").value_or(0));
        if (path.empty()) {
            reply(0, "recent", recentData());
            return reply(id, "stale");
        }
        if (!reopen) {
            const bool ok = recent.remove(path);
            return reply(id, ok ? "ok" : "error", recentData());
        }
        pickerLang = j.string_at("lang");
        pickingMail = false;
        recentPath = path.wstring();
        picking = id;
        // A disconnected share must not block the UI thread. Only definite absence prompts
        // removal.
        try {
            // A late network response must not reach a recycled HWND. The token
            // also distinguishes notifications queued before the owner closed.
            static std::atomic<WPARAM> nextProbe{0};
            recentProbe = std::make_shared<RecentProbe>();
            recentProbe->target = window;
            recentProbe->token = ++nextProbe;
            std::thread([probe = recentProbe, path = util::win32_path(recentPath)] {
                const auto attrs = GetFileAttributesW(path.c_str());
                const auto err = attrs == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
                std::lock_guard lock(probe->mutex);
                if (probe->target)
                    PostMessageW(probe->target, recent_checked, probe->token,
                                 err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND);
            }).detach();
        } catch (const std::exception&) {
            cancelRecentProbe();
            recentPath.clear();
            picking = 0;
            return reply(id, "error");
        }
        return;
    }
    if (op == "startup" && j.object.size() <= 3 && !startupPath.empty() && !boundNid) {
        pickerLang = j.string_at("lang");
        pickingMail = false;
        auto chosen = std::exchange(startupPath, {});
        return openSource(id, chosen);
    }
    if ((op == "pick" && j.object.size() == 2) || (op == "pick_file" && j.object.size() == 3)) {
        if (picking || opening)
            return reply(id, "busy");
        picking = id;
        pickingMail = op == "pick_file";
        pickerLang = j.string_at("lang");
        if (!PostMessageW(window, pick_file, 0, 0)) {
            picking = 0;
            reply(id, "error");
        }
        return;
    }
    if (op == "close" && j.object.size() == 2) {
        if (workspaceSource) {
            multi.closeSource(workspaceSource);
            workspaceSource = 0;
            dashboard = !multi.empty();
            release("closed");
            if (dashboard)
                multi.resume();
            else
                primeWorker();
            return reply(id, "ok");
        }
        if (parkWorker()) {
            closeAfterUnload = id;
            release("closed", true);
            return; // Acknowledge only after the source has been released.
        }
        release("closed");
        primeWorker();
        return reply(id, "ok");
    }
    if (op == "clear_selection") {
        if (generation && j.uint_at("session") == epoch && j.object.size() == 3) {
            clear_item();
            latestItem = 0;
            body.select(0);
        }
        return;
    }
    if ((op == "batch_begin" || op == "folder_batch_begin") && !boundNid) {
        const bool tree = op == "folder_batch_begin";
        const auto count = j.uint_at("count"), sess = j.uint_at("session");
        const auto format = j.string_at("format");
        if (j.object.size() != 5 || !generation || sess != epoch || !count ||
            (!tree && *count < 2) || *count > UINT32_MAX)
            return reply(id, "stale");
        if (!(format == "eml" && canExportEml) && !(format == "msg" && canExportMsg))
            return reply(id, "unsupported");
        if (fileBusy() || picking || opening)
            return reply(id, "busy");
        batch = {};
        batch.id = id;
        batch.remaining = *count;
        batch.format = format;
        batch.tree = tree;
        if (!PostMessageW(window, batch_folder_dialog, WPARAM(id), 0)) {
            batch = {};
            reply(id, "error");
        }
        return;
    }
    if ((op == "batch_entry" || op == "batch_directory" || op == "batch_end") && !boundNid) {
        if (!generation || j.uint_at("session") != epoch || !batch.id ||
            j.uint_at("batch") != batch.id || batch.directory.empty())
            return reply(id, "stale");
        if (mailExport.id)
            return reply(id, "busy");
        if (op == "batch_end") {
            auto d = wire::object();
            const bool flushed = batch.folders.finish_report();
            if (flushed && !batch.folders.failure_path().empty())
                d.object["failureReport"] = wire::string(utf8(batch.folders.failure_path()));
            batch = {};
            return reply(id, flushed ? "ok" : "export.report_write", std::move(d));
        }
        const auto nid = j.uint_at("nid");
        if (!batch.folders.connected())
            return reply(id, "export.destination_changed");
        if (op == "batch_directory") {
            const auto depth = j.uint_at("depth");
            if (!batch.tree || !nid || !*nid || *nid > UINT32_MAX || !depth || *depth > 4096 ||
                j.object.size() != 7 || !j.at("name") || j.string_at("name").size() > 4096)
                return reply(id, "error");
            return reply(id, batch.folders.enter(*depth, static_cast<uint32_t>(*nid),
                                                 wide(j.string_at("name")))
                                 ? "ok"
                                 : "export.directory_write");
        }
        if (j.object.size() != 6 || !nid || !*nid || *nid > UINT32_MAX || !batch.remaining)
            return reply(id, "error");
        if (batch.tree && batch.folders.current().empty())
            return reply(id, "error");
        --batch.remaining;
        mailExport.id = id;
        mailExport.nid = static_cast<uint32_t>(*nid);
        mailExport.format = batch.format;
        mailExport.batch = true;
        batch.subject = j.string_at("subject");
        const std::filesystem::path leaf(
            mail_file_suggestion(wide(j.string_at("subject")), batch.format == "msg"));
        const auto filename =
            leaf.stem().wstring() + L" - " + std::to_wstring(*nid) + leaf.extension().wstring();
        const auto directory =
            batch.tree ? batch.folders.current() : std::filesystem::path(batch.directory);
        return prepare_mail((directory / filename).wstring());
    }
    if (op == "retry_pst_space" && !boundNid && recovering && generation &&
        j.uint_at("session") == epoch && j.object.size() == 4 && !spaceWarning.path.empty() &&
        j.uint_at("ticket") == spaceWarning.ticket) {
        if (fileBusy() || picking || opening)
            return reply(id, "busy");
        auto chosen = std::exchange(spaceWarning, {});
        mailExport.id = id;
        mailExport.format = "pst";
        mailExport.batch = true;
        mailExport.allowSpace = true;
        return prepare_mail(chosen.path);
    }
    if (op == "rebuild_pst" && !boundNid && recovering && generation &&
        j.uint_at("session") == epoch && j.object.size() == 3) {
        if (fileBusy() || picking || opening)
            return reply(id, "busy");
        rebuiltFile = {};
        spaceWarning = {};
        mailExport.id = id;
        mailExport.format = "pst";
        mailExport.batch = true;
        if (!PostMessageW(window, mail_export_dialog, WPARAM(id), 0)) {
            mailExport = {};
            reply(id, "error");
        }
        return;
    }
    if (op == "save_mail") {
        auto format = j.at("format") ? j.string_at("format") : "eml";
        if (j.object.size() != (j.at("format") ? 5u : 4u) || !generation ||
            j.uint_at("session") != epoch || !itemNid || j.uint_at("nid") != itemNid)
            return reply(id, "stale");
        if (!(format == "eml" && canExportEml) && !(format == "msg" && canExportMsg))
            return reply(id, "unsupported");
        if (fileBusy() || picking || opening)
            return reply(id, "busy");
        mailExport.id = id;
        mailExport.nid = itemNid;
        mailExport.format = format;
        if (!PostMessageW(window, mail_export_dialog, WPARAM(id), 0)) {
            mailExport = {};
            reply(id, "error");
        }
        return;
    }
    if (op == "cancel_mail_save") {
        if (j.object.size() != 3 || j.uint_at("session") != epoch)
            return reply(id, "stale");
        cancel_mail_export();
        return reply(id, "ok");
    }
    if (op == "attachment_menu" || op == "open_attachment" || op == "save_attachment" ||
        op == "save_all") {
        auto child = j.uint_at("attachment");
        if (!generation || j.uint_at("session") != epoch || j.uint_at("nid") != itemNid || !child ||
            !visibleIds.count(*child))
            return reply(id, "stale");
        if (fileBusy() || menu.id)
            return reply(id, "busy");
        if (op == "attachment_menu") {
            auto x = j.uint_at("x"), y = j.uint_at("y");
            auto one = wide(j.string_at("one")), all = wide(j.string_at("all"));
            if (j.object.size() != 9 || !x || !y || *x > INT32_MAX || *y > INT32_MAX ||
                one.empty() || all.empty() || one.size() > 80 || all.size() > 80)
                return reply(id, "error");
            menu = {id, *child, {LONG(*x), LONG(*y)}, std::move(one), std::move(all)};
            if (!PostMessageW(window, attachment_popup, WPARAM(id), 0)) {
                menu = {};
                reply(id, "error");
            }
            return;
        }
        if (j.object.size() != 5 || fileNames.empty() ||
            (op != "save_all" && !fileNames.count(*child)))
            return reply(id, "error");
        if (op == "open_attachment" && !can_open_attachment(wide(fileNames.at(*child))))
            return reply(id, "save_only");
        save.id = id;
        save.child = *child;
        save.op = op;
        if (op == "save_all") {
            save.skipped = visibleIds.size() - fileNames.size();
            for (const auto& f : fileNames)
                save.batch.push_back(f.first);
            if (!PostMessageW(window, attachment_action, WPARAM(id), 0)) {
                save = {};
                reply(id, "error");
            }
        } else
            next_chunk();
        return;
    }
    if (op == "body_ocr") {
        const auto index = j.uint_at("index");
        if (j.object.size() != 6 || !generation || j.uint_at("session") != epoch ||
            !itemNid || j.uint_at("nid") != itemNid || body.selected() != itemNid ||
            j.uint_at("gallery") != galleryId || !index || *index >= gallery.files.size())
            return reply(id, "stale");
        if (ocr)
            return reply(id, "busy");
        try {
            auto job = std::make_shared<OcrJob>();
            job->id = id;
            job->gallery = galleryId;
            std::thread([job, target = window, image = gallery.files[*index], read = recognizer] {
                job->result = read(image->bytes);
                job->done.store(true);
                PostMessageW(target, kPreviewChanged, 0, 0);
            }).detach();
            ocr = job;
        } catch (...) {
            reply(id, "error");
        }
        return;
    }
    if (op == "body_tables") {
        const auto mode = j.string_at("mode");
        if (!generation || j.uint_at("session") != epoch || !body.selected() ||
            j.uint_at("nid") != body.selected() || j.object.size() != 5 ||
            (mode != "fit" && mode != "original"))
            return;
        body.fitTables(mode == "fit");
        bodyChanged();
        return;
    }
    if (op == "body_highlight") {
        if (!generation || j.uint_at("session") != epoch || !body.selected() ||
            j.uint_at("nid") != body.selected() || j.object.size() != 5)
            return;
        auto terms = j.at("terms");
        if (!validTerms(terms))
            return;
        std::vector<std::string> words;
        for (const auto& term : terms->array)
            words.push_back(term.text);
        body.highlight(std::move(words));
        return;
    }
    if (op == "body_rect" || op == "body_detach") {
        if (!generation || j.uint_at("session") != epoch || !body.selected() ||
            j.uint_at("nid") != body.selected())
            return;
        if (op == "body_detach" && j.object.size() == 4) {
            body.layout({}, generation, snapshot);
            return;
        }
        auto menuRect = j.at("menu");
        if (op != "body_rect" || j.object.size() != (menuRect ? 9u : 8u))
            return;
        auto l = j.uint_at("left"), t = j.uint_at("top"), r = j.uint_at("right"),
             b = j.uint_at("bottom");
        if (!l || !t || !r || !b || *r > INT32_MAX || *b > INT32_MAX || *l > *r || *t > *b)
            return;
        RECT cut{};
        if (menuRect) {
            auto ml = menuRect->uint_at("left"), mt = menuRect->uint_at("top"),
                 mr = menuRect->uint_at("right"), mb = menuRect->uint_at("bottom");
            if (menuRect->object.size() != 4 || !ml || !mt || !mr || !mb || *ml < *l || *mt < *t ||
                *ml >= *mr || *mt >= *mb || *mr > *r || *mb > *b)
                return;
            cut = {LONG(*ml), LONG(*mt), LONG(*mr), LONG(*mb)};
        }
        body.layout({LONG(*l), LONG(*t), LONG(*r), LONG(*b)}, generation, snapshot, cut);
        bodyChanged();
        return;
    }
    if (op == "check_pst" || op == "cancel_pst_check") {
        if (!generation || j.uint_at("session") != epoch || j.object.size() != 3 || boundNid ||
            quickPreview || recovering || sourceKind != "pst")
            return reply(id, "stale");
        wire::Request r;
        if (op == "cancel_pst_check") {
            r.op = "cancel";
            r.target = pstCheck;
            return reply(id, pstCheck && submit(r) ? "ok" : "stale");
        }
        if (recoveryBusy())
            return reply(id, "busy");
        r.op = op;
        r.generation = generation;
        r.snapshot = snapshot;
        r.progress = true;
        pstCheck = submit(r);
        if (!pstCheck)
            return reply(id, "busy");
        pending.emplace(pstCheck, id);
        return;
    }
    if (op == "recipients") {
        if (!generation || j.uint_at("session") != epoch || !itemNid || j.uint_at("nid") != itemNid)
            return reply(id, "stale");
        auto offset = j.uint_at("offset"), count = j.uint_at("count");
        bool guests =
            j.at("calendar_guests") && standaloneWindow && wire::bool_at(j, "calendar_guests");
        if (j.object.size() != (guests ? 7u : 6u) || !offset || *offset > 262144 || !count ||
            !*count || *count > 64)
            return reply(id, "error");
        wire::Request r;
        r.op = op;
        r.generation = generation;
        r.snapshot = snapshot;
        r.nid = itemNid;
        r.offset = *offset;
        r.count = *count;
        r.calendar_guests = guests;
        send(id, r);
        return;
    }
    const bool agenda = op == "agenda_item", page = op == "page", folders = op == "folders",
               item = op == "item", search = op == "search", step = op == "search_step",
               results = op == "search_page";
    if (!generation || j.uint_at("session") != epoch ||
        (!page && !folders && !item && !agenda && !search && !step && !results) ||
        j.object.size() != (search                                   ? (j.at("criteria") ? 8u : 7u)
                            : results                                ? 9u
                            : page                                   ? 7u
                            : agenda || (item && j.at("window_day")) ? 5u
                                                                     : 4u))
        return reply(id, "stale");
    wire::Request r;
    r.op = op;
    r.generation = generation;
    r.snapshot = snapshot;
    if (agenda || (item && j.at("window_day"))) {
        auto d = j.uint_at("window_day");
        if (!d || !*d || *d > 2982580)
            return reply(id, "error");
        r.window_day = uint32_t(*d);
    }
    if (page || results) {
        auto v = j.at("view");
        auto decoded = v ? wire::list_view(*v) : std::nullopt;
        auto count = j.uint_at("count");
        if (!decoded || !count || !*count || *count > 64)
            return reply(id, "error");
        r.count = *count;
        r.view = *decoded;
        r.ordered_search = results;
        if (results) {
            auto through = j.uint_at("through"), anchor = j.uint_at("anchor");
            if (!through || *through > util::mailbox_limits::nodes || !anchor ||
                *anchor > UINT32_MAX)
                return reply(id, "error");
            r.through = static_cast<size_t>(*through);
            r.anchor = static_cast<uint32_t>(*anchor);
        }
    }
    if (search || page || item || agenda) {
        auto nid = j.uint_at("nid");
        if (!nid || (!*nid && !search) || *nid > UINT32_MAX)
            return reply(id, "error");
        r.nid = *nid;
    }
    if (search) {
        if (auto p = j.at("criteria")) {
            auto c = wire::search_criteria(*p);
            if (!c)
                return reply(id, "error");
            r.criteria = std::move(*c);
        }
        r.query = j.string_at("query");
        if (!j.at("query") || j.at("query")->kind != Json::Kind::kString ||
            (r.query.empty() && r.criteria.empty()) || r.query.size() > 1024 ||
            r.query.find('\0') != std::string::npos || !wire::is_bool(j, "include_body") ||
            !wire::is_bool(j, "subfolders"))
            return reply(id, "error");
        r.include_body = wire::bool_at(j, "include_body");
        r.subfolders = wire::bool_at(j, "subfolders");
        if (r.subfolders && !r.nid)
            return reply(id, "error");
    }
    if (step || results) {
        auto token = j.uint_at("token");
        if (!token || !*token)
            return reply(id, "error");
        r.token = *token;
        if (!host.sources.job(origin, wire::QueryKind::mail, r.token))
            return reply(id, "stale");
    }
    if (page || folders || results) {
        auto offset = j.uint_at("offset");
        if (!offset || *offset > UINT32_MAX)
            return reply(id, "error");
        if (r.through && *offset > *r.through)
            return reply(id, "error");
        r.offset = *offset;
        if (folders)
            r.count = 64;
    }
    if (item || search) {
        clear_item();
        latestItem = item ? id : 0;
        body.select(0);
    }
    if (item)
        r.keep_transfer = fileBusy();
    send(id, r);
}
} // namespace ost2pst::gui::ws
