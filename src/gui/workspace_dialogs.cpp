#include "ost2pst/util/sha256.h"

#include "workspace_session.h"

namespace ost2pst::gui::ws {
void Session::pick() {
    if (!picking)
        return;
    std::vector<wchar_t> pathStorage(32768);
    auto* buffer = pathStorage.data();
    OPENFILENAMEW f{sizeof(f)};
    f.hwndOwner = window;
    f.lpstrFile = buffer;
    f.nMaxFile = 32768;
    f.lpstrFilter = recoveryWindow ? L"Outlook PST (*.pst)\0*.pst\0\0"
                    : pickingMail  ? L"EML, MSG (*.eml;*.msg)\0*.eml;*.msg\0\0"
                                   : L"Outlook (*.ost;*.pst)\0*.ost;*.pst\0*.*\0*.*\0\0";
    f.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT |
              OFN_EXPLORER;
    auto id = picking;
    BOOL selected = GetOpenFileNameW(&f);
    if (id != picking || !IsWindow(window))
        return;
    if (!selected) {
        picking = 0;
        return reply(id, CommDlgExtendedError() ? "error" : "dismissed");
    }
    picking = 0;
    if (recoveryWindow) {
        if (_wcsicmp(std::filesystem::path(buffer).extension().c_str(), L".pst"))
            return reply(id, "invalid_source");
        selectRecovery(buffer);
        return reply(id, "ok", recoveryInfo());
    }
    openSource(id, buffer);
}
void Session::save_mail(uint64_t id) {
    const bool pst = mailExport.format == "pst";
    if (!id || id != mailExport.id || (!pst && mailExport.nid != itemNid))
        return;
    std::vector<wchar_t> pathStorage(32768);
    auto* buffer = pathStorage.data();
    const bool msgFile = mailExport.format == "msg";
    const auto suggested =
        pst ? recovery_pst_filename(sourcePath) : mail_file_suggestion(itemSubject, msgFile);
    std::copy(suggested.begin(), suggested.end(), buffer);
    OPENFILENAMEW f{sizeof(f)};
    f.hwndOwner = window;
    f.lpstrFile = buffer;
    f.nMaxFile = 32768;
    f.lpstrFilter = pst       ? L"PST (*.pst)\0*.pst\0\0"
                    : msgFile ? L"MSG (*.msg)\0*.msg\0\0"
                              : L"EML (*.eml)\0*.eml\0\0";
    f.lpstrDefExt = pst ? L"pst" : msgFile ? L"msg" : L"eml";
    f.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_EXPLORER |
              OFN_NOTESTFILECREATE | OFN_NOREADONLYRETURN;
    auto chosen = GetSaveFileNameW(&f);
    if (id != mailExport.id || (!pst && mailExport.nid != itemNid) || !IsWindow(window))
        return;
    if (!chosen) {
        mailExport = {};
        return reply(id, CommDlgExtendedError() ? "error" : "dismissed");
    }
    prepare_mail(buffer);
}
void Session::choose_batch_folder(uint64_t id) {
    if (id && id == centerPicker) {
        auto ref = origin;
        std::wstring chosen;
        const auto result = std::string(choose_attachment_folder(window, chosen));
        if (!IsWindow(window) || centerPicker != id || !host.sources.live(ref))
            return;
        centerPicker = 0;
        auto request = std::move(centerRequest);
        if (result != "ok") {
            refreshBudget();
            return reply(id, result);
        }
        request.args.object["directory"] = wire::string(utf8(chosen));
        if (send(id, request))
            centerPending.insert(id);
        else
            refreshBudget();
        return;
    }
    if (!id || id != batch.id)
        return;
    std::wstring chosen;
    const auto result = std::string_view(choose_attachment_folder(window, chosen));
    if (id != batch.id || !IsWindow(window))
        return;
    if (result != "ok") {
        batch = {};
        return reply(id, std::string(result));
    }
    if (!batch.folders.begin(chosen)) {
        batch = {};
        return reply(id, "export.directory_write");
    }
    batch.directory = batch.folders.root_path();
    reply(id, "ok");
}
void Session::prepare_mail(const std::wstring& destination) {
    const auto id = mailExport.id;
    if (mailExport.format == "pst")
        mailExport.destination = destination;
    wire::Request r;
    r.op = "export_prepare";
    r.format = mailExport.format;
    r.progress = r.format == "pst";
    r.allow_space_estimate = mailExport.allowSpace;
    r.path = utf8(destination);
    r.nid = mailExport.nid;
    r.snapshot = snapshot;
    r.generation = generation;
    mailExport.request = submit(r);
    if (!mailExport.request) {
        mailExport = {};
        reply(id, "busy");
    } else if (r.progress) {
        auto data = wire::object();
        data.object["phase"] = wire::string("starting");
        reply(id, "progress", std::move(data));
    }
}
void Session::attachment_menu(uint64_t id) {
    if (!id || menu.id != id)
        return;
    auto m = CreatePopupMenu();
    UINT cmd = 0;
    if (m) {
        SetForegroundWindow(window);
        AppendMenuW(m, MF_STRING | (fileNames.count(menu.child) ? 0 : MF_GRAYED), 1,
                    menu.one.c_str());
        AppendMenuW(m, MF_STRING | (fileNames.empty() ? MF_GRAYED : 0), 2, menu.all.c_str());
        POINT p = menu.point;
        RECT r{};
        GetClientRect(window, &r);
        p.x = std::clamp(p.x, 0L, r.right);
        p.y = std::clamp(p.y, 0L, r.bottom);
        ClientToScreen(window, &p);
        cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, p.x, p.y, window,
                               nullptr);
        DestroyMenu(m);
    }
    if (menu.id != id)
        return;
    menu = {};
    if (!cmd)
        return reply(id, "dismissed");
    auto data = wire::object();
    data.object["action"] = wire::string(cmd == 1 ? "save_attachment" : "save_all");
    reply(id, "ok", std::move(data));
}
void Session::finish_attachment(uint64_t id) {
    if (!id || save.id != id)
        return;
    if (save.op == "save_all" && save.parent.selected().empty()) {
        std::wstring folder;
        auto result = choose_attachment_folder(window, folder);
        if (save.id != id || !IsWindow(window))
            return;
        if (std::string_view(result) != "ok") {
            save = {};
            return reply(id, result);
        }
        if (!save.parent.open(folder, true)) {
            save = {};
            return reply(id, "error");
        }
        save.child = save.batch.front();
        next_chunk();
        return;
    }
    if (!save.ready)
        return;
    auto fail = [&](const char* why) {
        save = {};
        reply(id, why);
    };
    if (save.op == "save_all") {
        bool written = save_batch_entry(save.parent, wide(fileNames.at(save.child)), *save.bytes);
        return advance_batch(written, !written && !save.parent.current());
    }
    if (save.op == "open_attachment") {
        auto pinned = save.bytes;
        auto nameToOpen = save.centerJob ? save.centerName : wide(fileNames.at(save.child));
        auto result = shellFiles.open(window, nameToOpen, *pinned, launchAttachment, openEmbedded);
        if (save.id == id) {
            save = {};
            reply(id, result);
        }
        return;
    }
    std::vector<wchar_t> pathStorage(32768);
    auto* buffer = pathStorage.data();
    auto suggested =
        file_suggestion(save.centerJob ? save.centerName : wide(fileNames.at(save.child)));
    std::copy(suggested.begin(), suggested.end(), buffer);
    OPENFILENAMEW f{sizeof(f)};
    f.hwndOwner = window;
    f.lpstrFile = buffer;
    f.nMaxFile = 32768;
    f.lpstrFilter = L"*.*\0*.*\0\0";
    f.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_EXPLORER |
              OFN_NOTESTFILECREATE | OFN_NOREADONLYRETURN;
    auto chosen = GetSaveFileNameW(&f);
    if (save.id != id || !IsWindow(window))
        return;
    if (!chosen)
        return fail(CommDlgExtendedError() ? "error" : "dismissed");
    auto status = write_attachment(buffer, *save.bytes);
    save = {};
    reply(id, status);
}
} // namespace ost2pst::gui::ws
