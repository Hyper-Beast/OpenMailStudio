#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
// Windows extension headers require the base types first.
// clang-format off
#include <windows.h>
#include <commdlg.h>
// clang-format on
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "ost2pst/util/workspace.h"

#include "browse_host.h"
#include "multi_workspace.h"
#include "recovery_filename.h"
#include "workspace_attachment.h"
#include "workspace_body.h"
#include "workspace_ocr.h"
#include "workspace_brand.h"
#include "workspace_columns.h"
#include "workspace_export_tree.h"
#include "workspace_pdf.h"
#include "workspace_recent.h"
#include "workspace_shell_files.h"

namespace ost2pst::gui {
namespace ws {
namespace wire = browse;
inline std::string utf8(std::wstring_view s) {
    auto n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(),
                                 static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    if (n)
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()),
                            out.data(), n, nullptr, nullptr);
    return out;
}
inline std::wstring wide(std::string_view s) {
    auto n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                                 static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(n, L'\0');
    if (n)
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()),
                            out.data(), n);
    return out;
}
inline constexpr UINT pick_file = WM_APP + 42;
inline constexpr UINT attachment_action = WM_APP + 43, attachment_popup = WM_APP + 44;
inline constexpr UINT mail_export_dialog = WM_APP + 45;
inline constexpr UINT batch_folder_dialog = WM_APP + 46;
inline constexpr UINT recent_checked = WM_APP + 53;
inline constexpr UINT workspace_dialog = WM_APP + 72;
class Session {
  public:
    HWND window{};
    std::wstring worker;
    std::wstring startupPath;
    std::function<void(const Json&)> post;
    std::function<bool(uint32_t, const std::string&, const Json&)> openReader;
    ShellFiles::Launch launchAttachment = ShellFiles::system_open;
    ShellFiles::Reader openEmbedded;
    PictureRecognizer recognizer = recognizePicture;
    std::function<void()> focusShell;
    std::shared_ptr<void> embeddedCopy;
    std::function<bool(const std::wstring&, const std::string&)> openFileWindow;
    std::function<void(const std::wstring&)> recordOpened;
    RecentFiles recent;
    uint64_t recentRevision = 0;
    struct RecentProbe {
        std::mutex mutex;
        HWND target{};
        WPARAM token{};
    };
    std::shared_ptr<RecentProbe> recentProbe;
    void cancelRecentProbe() {
        if (auto probe = std::exchange(recentProbe, {})) {
            std::lock_guard lock(probe->mutex);
            probe->target = nullptr;
        }
    }
    std::wstring recentPath;
    Json recentData() {
        auto rows = wire::array();
        for (const auto& entry : recent.list()) {
            auto row = wire::object();
            row.object = {{"id", wire::number(entry.id)},
                          {"name", wire::string(utf8(entry.path.filename().wstring()))},
                          {"path", wire::string(utf8(entry.path.wstring()))}};
            rows.array.push_back(std::move(row));
        }
        auto data = wire::object();
        data.object = {{"files", std::move(rows)}, {"revision", wire::number(++recentRevision)}};
        return data;
    }
    void checkedRecent(WPARAM token, bool missing) {
        if (!recentProbe || recentProbe->token != token || !picking)
            return;
        cancelRecentProbe();
        const auto id = std::exchange(picking, 0);
        auto path = std::exchange(recentPath, {});
        if (missing) {
            auto data = wire::object();
            data.object["code"] = wire::string("recent.missing");
            return reply(id, "error", std::move(data));
        }
        openSource(id, path);
    }
    bool standaloneWindow = false;
    std::function<void()> closeReaders;
    std::function<bool(std::function<void(IStream*)>)> printPdf;
    std::function<BOOL(OPENFILENAMEW*)> choosePdfFile = GetSaveFileNameW;
    std::function<bool(const std::string&, const std::wstring&)> openConverter;
    std::function<bool(const std::string&, const std::wstring&, bool)> openRecovery;
    std::function<bool(const std::wstring&)> viewRebuilt;
    bool offerRebuilt(const std::wstring& path) {
        if (path.empty() || recoveryBusy() || !IsWindowEnabled(window))
            return false;
        rebuiltFile = {++handoffs, path};
        auto data = wire::object();
        data.object["ticket"] = wire::number(rebuiltFile.ticket);
        reply(0, "rebuilt_ready", std::move(data));
        return true;
    }
    // A recovery window owns its selected path even between scans. The web page
    // only returns the revision of the selection the user saw.
    bool recoveryWindow = false;
    std::string recoveryLang;
    std::wstring recoverySource;
    uint64_t recoveryRevision = 1;
    bool scanOnHandoff = false;
    bool fromMailbox = false;
    bool recoveryBusy() const { return picking || opening || fileBusy(); }
    bool archiveBusy() const {
        return workspaceBusy() || generation || recoveryBusy() || centerBatch || centerPicker ||
               !centerPending.empty();
    }
    bool recoveryWriting() const { return fileBusy(); }
    bool savingRebuiltPst() const {
        return recoveryWindow && mailExport.id && mailExport.format == "pst" && mailExport.request;
    }
    Json recoveryInfo() const {
        auto d = wire::object();
        d.object = {{"source", wire::string(utf8(recoverySource))},
                    {"lang", wire::string(recoveryLang)},
                    {"revision", wire::number(recoveryRevision)}};
        if (scanOnHandoff)
            d.object["start_scan"] = wire::boolean(true);
        d.object["from_mailbox"] = wire::boolean(fromMailbox);
        return d;
    }
    void selectRecovery(const std::wstring& path, bool scan = false) {
        release("closed");
        recoverySource = path;
        fromMailbox = scan;
        scanOnHandoff = scan;
        ++recoveryRevision;
        reply(0, "recovery_source", recoveryInfo());
    }
    std::wstring sourceFilename() const { return wide(name); }
    uint32_t boundNid = 0;
    Json readerTerms = wire::array();
    void setReaderLanguage(const std::string& lang) {
        readerLang = lang;
        auto data = wire::object();
        data.object["lang"] = wire::string(lang);
        reply(0, "reader_language", std::move(data));
    }
    static bool validTerms(const Json* terms) {
        return terms && terms->kind == Json::Kind::kArray && terms->array.size() <= 32 &&
               std::all_of(terms->array.begin(), terms->array.end(), [](const Json& t) {
                   return t.kind == Json::Kind::kString && !t.text.empty() &&
                          t.text.size() <= 256 && t.text.find('\0') == std::string::npos;
               });
    }
    void bindReader(Session& source, uint32_t nid, std::string lang) {
        mailbox = &source;
        boundNid = nid;
        readerLang = std::move(lang);
        generation = source.generation;
        snapshot = source.snapshot;
        epoch = source.epoch;
        origin = source.origin;
        canExportEml = source.canExportEml;
        sourceKind = source.sourceKind;
        canExportMsg = source.canExportMsg;
        group = source.group;
        source.views.insert(this);
    }
    void retireReader() {
        endPdf();
        clear_item();
        latestItem = 0;
        body.retire();
    }
    bool settled() const {
        return standaloneWindow ||
               (body.settled() && !mailExport.id && mailbox &&
                std::none_of(mailbox->routes.begin(), mailbox->routes.end(),
                             [this](const auto& slot) { return slot.second == this; }));
    }
    void unbindReader() {
        if (mailbox)
            mailbox->views.erase(this);
        mailbox = nullptr;
    }
    void initializeBody() {
        if (!group)
            group = OfflinePreview::environment_group();
        body.initialize(
            window,
            [this](browse::Request r) {
                return generation && generation == r.generation && r.snapshot == snapshot
                           ? submit(std::move(r))
                           : uint64_t(0);
            },
            group);
    }
    void resizeBody() { body.position(); }
    std::shared_ptr<const PreviewPicture> picture(const std::wstring& path) const {
        const auto prefix = L"picture/" + std::to_wstring(galleryId) + L"/";
        for (size_t i = 0; i < gallery.files.size(); ++i)
            if (path == prefix + std::to_wstring(i))
                return gallery.files[i];
        return {};
    }
    void bodyChanged() {
        if (ocr && ocr->done.load()) {
            auto job = std::move(ocr);
            if (job->gallery != galleryId || gallery.files.empty())
                reply(job->id, "stale");
            else {
                auto result = wire::object();
                const auto& recognized = job->result;
                result.object["text"] = wire::string(utf8(recognized.text));
                result.object["width"] = wire::number(recognized.width);
                result.object["height"] = wire::number(recognized.height);
                result.object["angle"] = wire::string(std::to_string(recognized.angle));
                result.object["engine"] = wire::string(recognized.oneOcr ? "oneocr" : "windows");
                auto boxes = wire::array();
                boxes.array.reserve(recognized.boxes.size());
                for (const auto& box : recognized.boxes) {
                    auto row = wire::array();
                    row.array = {wire::number(box.start), wire::number(box.length),
                                 wire::number(box.x), wire::number(box.y),
                                 wire::number(box.width), wire::number(box.height),
                                 wire::number(box.clockwiseMilliDegrees)};
                    boxes.array.push_back(std::move(row));
                }
                result.object["boxes"] = std::move(boxes);
                reply(job->id, job->result.status, std::move(result));
            }
        }
        auto clicked = body.takePictures();
        auto phase = body.changedPhase(!clicked.files.empty());
        if (phase.empty())
            return;
        auto data = wire::object();
        data.object = {{"nid", wire::number(body.selected())},
                       {"phase", wire::string(phase)},
                       {"external_images", wire::boolean(body.externalImages())}};
        if (body.htmlEncodingFallback())
            data.object["html_encoding_fallback"] = wire::boolean(true);
        if (auto mode = body.tableMode(); !mode.empty())
            data.object["table_mode"] = wire::string(mode);
        if (!clicked.files.empty() && itemNid == body.selected()) {
            gallery = std::move(clicked);
            auto info = wire::object();
            info.object = {{"id", wire::number(++galleryId)}, {"index", wire::number(gallery.index)},
                           {"count", wire::number(gallery.files.size())}};
            data.object["gallery"] = std::move(info);
            if (focusShell)
                focusShell();
        }
        reply(0, "body", std::move(data));
    }
    void reply(uint64_t id, const std::string& status, Json data = wire::object()) {
        auto j = wire::object();
        j.object = {{"id", wire::number(id)},
                    {"status", wire::string(status)},
                    {"session", wire::number(epoch)},
                    {"data", std::move(data)}};
        post(j);
    }
    void release(const std::string& reason, bool keep_worker = false) {
        if (mailbox)
            return mailbox->release(reason);
        if (std::exchange(stagedWorkspace, false))
            multi.reset();
        host.budget.release_source(origin.id);
        centerLease = 0;
        centerBatch = false;
        centerPending.clear();
        host.sources.close(origin);
        if (centerPicker)
            reply(centerPicker, "canceled");
        centerPicker = 0;
        centerRequest = {};
        origin = {};
        if (closeReaders)
            closeReaders();
        if (resource_client)
            reply(resource_client, "canceled");
        resource_client = resource_request = 0;
        if (mailExport.id && !mailExport.committing &&
            (reason == "worker_failed" || reason == "source_changed")) {
            const auto id = mailExport.id;
            mailExport = {};
            auto data = wire::object();
            data.object["code"] = wire::string(reason == "source_changed" ? "browse.source_changed"
                                                                          : "worker_failed");
            reply(id, "error", std::move(data));
        }
        cancel_mail_export(true);
        endPdf();
        if (batch.id && batch.directory.empty())
            reply(batch.id, "canceled");
        batch = {};
        clear_item();
        if (!keep_worker) {
            priming = Priming::none;
            host.stop();
            host.snapshot();
            // Terminating the worker also releases its read-only source handle.
            unloaded();
        }
        routes.clear();
        group = OfflinePreview::environment_group();
        body.reset(group);
        latestItem = 0;
        ++epoch;
        if (picking) {
            reply(picking, "canceled");
            picking = 0;
        }
        cancelRecentProbe();
        recentPath.clear();
        if (opening)
            reply(opening, "canceled");
        for (auto [_, id] : pending)
            if (id != opening)
                reply(id, "canceled");
        pending.clear();
        pstCheck = 0;
        opening = 0;
        generation = 0;
        if (!keep_worker)
            canExportEml = false;
        canExportMsg = false;
        sourceKind.clear();
        snapshot.clear();
        sourcePath.clear();
        failedPst.clear();
        recovering = false;
        quickPreview = false;
        rebuiltFile = {};
        spaceWarning = {};
        name.clear();
        if (workspaceSource && (reason == "worker_failed" || reason == "source_changed")) {
            multi.invalidate(workspaceSource,
                             reason == "source_changed" ? "browse.source_changed" : reason);
            workspaceSource = 0;
            previewHit = {};
            dashboard = true;
            multi.resume();
            reply(0, "workspace_return", multi.status());
        }
        reply(0, reason);
    }
    bool workspaceBusy() const { return dashboard || previewHit.id || workspacePicker.has_value(); }
    void finishWorkspacePreview();
    bool workspaceWriting() const;
    void revokeWorkspace();
    void workspaceDialog();
    void workspaceRequest(uint64_t id, const Json& j);
    void receive(const Json& j, HKEY settings);
    void pick();
    void openSource(uint64_t id, const std::wstring& chosen) {
        auto ext = std::filesystem::path(chosen).extension().wstring();
        if (pickingMail || !_wcsicmp(ext.c_str(), L".eml") || !_wcsicmp(ext.c_str(), L".msg")) {
            pickingMail = false;
            auto d = wire::object();
            d.object["detached"] = wire::boolean(true);
            return reply(id, openFileWindow && openFileWindow(chosen, pickerLang) ? "ok" : "error",
                         std::move(d));
        }
        startSource(id, chosen);
    }
    void standalone(std::wstring chosen, std::string lang) {
        standaloneWindow = true;
        boundNid = 1;
        startupPath = std::move(chosen);
        readerLang = std::move(lang);
    }
    // Start only the handshake: the worker has no mailbox path or source handle.
    void primeWorker() {
        if (priming != Priming::none || generation || opening || boundNid)
            return;
        priming = Priming::starting;
        host.start(window, worker);
    }
    void configureForOpen() {
        wire::Request r;
        r.op = "configure";
        r.decode_threads = resources.threads;
        if (!host.send(r))
            release("worker_failed");
    }
    bool parkWorker() {
        if (!generation || opening || boundNid || fileBusy() || resource_client ||
            !pending.empty() || !routes.empty() || !views.empty())
            return false;
        unloadRequest = host.unload_if_idle(generation, snapshot);
        if (!unloadRequest)
            return false;
        // IPC is FIFO. Configure/open may queue behind unload, never before it.
        priming = Priming::ready;
        return true;
    }
    void unloaded() {
        unloadRequest = 0;
        if (const auto id = std::exchange(closeAfterUnload, 0))
            reply(id, "ok");
    }
    void startSource(uint64_t id, const std::wstring& chosen, bool scan = false,
                     bool allowPreview = true) {
        if (priming == Priming::none)
            parkWorker();
        const auto warm = priming;
        release("replacing", warm != Priming::none);
        priming = Priming::none;
        opening = id;
        recovering = scan;
        tryPreview = allowPreview && !scan && !boundNid && !recoveryWindow &&
                     !_wcsicmp(std::filesystem::path(chosen).extension().c_str(), L".pst");
        sourcePath = chosen;
        name = utf8(std::filesystem::path(chosen).filename().wstring());
        refresh_resources();
        if (warm == Priming::ready)
            configureForOpen();
        else if (warm == Priming::none)
            host.start(window, worker);
        // Otherwise hello is pending. Its reply will configure then open the chosen path.
    }
    void save_mail(uint64_t id);
    void choose_batch_folder(uint64_t id);
    void prepare_mail(const std::wstring& destination);
    void attachment_menu(uint64_t id);
    void finish_attachment(uint64_t id);
    void pump();
    void advance();
    void process(Json& result);
    void previewAttachment(uint64_t id, uint64_t job);
    void stop() {
        multi.reset();
        cancelRecentProbe();
        endPdf();
        if (!mailbox)
            host.stop();
        body.reset();
    }
    void pickPdf(uint64_t id);
    void copyPdf(uint64_t id);

