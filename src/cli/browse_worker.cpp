#include "browse_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <mutex>
#include <set>
#include <thread>

#include "message_export.h"

#define NOMINMAX
#include <windows.h>

#include "openmailstudio/msg/browse.h"
#include "openmailstudio/msg/standalone_file.h"

#include "../gui/browse_protocol.h"
#include "attachment_center.h"
#include "browse_preview.h"

namespace openmailstudio::cli {
namespace {
namespace wire = gui::browse;
using gui::Json;
using wire::boolean;
using wire::number;
using wire::string;
uint64_t worker_memory_budget() {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    if (QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &limits,
                                  sizeof(limits), nullptr) &&
        (limits.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_PROCESS_MEMORY))
        return limits.ProcessMemoryLimit;
    return msg::viewer_limits::worker_commit; // Standalone worker, no host-applied limit.
}
bool write_reply(const Json& value) {
    auto line = wire::encode(value);
    if (line.size() > gui::kMaxJsonBytes) {
        auto frame = wire::object();
        for (auto key : {"browse", "id", "op", "generation", "snapshot"})
            if (auto field = value.at(key))
                frame.object.emplace(key, *field);
        frame.object["done"] = boolean(true);
        frame.object["status"] = string("error");
        frame.object["data"] = wire::object();
        frame.object["data"].object["code"] = string("browse.response_limit");
        line = wire::encode(frame);
    }
    return std::fwrite(line.data(), 1, line.size(), stdout) == line.size() &&
           std::fputc('\n', stdout) != EOF && std::fflush(stdout) == 0;
}
std::wstring wide(const std::string& s) {
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                                    static_cast<int>(s.size()), nullptr, 0);
    if (count <= 0 || count > 32760)
        return {};
    std::wstring out(count, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()),
                        out.data(), count);
    return out;
}
} // namespace
int run_browse_worker(void (*beforeRequest)()) {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<wire::Request> queue;
    std::set<uint64_t> canceled_ids, outstanding;
    uint64_t active_id =
        0; // protected by mutex; only the engine reads active_canceled while working
    std::atomic<bool> active_canceled{false};
    std::atomic<bool> failed{false};
    bool input_done = false;
    auto serve = [&] {
        std::unique_ptr<msg::BrowseSession> session;
        AttachmentCenter center;
        std::unique_ptr<msg::StandaloneFile> single;
        std::unique_ptr<PreparedMessageExport> prepared_export;
        uint64_t export_token = 0;
        BrowsePreview previews;
        static_assert(wire::kAttachmentLimit == msg::kBrowseAttachmentBytes);
        struct FileTransfer {
            uint64_t message = 0, child = 0, next = 0;
            util::SharedBytes bytes;
        } file;
        auto clear_render = [&] {
            center.reset();
            prepared_export.reset();
            export_token = 0;
            file = {};
            previews.clear();
        };
        uint64_t generation = 0;
        bool negotiated = false;
        bool workspace = false;
        unsigned decode_threads = 2;
        for (;;) {
            wire::Request r;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [&] { return failed || !queue.empty() || input_done; });
                if (failed || queue.empty())
                    break;
                r = std::move(queue.front());
                queue.pop_front();
                active_id = r.id;
                active_canceled.store(canceled_ids.count(r.id) != 0, std::memory_order_relaxed);
            }
            if (beforeRequest)
                beforeRequest();
            auto list_update = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            const bool list_progress = r.progress && (r.op == "page" || r.op == "search_page");
            const bool write_progress = r.progress && r.op == "export_prepare" && r.format != "pst";
            auto cancel = [&] {
                if ((list_progress || write_progress) &&
                    std::chrono::steady_clock::now() >= list_update) {
                    list_update = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                    auto frame = wire::object();
                    frame.object["phase"] = string(list_progress ? "list" : "write");
                    if (!write_reply(wire::response(r, r.generation, r.snapshot, "progress",
                                                    std::move(frame))))
                        failed = true;
                }
                return active_canceled.load(std::memory_order_relaxed) ||
                       failed.load(std::memory_order_relaxed);
            };
            BrowseReply outcome;
            auto& [data, status] = outcome;
            try {
                if (r.op == "hello") {
                    if (negotiated)
                        outcome.error("browse.already_negotiated");
                    else {
                        negotiated = true;
                        data.object = {
                            {"version", number(1)},
                            {"readonly", boolean(true)},
                            {"page_size", number(msg::kBrowsePageSize)},
                            {"body_bytes", number(msg::kBrowseBodyBytes)},
                            {"resource_bytes", number(msg::kBrowseResourceBytes)},
                            {"attachments", boolean(false)},
                            {"attachment_metadata", boolean(true)},
                            {"center", boolean(true)},
                            {"workspace", boolean(true)},
                            {"attachment_save_limit", number(msg::kBrowseAttachmentBytes)},
                            {"search", boolean(true)},
                            {"formatted", boolean(true)}};
                        data.object["export_eml"] = boolean(true);
                        data.object["export_msg"] = boolean(false);
                    }
                } else if (!negotiated)
                    outcome.error("browse.handshake_required");
                else if (r.op == "configure") {
                    decode_threads = r.decode_threads;
                    if (session) {
                        session->decode_threads(decode_threads);
                        session->worker_memory_budget(worker_memory_budget());
                    }
                    data.object["decode_threads"] = number(decode_threads);
                } else if (r.op == "cancel" || r.op == "close") {
                    if (r.op == "close") {
                        clear_render();
                        session.reset();
                        single.reset();
                    }
                } else if (cancel())
                    outcome.error("browse.canceled");
                else if (r.op == "open") {
                    workspace = r.workspace;
                    clear_render();
                    session.reset();
                    single.reset();
                    ++generation;
                    msg::BrowseOpenProgress progress;
                    ltp::RecoveryProgress scan_progress;
                    auto next_update = std::chrono::steady_clock::now();
                    auto step = ltp::RecoveryStep::read;
                    uint64_t scan_done = 0, scan_total = 0;
                    if ((r.recover || r.auto_preview) && r.progress)
                        scan_progress = [&](ltp::RecoveryStep stage, uint64_t done,
                                            uint64_t total) {
                            const bool changed = stage != step || total != scan_total ||
                                                 (done == total && done != scan_done);
                            step = stage;
                            scan_done = done;
                            scan_total = total;
                            const auto now = std::chrono::steady_clock::now();
                            if (!changed && now < next_update)
                                return;
                            next_update = now + std::chrono::milliseconds(120);
                            auto update = wire::object();
                            update.object = {
                                {"phase", string(r.recover ? "recovery_scan" : "preview_index")},
                                {"step", number(static_cast<unsigned>(stage))},
                                {"completed", number(done)},
                                {"total", number(total)}};
                            if (!write_reply(wire::response(r, generation, "", "progress",
                                                            std::move(update))))
                                failed = true;
                        };
                    if (r.progress)
                        progress = [&](uint64_t bytes, uint64_t total) {
                            if (scan_progress && (r.recover || step != ltp::RecoveryStep::read)) {
                                // Unknown-total index heartbeats repeat the last real
                                // measurement. They must not reset the recovery bar.
                                if (total)
                                    scan_progress(ltp::RecoveryStep::read, bytes, total);
                                else
                                    scan_progress(step, scan_done, scan_total);
                                return;
                            }
                            auto now = std::chrono::steady_clock::now();
                            if (bytes && bytes < total && now < next_update)
                                return;
                            next_update = now + std::chrono::milliseconds(120);
                            auto update = wire::object();
                            update.object["phase"] = string(total ? "read" : "index");
                            if (total) {
                                update.object["bytes"] = number(bytes);
                                update.object["total"] = number(total);
                            }
                            if (!write_reply(wire::response(r, generation, "", "progress",
                                                            std::move(update))))
                                failed = true;
                        };
                    auto path = wide(r.path);
                    auto ext = std::filesystem::path(path).extension().wstring();
                    const bool standalone =
                        !_wcsicmp(ext.c_str(), L".eml") || !_wcsicmp(ext.c_str(), L".msg");
                    if (standalone && r.recover)
                        outcome.error("recovery.session");
                    else if (standalone) {
                        auto opened = msg::StandaloneFile::open(
                            path, !_wcsicmp(ext.c_str(), L".msg"), cancel);
                        if (!opened.ok())
                            outcome.report(opened.error());
                        else {
                            single = opened.take();
                            data.object = {{"folders", number(0)},
                                           {"source_kind", string(single->kind)},
                                           {"export_msg", boolean(false)},
                                           {"export_eml", boolean(false)},
                                           {"nid", number(msg::StandaloneFile::root)}};
                        }
                    } else {
                        auto opened =
                            r.recover
                                ? msg::BrowseSession::recover(
                                      path, cancel, progress, scan_progress,
                                      {r.recovery_mode == "deleted" ? ltp::RecoveryMode::deleted
                                       : r.recovery_mode == "deep"  ? ltp::RecoveryMode::deep
                                                                    : ltp::RecoveryMode::strict,
                                       r.keep_partial})
                                : msg::BrowseSession::open(path, cancel, progress, r.auto_preview,
                                                           scan_progress);
                        if (!opened.ok())
                            outcome.report(opened.error());
                        else {
                            session = opened.take();
                            session->worker_memory_budget(worker_memory_budget());
                            if (session) {
                                session->decode_threads(decode_threads);
                                data.object["folders"] = number(session->folders().size());
                                if (const auto* result = session->index_preview()) {
                                    // Index evidence never grants the verified-session export
                                    // capability.
                                    auto preview = wire::object();
                                    preview.object = {
                                        {"found", number(result->found)},
                                        {"field", string(result->field)},
                                        {"offset", number(result->offset)},
                                        {"relocated", number(result->index.relocated_pages)},
                                        {"missing", number(result->index.missing_pages)},
                                        {"ambiguous", number(result->index.ambiguous_pages)}};
                                    data.object["preview"] = std::move(preview);
                                }
                                if (const auto* e = session->recovery()) {
                                    auto stats = wire::object();
                                    stats.object = {{"confirmed", number(e->confirmed)},
                                                    {"ambiguous", number(e->ambiguous)},
                                                    {"unreadable", number(e->unreadable)},
                                                    {"ambiguous_pages", number(e->ambiguous_pages)},
                                                    {"missing_pages", number(e->missing_pages)},
                                                    {"bad_blocks", number(e->bad_blocks)}};
                                    if (!r.recovery_mode.empty()) {
                                        stats.object["mode"] = string(r.recovery_mode);
                                        stats.object["blocks"] = number(e->scanned_blocks);
                                        stats.object["detached"] = number(e->detached);
                                        stats.object["conflicts"] = number(e->conflicts);
                                        stats.object["partial"] = number(e->partial);
                                        stats.object["header_damaged"] = boolean(e->header_damaged);
                                        if (e->reconstructed && e->confirmed)
                                            stats.object["reconstructed"] = boolean(true);
                                        if (e->corrected_bits)
                                            stats.object["corrected_bits"] =
                                                number(e->corrected_bits);
                                        if (e->repaired_attachments)
                                            stats.object["repaired_attachments"] =
                                                number(e->repaired_attachments);
                                    }
                                    if (!e->review.empty())
                                        data.object["review_count"] = number(e->review.size());
                                    data.object["recovery"] = std::move(stats);
                                }
                                data.object["source_kind"] =
                                    string(session->is_pst() ? "pst" : "ost");
                                data.object["export_msg"] =
                                    boolean(!session->index_preview() && session->can_export_msg());
                            }
                        }
                    }
                } else if ((!session && !single) || generation != r.generation ||
                           (single ? single->snapshot : session->snapshot()) != r.snapshot)
                    outcome.error("browse.stale_session");
                else if (r.op == "unload") {
                    clear_render();
                    session.reset();
                    single.reset();
                } else {
                    auto stable = single ? util::Status{} : session->check_source();
                    if (!stable.ok())
                        outcome.report(stable.error());
                    else if (single && !(r.op == "render_resource" || r.op == "render_close" ||
                                         (r.nid == msg::StandaloneFile::root &&
                                          (r.op == "item" || r.op == "render" ||
                                           r.op == "attachment_chunk" || r.op == "recipients"))))
                        outcome.error("file.unsupported_operation");
                    else if (r.op == "center") {
                        try {
                            r.workspace = workspace;
                            auto why =
                                center.execute(*session, r, data, cancel, worker_memory_budget());
                            if (!why.empty())
                                outcome.error(why.c_str());
                        } catch (const std::bad_alloc&) {
                            center.reset();
                            session->center_release();
                            outcome.error("center.resource_limit");
                        } catch (const std::exception&) {
                            center.reset();
                            session->center_release();
                            outcome.error("center.internal");
                        }
                    } else if (r.op == "check_pst") {
                        auto checked = session->check_pst(cancel, [&](const char* phase) {
                            if (!r.progress)
                                return;
                            auto update = wire::object();
                            update.object["phase"] = string(phase);
                            if (!write_reply(wire::response(r, r.generation, r.snapshot, "progress",
                                                            std::move(update))))
                                failed = true;
                        });
                        if (!checked.ok())
                            outcome.report(checked.error());
                        else
                            data.object["clean"] = boolean(true);
                    } else if (r.op == "export_prepare") {
                        if (session->index_preview())
                            outcome.error("recovery.verification_required");
                        else if (prepared_export)
                            outcome.error("export.busy");
                        else {
                            RebuildProgress progress;
                            std::chrono::steady_clock::time_point next_update{};
                            if (r.progress) {
                                progress = [&](uint64_t completed, uint64_t total) {
                                    const auto now = std::chrono::steady_clock::now();
                                    if (completed && completed < total && now < next_update)
                                        return;
                                    next_update = now + std::chrono::milliseconds(150);
                                    auto update = wire::object();
                                    update.object["phase"] =
                                        string(completed == total ? "finalize" : "messages");
                                    if (completed < total) {
                                        update.object["completed"] = number(completed);
                                        update.object["total"] = number(total);
                                    }
                                    if (!write_reply(wire::response(r, r.generation, r.snapshot,
                                                                    "progress", std::move(update))))
                                        failed = true;
                                };
                            }
                            auto prepared = PreparedMessageExport::prepare(
                                *session, uint32_t(r.nid), wide(r.path), r.format, cancel, progress,
                                r.allow_space_estimate);
                            if (!prepared.ok())
                                outcome.report(prepared.error());
                            else {
                                prepared_export = prepared.take();
                                export_token = r.id;
                                data.object = {{"token", number(export_token)},
                                               {"bytes", number(prepared_export->size())},
                                               {"format", string(r.format)}};
                                auto notices = wire::array();
                                for (const auto& code : prepared_export->notices())
                                    notices.array.push_back(string(code));
                                data.object["notices"] = std::move(notices);
                            }
                        }
                    } else if (r.op == "export_commit" || r.op == "export_abort") {
                        if (!prepared_export || export_token != r.token)
                            outcome.error("export.stale_token");
                        else {
                            auto size = prepared_export->size();
                            auto format = prepared_export->format();
                            auto notices = wire::array();
                            for (const auto& code : prepared_export->notices())
                                notices.array.push_back(string(code));
                            util::Status committed;
                            if (r.op == "export_commit")
                                committed = prepared_export->commit(*session, cancel);
                            prepared_export.reset();
                            export_token = 0;
                            if (!committed.ok())
                                outcome.report(committed.error());
                            else {
                                data.object = {{"token", number(r.token)},
                                               {"bytes", number(size)},
                                               {"format", string(format)}};
                                if (r.op == "export_commit")
                                    data.object["notices"] = std::move(notices);
                            }
                        }
                    } else if (r.op == "review_page") {
                        const auto* result = session->recovery();
                        if (!result)
                            outcome.error("recovery.session");
                        else if (r.offset > result->review.size())
                            outcome.error("browse.page_offset");
                        else {
                            auto rows = wire::array();
                            for (size_t i = static_cast<size_t>(r.offset);
                                 i < result->review.size() && rows.array.size() < r.count; ++i) {
                                auto subject = session->recovery_subject(i, cancel);
                                if (!subject.ok()) {
                                    outcome.report(subject.error());
                                    break;
                                }
                                const auto& entry = result->review[i];
                                auto row = wire::object();
                                row.object = {{"nid", number(entry.nid)},
                                              {"subject", string(subject.take())},
                                              {"reason", string(wire::kReviewReasons.at(
                                                             static_cast<size_t>(entry.reason)))}};
                                rows.array.push_back(std::move(row));
                            }
                            data.object = {{"total", number(result->review.size())},
                                           {"offset", number(r.offset)},
                                           {"items", std::move(rows)}};
                        }
                    } else if (r.op == "folders") {
                        const auto& folders = session->folders();
                        if (r.offset > folders.size())
                            outcome.error("browse.page_offset");
                        else {
                            auto rows = wire::array();
                            for (size_t i = static_cast<size_t>(r.offset);
                                 i < folders.size() && rows.array.size() < r.count; ++i) {
                                const auto& f = folders[i];
                                Json row = wire::object();
                                row.object = {{"nid", number(f.nid)},
                                              {"parent", number(f.parent)},
                                              {"name", string(f.name)},
                                              {"mail_visible", boolean(f.mail_visible)},
                                              {"module", string(f.module)},
                                              {"inbox", boolean(f.inbox)},
                                              {"state", string(f.state)},
                                              {"normal", number(f.normal)},
                                              {"associated", number(f.associated)}};
                                rows.array.push_back(std::move(row));
                            }
                            data.object = {{"total", number(folders.size())},
                                           {"offset", number(r.offset)},
                                           {"folders", std::move(rows)}};
                        }
                    } else if (r.op == "recipients") {
                        auto page =
                            single ? single->recipients(r.offset, r.count, r.calendar_guests)
                                   : session->recipients(static_cast<uint32_t>(r.nid), r.offset,
                                                         static_cast<size_t>(r.count), cancel);
                        if (!page.ok())
                            outcome.report(page.error());
                        else {
                            auto rows = wire::array();
                            for (const auto& p : page.value().rows) {
                                auto row = wire::object();
                                row.object = {{"role", string(p.role)},
                                              {"name", string(p.name)},
                                              {"address", string(p.address)}};
                                if (p.organizer)
                                    row.object.emplace("organizer", boolean(true));
                                rows.array.push_back(std::move(row));
                            }
                            data.object = {{"nid", number(r.nid)},
                                           {"offset", number(r.offset)},
                                           {"total", number(page.value().total)},
                                           {"partial", boolean(page.value().partial)},
                                           {"rows", std::move(rows)}};
                        }
                    } else if (r.op == "page") {
                        // Scrolling loads headers without changing the selected message or its
                        // transfer.
                        auto page = session->page(static_cast<uint32_t>(r.nid), r.offset,
                                                  static_cast<size_t>(r.count), r.associated,
                                                  cancel, r.view);
                        if (!page.ok())
                            outcome.report(page.error());
                        else {
                            auto rows = wire::array();
                            for (const auto& item : page.value().items)
                                rows.array.push_back(item_json(item, false));
                            data.object = {{"total", number(page.value().total)},
                                           {"offset", number(r.offset)},
                                           {"folder", number(r.nid)},
                                           {"associated", boolean(r.associated)},
                                           {"items", std::move(rows)}};
                        }
                    } else if (r.op == "search" || r.op == "search_step") {
                        auto progress =
                            r.op == "search"
                                ? session->search_begin(r.id, r.query, static_cast<uint32_t>(r.nid),
                                                        r.include_body, r.subfolders, r.criteria)
                                : session->search_step(r.token, cancel);
                        if (!progress.ok())
                            outcome.report(progress.error());
                        else
                            data = search_json(progress.value());
                    } else if (r.op == "search_page") {
                        auto page = session->search_page(
                            r.token, r.offset, static_cast<size_t>(r.count), cancel,
                            r.ordered_search ? std::optional(r.view) : std::nullopt, r.through,
                            r.anchor);
                        if (!page.ok())
                            outcome.report(page.error());
                        else {
                            auto rows = wire::array();
                            for (const auto& item : page.value().items)
                                rows.array.push_back(item_json(item, false));
                            data.object = {{"token", number(r.token)},
                                           {"total", number(page.value().total)},
                                           {"offset", number(r.offset)},
                                           {"items", std::move(rows)}};
                            if (page.value().anchor_index)
                                data.object["anchor_index"] = number(*page.value().anchor_index);
                        }
                    } else if (r.op == "item" || r.op == "agenda_item") {
                        if (r.op == "item" && !r.keep_transfer)
                            file = {};
                        util::Result<msg::BrowseItem> item =
                            single ? util::Result<msg::BrowseItem>(single->item(r.window_day))
                                   : session->item(static_cast<uint32_t>(r.nid), cancel,
                                                   r.window_day, r.op == "agenda_item");
                        if (!item.ok())
                            outcome.report(item.error());
                        else
                            data = item_json(item.value(), true);
                        if (single && !single->security.empty())
                            data.object["security"] = string(single->security);
                        if (single && single->calendar_guests)
                            data.object["calendar_roster"] = boolean(true);
                        if (single && single->locale_encoding)
                            data.object["locale_encoding"] = boolean(true);
                    } else if (r.op == "attachment_chunk") {
                        if (!r.offset) {
                            file = {};
                            auto loaded =
                                single
                                    ? single->attachment(static_cast<uint32_t>(r.attachment))
                                    : session->attachment_file(static_cast<uint32_t>(r.nid),
                                                               static_cast<uint32_t>(r.attachment),
                                                               cancel);
                            // Method 5 has no raw file stream. Resolve it under the same
                            // visibility and size checks as the attachment center.
                            if (!single && !loaded.ok() &&
                                loaded.error().field == "browse.not_attachment") {
                                auto entry = session->reader_embedded(
                                    static_cast<uint32_t>(r.nid),
                                    static_cast<uint32_t>(r.attachment), cancel);
                                if (entry.ok())
                                    loaded = center_io::content(*session, entry.value(), cancel);
                                else
                                    loaded = entry.error();
                            }
                            if (!loaded.ok())
                                outcome.report(loaded.error());
                            else
                                file = {r.nid, r.attachment, 0, loaded.take()};
                        }
                        if (status == "ok") {
                            if (!file.message || r.nid != file.message ||
                                r.attachment != file.child || r.offset != file.next)
                                outcome.error("browse.attachment_range");
                            else {
                                auto total = file.bytes->size();
                                size_t n = size_t(
                                    std::min<uint64_t>(wire::kAttachmentChunk, total - file.next));
                                size_t end = size_t(file.next) + n;
                                std::vector<uint8_t> chunk(n);
                                auto read = file.bytes->read_at(file.next, chunk.data(), n);
                                if (!read.ok()) {
                                    outcome.report(read.error());
                                    file = {};
                                } else {
                                    auto hex = chunk_hex(chunk);
                                    bool more = end < total;
                                    data.object = {{"nid", number(r.nid)},
                                                   {"attachment", number(r.attachment)},
                                                   {"offset", number(r.offset)},
                                                   {"total", number(total)},
                                                   {"hex", string(std::move(hex))},
                                                   {"more", boolean(more)}};
                                    if (more)
                                        file.next = end;
                                    else
                                        file = {};
                                }
                            }
                        }
                    } else if (r.op == "resource") {
                        auto resource = session->resource(
                            static_cast<uint32_t>(r.nid), static_cast<uint16_t>(r.property),
                            r.offset, static_cast<size_t>(r.count), cancel);
                        if (!resource.ok())
                            outcome.report(resource.error());
                        else {
                            auto hex = chunk_hex(resource.value().bytes);
                            data.object = {
                                {"nid", number(r.nid)},
                                {"property", number(r.property)},
                                {"property_type", number(resource.value().property_type)},
                                {"offset", number(r.offset)},
                                {"hex", string(std::move(hex))},
                                {"more", boolean(resource.value().more)}};
                        }
                    } else if (r.op == "render") {

                        previews.render(r, session.get(), single.get(), cancel, outcome);
                    } else if (r.op == "render_close") {
                        if (!previews.close(r.token))
                            outcome.error("preview.stale");
                        else
                            data.object["token"] = number(r.token);
                    } else if (r.op == "render_resource") {
                        previews.resource(r, session.get(), single.get(), cancel, outcome);
                    } else if (r.op == "stats") {
                        const auto& m = session->metrics();
                        auto findings = wire::object();
                        for (const auto& [code, count] : m.search_findings)
                            findings.object[code] = number(count);
                        data.object = {
                            {"index_builds", number(m.index_builds)},
                            {"center_scanned", number(center.scanned())},
                            {"index_bytes", number(m.index_bytes)},
                            {"pc_reads", number(m.pc_reads)},
                            {"value_reads", number(m.value_reads)},
                            {"body_reads", number(m.body_reads)},
                            {"block_reads", number(m.block_reads)},
                            {"block_cache_hits", number(m.block_cache_hits)},
                            {"pc_reuses", number(m.pc_reuses)},
                            {"body_cache_hits", number(m.body_cache_hits)},
                            {"body_cache_bytes", number(m.body_cache_bytes)},
                            {"sort_key_budget", number(m.sort_key_budget)},
                            {"image_cache_bytes", number(previews.cached_bytes())},
                            {"image_cache_entries", number(previews.cached_images())},
                            {"decode_threads", number(decode_threads)},
                            {"recipient_table_reads", number(m.recipient_table_reads)},
                            {"header_cache_hits", number(m.header_cache_hits)},
                            {"parallel_bodies", number(m.parallel_bodies)},
                            {"parallel_peak_bytes", number(m.parallel_peak_bytes)},
                            {"search_headers_us", number(m.search_headers_us)},
                            {"search_body_us", number(m.search_body_us)},
                            {"search_decode_us", number(m.search_decode_us)},
                            {"attachment_payload_reads", number(m.attachment_payload_reads)}};
                        data.object["search_findings"] = std::move(findings);
                    }
                }
                if (r.op != "hello" && r.op != "cancel" && r.op != "close" &&
                    r.op != "export_commit" && cancel()) {
                    if (r.op == "export_prepare") {
                        prepared_export.reset();
                        export_token = 0;
                    }
                    if (r.op == "render")
                        previews.close(r.id);
                    if (r.op == "center")
                        center.cancel_reply(outcome);
                    else
                        outcome.error("browse.canceled");
                }
            } catch (const std::bad_alloc&) {
                clear_render();
                session.reset();
                single.reset();
                outcome.error("browse.resource_limit");
            } catch (...) {
                clear_render();
                session.reset();
                single.reset();
                outcome.error("browse.internal");
            }
            // A commit canceled before dispatch must release its preparation as well.
            // Stale requests must never discard another session's transaction.
            if (status != "ok" && (r.op == "export_commit" || r.op == "export_abort") &&
                prepared_export && r.token == export_token && session &&
                r.generation == generation && r.snapshot == session->snapshot()) {
                prepared_export.reset();
                export_token = 0;
            }
            auto reply = wire::response(r, r.generation ? r.generation : generation,
                                        r.generation ? r.snapshot
                                        : session    ? session->snapshot()
                                        : single     ? single->snapshot
                                                     : "",
                                        status, std::move(data));
            if (!write_reply(reply)) {
                failed = true;
                break;
            }
            {
                std::lock_guard lock(mutex);
                outstanding.erase(r.id);
                canceled_ids.erase(r.id);
                active_id = 0;
            }
            if (r.op == "close")
                break;
        }
    };
    auto read_commands = [&] {
        uint64_t last_id = 0;
        std::string line;
        while (!failed) {
            int c = std::getchar();
            if (c == EOF) {
                if (!line.empty())
                    failed = true;
                break;
            }
            if (c != '\n') {
                if (line.size() == wire::kCommandBytes) {
                    failed = true;
                    break;
                }
                line += static_cast<char>(c);
                continue;
            }
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            auto request = wire::decode_request(line);
            line.clear();
            if (!request || request->id <= last_id) {
                failed = true;
                break;
            }
            last_id = request->id;
            const bool closing = request->op == "close";
            {
                std::lock_guard lock(mutex);
                if (queue.size() == wire::kPending) {
                    failed = true;
                    break;
                }
                if (request->op == "cancel" && outstanding.count(request->target)) {
                    canceled_ids.insert(request->target);
                    if (active_id == request->target)
                        active_canceled.store(true, std::memory_order_relaxed);
                }
                outstanding.insert(request->id);
                queue.push_back(std::move(*request));
            }
            wake.notify_one();
            if (closing)
                break;
        }
        {
            std::lock_guard lock(mutex);
            input_done = true;
        }
        wake.notify_one();
    };
    std::thread reader(read_commands);
    serve();
    if (failed) {
        // A failed write leaves the peer waiting for a reply. Retry cancellation
        // across the small race between the reader's stop check and its CRT read.
        while (WaitForSingleObject(reader.native_handle(), 10) == WAIT_TIMEOUT)
            CancelSynchronousIo(reader.native_handle());
    }
    reader.join();
    return failed ? 1 : 0;
}
} // namespace openmailstudio::cli