  private:
    std::shared_ptr<PdfJob> pdf;
    void pdfAttachment(const Json& data, const std::string& status);
    void advancePdf(const char* error);
    bool closeRenderToken(uint64_t token);
    bool closePdfRender();
    void endPdf();
    void pdfCommand(const Json& j, uint64_t id, const std::string& op, HKEY settings);
    Session* mailbox = nullptr;
    std::string readerLang;
    std::string pickerLang;
    bool pickingMail = false;
    std::shared_ptr<PreviewEnvironmentGroup> group;
    std::map<uint64_t, Session*> routes;
    std::set<Session*> views;
    bool fileBusy() const {
        const auto* root = mailbox ? mailbox : this;
        if (root->centerPicker || root->centerBatch || root->pstCheck || root->save.id ||
            root->mailExport.id || root->batch.id || root->pdf)
            return true;
        return std::any_of(root->views.begin(), root->views.end(), [](auto* view) {
            return view->save.id || view->mailExport.id || view->pdf;
        });
    }
    uint64_t submit(wire::Request r) {
        auto& owner = mailbox ? mailbox->host : host;
        if (r.generation &&
            (!owner.sources.live(origin) || origin.worker_generation != r.generation ||
             origin.snapshot != r.snapshot))
            return 0;
        if (!mailbox) {
            bool search = r.op == "search";
            auto id = host.send(std::move(r));
            if (search && id)
                host.sources.start(origin, wire::QueryKind::mail, id);
            return id;
        }
        if (mailbox->epoch != epoch || !generation)
            return 0;
        auto id = mailbox->host.send(std::move(r));
        if (id)
            mailbox->routes.emplace(id, this);
        return id;
    }
    BrowseHost host;
    MultiWorkspace multi{host};
    bool dashboard = false;
    bool stagedWorkspace = false;
    uint64_t workspaceSource = 0;
    WorkspaceResults::Hit previewHit{};
    bool previewFile = false;
    uint64_t previewOffset = 0;
    std::optional<Json> workspacePicker;
    wire::SourceRef origin;
    bool centerEnabled = false;
    bool centerBatch = false;
    uint64_t centerLease = 0;
    std::set<uint64_t> centerPending;
    bool chargeCenter(bool heavy) {
        auto usage = host.usage();
        if (!origin.id || !usage.limit || usage.limit != usage.desired)
            return false;
        const auto cap = usage.limit;
        auto index = (centerLease || heavy) ? std::min<uint64_t>(cap / 8, 128ull << 20) : 0;
        auto pool = host.budget;
        pool.configure({cap, applied_threads, 1, 1ull << 30}, false);
        pool.release_source(origin.id);
        if (!pool.acquire(origin.id, 0, {cap - index, applied_threads, 0, 0}))
            return false;
        if (index && !pool.acquire(origin.id, centerLease ? centerLease : 1,
                                   {index, 0, heavy ? 1ull : 0ull, 512ull << 20}))
            return false;
        host.budget = std::move(pool);
        return true;
    }
    void refreshBudget() { chargeCenter(centerBatch || centerPicker || !centerPending.empty()); }
    uint64_t centerPicker = 0;
    wire::Request centerRequest;
    std::string centerLang;
    bool canExportEml = false;
    bool canExportMsg = false;
    std::string sourceKind;
    WorkspaceBody body;
    ShellFiles shellFiles;
    unsigned memory_percent = 25, cpu_percent = 50;
    unsigned applied_threads = 2;
    ViewerResources resources;
    uint64_t resource_request = 0, resource_client = 0;
    static uint64_t available_memory() {
        MEMORYSTATUSEX state{sizeof(state)};
        return GlobalMemoryStatusEx(&state) ? state.ullAvailPhys : 2ull * 1024 * 1024 * 1024;
    }
    static unsigned logical_processors() {
        return (std::max)(1ul, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    }
    void refresh_resources() {
        resources =
            viewer_resources(available_memory(), logical_processors(), memory_percent, cpu_percent);
        host.memory_limit(resources.memory);
    }
    Json resource_info() {
        auto usage = host.usage();
        auto plan = resources.memory ? resources
                                     : viewer_resources(available_memory(), logical_processors(),
                                                        memory_percent, cpu_percent);
        auto data = wire::object();
        data.object = {
            {"available", wire::number(available_memory())},
            {"logical", wire::number(logical_processors())},
            {"memory_percent", wire::number(memory_percent)},
            {"cpu_percent", wire::number(cpu_percent)},
            {"budget", wire::number(resources.memory ? usage.limit : plan.memory)},
            {"requested_budget", wire::number(plan.memory)},
            {"committed", wire::number(usage.committed)},
            {"assigned", wire::number(host.budget.usage().memory)},
            {"heavy", wire::number(host.budget.usage().heavy)},
            {"scratch", wire::number(dashboard ? multi.scratch() : host.budget.usage().scratch)},
            {"threads", wire::number(multi.running() ? host.budget.usage().threads
                                     : generation    ? applied_threads
                                                     : plan.threads)},
            {"deferred", wire::boolean(resources.memory && usage.limit != plan.memory)}};
        return data;
    }
    std::set<uint64_t> visibleIds;
    struct BatchGrant {
        uint64_t id = 0, remaining = 0;
        std::string format, subject;
        std::wstring directory;
        bool tree = false;
        FolderExportTree folders;
    } batch;
    struct MailExport {
        std::string format;
        std::wstring destination;
        uint64_t id = 0, request = 0, token = 0;
        uint32_t nid = 0;
        bool committing = false, batch = false, allowSpace = false;
    } mailExport;
    void abort_mail_export(uint64_t token) {
        wire::Request r;
        r.op = "export_abort";
        r.token = token;
        r.generation = generation;
        r.snapshot = snapshot;
        submit(r);
    }
    void cancel_mail_export(bool stopping = false) {
        if (!mailExport.id)
            return;
        auto id = mailExport.id;
        if (mailExport.request) {
            wire::Request r;
            r.op = "cancel";
            r.target = mailExport.request;
            submit(r);
        }
        // Publication may already have won a late cancel. Keep its terminal reply authoritative.
        if (mailExport.committing) {
            if (!stopping)
                return;
            mailExport = {};
            auto data = wire::object();
            data.object["code"] = wire::string("export.publication_unknown");
            return reply(id, "error", std::move(data));
        }
        if (mailExport.token)
            abort_mail_export(mailExport.token);
        mailExport = {};
        reply(id, "canceled");
    }
    struct Popup {
        uint64_t id = 0, child = 0;
        POINT point{};
        std::wstring one, all;
    } menu;
    uint32_t itemNid = 0;
    std::wstring itemSubject;
    std::map<uint64_t, std::string> fileNames;
    PictureSet gallery;
    uint64_t galleryId = 0;
    struct OcrJob {
        uint64_t id{}, gallery{};
        OcrResult result;
        std::atomic<bool> done{false};
    };
    std::shared_ptr<OcrJob> ocr;
    struct Saving {
        uint64_t centerJob = 0;
        std::wstring centerName;
        uint64_t id = 0, child = 0, request = 0, total = 0;
        bool ready = false;
        std::shared_ptr<util::SpillBuffer> bytes;
        std::string op;
        util::OutputDirectory parent;
        std::vector<uint64_t> batch;
        size_t index = 0, saved = 0, skipped = 0;
    } save;
    bool append_attachment(const Json& data) {
        if (!save.bytes) {
            std::error_code ec;
            auto temp = std::filesystem::temp_directory_path(ec);
            if (ec)
                return false;
            save.bytes = std::make_shared<util::SpillBuffer>(
                std::make_shared<util::Workspace>(temp.wstring(), 1024 * 1024));
        }
        if (data.uint_at("offset") != save.bytes->size())
            return false;
        auto hex = data.string_at("hex");
        auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
        std::vector<uint8_t> chunk(hex.size() / 2);
        for (size_t i = 0; i < chunk.size(); ++i)
            chunk[i] = uint8_t(digit(hex[2 * i]) * 16 + digit(hex[2 * i + 1]));
        return save.bytes->append({chunk.data(), chunk.size()}).ok();
    }
    void advance_batch(bool written, bool stop = false) {
        if (written)
            ++save.saved;
        else
            ++save.skipped;
        save.bytes.reset();
        save.total = save.request = 0;
        save.ready = false;
        ++save.index;
        if (stop)
            save.skipped += save.batch.size() - save.index;
        else if (save.index < save.batch.size()) {
            save.child = save.batch[save.index];
            next_chunk();
            return;
        }
        auto data = wire::object();
        data.object = {{"saved", wire::number(save.saved)},
                       {"skipped", wire::number(save.skipped)}};
        auto id = save.id;
        save = {};
        reply(id, "ok", std::move(data));
    }
    void clear_item() {
        if (latestItem) {
            for (const auto& [workerId, clientId] : pending)
                if (clientId == latestItem) {
                    wire::Request request;
                    request.op = "cancel";
                    request.target = workerId;
                    submit(std::move(request));
                    break;
                }
        }
        if (!mailExport.batch)
            cancel_mail_export();
        itemNid = 0;
        itemSubject.clear();
        fileNames.clear();
        gallery = {};
        visibleIds.clear();
        if (menu.id) {
            auto id = menu.id;
            menu = {};
            EndMenu();
            reply(id, "dismissed");
        }
        if (save.id) {
            auto id = save.id;
            save = {};
            reply(id, "canceled");
        }
    }
    void next_chunk() {
        if (!save.id || save.ready || save.request ||
            (save.op == "save_all" && save.parent.selected().empty()))
            return;
        wire::Request r;
        r.op = "attachment_chunk";
        r.nid = itemNid;
        r.attachment = save.child;
        r.generation = generation;
        r.snapshot = snapshot;
        r.offset = save.bytes ? save.bytes->size() : 0;
        if (save.centerJob) {
            r.op = "center";
            r.args = wire::object();
            r.args.object = {{"action", wire::string("open_chunk")},
                             {"job", wire::number(save.centerJob)},
                             {"key", wire::number(save.child)},
                             {"offset", wire::number(r.offset)}};
        }
        save.request = submit(r);
    }
    uint64_t latestItem = 0;
    uint64_t pstCheck = 0;
    enum class Priming { none, starting, ready };
    Priming priming = Priming::none;
    uint64_t unloadRequest = 0, closeAfterUnload = 0;
    uint64_t last = 0, epoch = 0, picking = 0, opening = 0, generation = 0;
    std::string snapshot, name;
    // Owned by the current session until release, including after its worker finishes opening.
    std::wstring sourcePath;
    std::wstring failedPst;
    // Child: output of this session's successful commit. Main: an accepted
    // handoff. Neither window accepts a filesystem path from the web page.
    struct RebuiltFile {
        uint64_t ticket = 0;
        std::wstring path;
    } rebuiltFile, spaceWarning;
    uint64_t handoffs = 0;
    bool recovering = false;
    bool tryPreview = false, quickPreview = false, workerExportEml = false;
    std::map<uint64_t, uint64_t> pending;
    bool send(uint64_t id, const wire::Request& r) {
        auto internal = submit(r);
        if (!internal) {
            if (id != opening)
                reply(id, "busy");
            return false;
        }
        pending.emplace(internal, id);
        return true;
    }
};
} // namespace ws
} // namespace ost2pst::gui
