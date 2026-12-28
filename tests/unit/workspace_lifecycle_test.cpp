// Exercise the actual native window procedure and WebView2 callbacks together.
// The console entry below replaces only application startup; no shipping test flags.
#include <cstdio>
#include <fstream>
#include <stdexcept>
#ifdef _DEBUG
#include <crtdbg.h>
#endif

#include "../../src/gui/workspace_host.cpp"

namespace {
_Post_satisfies_(condition) void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

template <class Predicate> bool until(Predicate predicate, DWORD timeout = 20000) {
    const auto deadline = GetTickCount64() + timeout;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message != WM_QUIT) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        if (predicate())
            return true;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    } while (GetTickCount64() < deadline);
    return predicate();
}

unsigned dialogs = 0;
HWND pickerOwner = nullptr;
ws::Conversion* finishing = nullptr;
BOOL CALLBACK dismiss(HWND window, LPARAM) {
    wchar_t type[32]{};
    if (!IsWindowVisible(window) || !IsWindowEnabled(window) || !GetClassNameW(window, type, 32) ||
        std::wstring_view(type) != L"#32770")
        return TRUE;
    if (pickerOwner && GetWindow(window, GW_OWNER) == pickerOwner) {
        ++dialogs;
        PostMessageW(window, WM_COMMAND, IDCANCEL, 0);
        return FALSE;
    }
    auto button = GetDlgItem(window, IDNO);
    if (finishing && button) {
        finishing->running = false;
        finishing->phase = "complete";
        finishing = nullptr;
        button = GetDlgItem(window, IDYES);
    }
    // A one-button MessageBox can expose the OK button as IDCANCEL.
    if (!button)
        button = FindWindowExW(window, nullptr, L"Button", nullptr);
    if (!button)
        return TRUE;
    ++dialogs;
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(button), BN_CLICKED),
                 reinterpret_cast<LPARAM>(button));
    return FALSE;
}
void CALLBACK answer_dialogs(HWND, UINT, UINT_PTR, DWORD) {
    // Both WebViews can report the same browser crash. A nested modal loop
    // may consume a one-shot response before the outer dialog is ready.
    EnumThreadWindows(GetCurrentThreadId(), dismiss, 0);
}

struct Fixture {
    std::shared_ptr<Window> root = std::make_shared<Window>();
    explicit Fixture(bool withWebView = true) {
        require(CreateWindowW(L"OpenMailStudioWorkspace", L"Workspace lifecycle regression",
                              WS_OVERLAPPEDWINDOW, 0, 0, 800, 600, nullptr, nullptr,
                              GetModuleHandleW(nullptr), root.get()) != nullptr,
                "create root window");
        if (!withWebView) {
            root->connect();
            return;
        }
        ShowWindow(root->hwnd, SW_SHOW);
        root->start();
        require(until([&] { return root->web != nullptr || root->failedView; }),
                "initialize real WebView2");
        require(root->web != nullptr && !root->failedView, "WebView2 initialization succeeds");
    }
    std::shared_ptr<Window> converter() {
        require(root->showConverter("en", L"hang"), "create converter");
        auto child = root->converter;
        require(until([&] { return child->web != nullptr || child->failedView; }),
                "initialize converter WebView2");
        require(child->web != nullptr && !child->failedView, "converter initialized");
        return child;
    }
    void run(const std::shared_ptr<Window>& child) {
        auto& conversion = *child->conversion;
        conversion.running = true;
        conversion.process.start(child->hwnd, ++conversion.run, root->session.worker, L"hang",
                                 L"nonexistent-lifecycle-report", false);
        require(until([&] { return conversion.process.snapshot().session.started; }),
                "synthetic conversion worker started");
    }
    ~Fixture() {
        if (root->converter) {
            root->converter->conversion->process.stop();
            if (IsWindow(root->converter->hwnd))
                DestroyWindow(root->converter->hwnd);
        }
        if (IsWindow(root->hwnd))
            DestroyWindow(root->hwnd);
        root->finish();
    }
};

void caption_layout() {
    Fixture fixture;
    const auto& root = *fixture.root;
    const auto hwnd = root.hwnd;
    const auto px = [hwnd](int dip) { return MulDiv(dip, GetDpiForWindow(hwnd), 96); };
    const auto check = [&] {
        RECT client{}, view{};
        GetClientRect(hwnd, &client);
        require(SUCCEEDED(root.controller->get_Bounds(&view)), "read shell bounds");
        const auto height = root.caption.height(hwnd);
        require(view.top == height && view.bottom == client.bottom && view.right == client.right,
                "shell occupies full area below caption");
        require(root.session.viewportTop() == height, "reader and shell origins match");
        if (!height)
            return; // System caption in high contrast.
        const auto hit = [hwnd](int x, int y) {
            POINT p{x, y};
            ClientToScreen(hwnd, &p);
            return SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y));
        };
        const auto y = height / 2;
        require(hit(px(18), y) == HTSYSMENU && hit(px(80), y) == HTCAPTION, "menu and drag");
        require(hit(client.right - px(115), y) == HTMINBUTTON, "minimize");
        require(hit(client.right - px(69), y) == HTMAXBUTTON, "maximize and snap target");
        require(hit(client.right - px(23), y) == HTCLOSE, "close");
        if (!IsZoomed(hwnd))
            require(hit(px(90), 1) == HTTOP, "top resizing edge");
    };
    check();
    ShowWindow(hwnd, SW_MAXIMIZE);
    check();
    ShowWindow(hwnd, SW_RESTORE);
    check();
}

// Use the real window procedure, session and worker, with a synchronous test
// client in place of the WebView. Each newline requests one complete cycle.
void session_cycles(const std::wstring& worker, const std::wstring& path) {
    using namespace browse;
    uint64_t id = 10000;
    Json response;
    Fixture fixture(false);
    auto& session = fixture.root->session;
    session.worker = worker;
    session.recordOpened = {};
    session.post = [&](const Json& event) {
        if (event.uint_at("id") == id && event.string_at("status") != "progress")
            response = event;
    };
    auto receive = [&] {
        require(until([&] { return response.uint_at("id") == id; }), "session cycle timeout");
        if (response.string_at("status") != "ok")
            throw std::runtime_error(encode(response));
        return *response.at("data");
    };
    auto request = [&](const char* op, Json fields) {
        fields.object["id"] = number(++id);
        fields.object["op"] = string(op);
        if (std::string_view(op) != "close")
            fields.object["session"] = *response.at("session");
        session.receive(fields, nullptr);
        return receive();
    };
    session.primeWorker();
    size_t cycles = 0;
    while (std::getchar() == '\n') {
        session.startSource(++id, path, false, false);
        receive();
        auto args = object();
        args.object["offset"] = number(0);
        auto tree = request("folders", args);
        const auto& folders = tree.object.at("folders").array;
        auto inbox = std::find_if(folders.begin(), folders.end(), [](const Json& f) {
            return f.uint_at("normal").value_or(0) > 0;
        });
        require(inbox != folders.end(), "non-empty folder");
        auto view = object();
        view.object = {{"by", string("subject")},
                       {"filter", string("all")},
                       {"descending", browse::boolean(cycles % 2 != 0)}};
        args.object["view"] = view;
        args.object["count"] = number(64);
        args.object["nid"] = inbox->object.at("nid");
        auto page = request("page", args);
        const auto& items = page.object.at("items").array;
        require(items.size() == 7, "seven synthetic messages");
        for (auto index : {0, 3, 6}) {
            auto item = object();
            item.object["nid"] = items[index].object.at("nid");
            auto read = request("item", item);
            require(read.uint_at("nid") == items[index].uint_at("nid") &&
                        read.string_at("subject") == items[index].string_at("subject"),
                    "correct message after reopen");
        }
        request("close", object());
        std::printf("closed %zu %lu %lu", ++cycles,
                    GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS),
                    GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS));
#ifdef _DEBUG
        _CrtMemState state{};
        _CrtMemCheckpoint(&state);
        std::printf(" %zu %zu", state.lCounts[_NORMAL_BLOCK] + state.lCounts[_CLIENT_BLOCK],
                    state.lSizes[_NORMAL_BLOCK] + state.lSizes[_CLIENT_BLOCK]);
#endif
        std::putchar('\n');
        std::fflush(stdout);
    }
}

std::string launched;
const char* capture_file(HWND, const std::wstring& path) {
    std::ifstream input(std::filesystem::path(path), std::ios::binary);
    launched.assign(std::istreambuf_iterator<char>(input), {});
    return "ok";
}
void close_reader(HWND reader, HWND opener, bool background = false) {
    auto other = CreateWindowW(L"STATIC", L"Unrelated window", WS_OVERLAPPEDWINDOW, 0, 0, 200, 120,
                               nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    require(other != nullptr, "create unrelated window behind reader");
    ShowWindow(other, SW_SHOW);
    SetActiveWindow(reader);
    SetWindowPos(other, reader, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
    if (background)
        SetActiveWindow(other);
    const auto maximized = IsZoomed(opener);
    require(GetActiveWindow() == (background ? other : reader), "active before reader close");
    SendMessageW(reader, WM_CLOSE, 0, 0);
    require(!IsWindow(reader) && IsWindowVisible(opener) && !IsIconic(opener) &&
                IsZoomed(opener) == maximized,
            "reader close preserves opener visibility and size");
    require(GetActiveWindow() == (background ? other : opener),
            "reader close restores the opener only when active");
    DestroyWindow(other);
}
void embedded_reader(const std::wstring& path, uint32_t nid) {
    Fixture fixture;
    auto root = fixture.root;
    bool opened = false;
    root->session.recordOpened = {};
    root->session.post = [&](const Json& msg) {
        if (msg.uint_at("id") == 10000 && msg.string_at("status") == "ok")
            opened = true;
    };
    if (std::filesystem::path(path).extension() == L".eml") {
        ShowWindow(root->hwnd, SW_MAXIMIZE);
        require(root->session.openFileWindow(path, "en"), "open standalone mail");
    } else {
        root->session.startSource(10000, path, false, false);
        require(until([&] { return opened; }), "open archive");
        require(root->openReader(nid, "en"), "open parent reader");
    }
    auto parent = root->readers.front();
    parent->session.recordOpened = {};
    parent->session.launchAttachment = capture_file;
    auto script = [](auto child, LPCWSTR js) {
        if (!child->web)
            return false;
        auto state = std::make_shared<int>(0);
        child->web->ExecuteScript(
            js,
            Callback<ICoreWebView2ExecuteScriptCompletedHandler>([state](HRESULT hr,
                                                                         LPCWSTR value) -> HRESULT {
                *state = SUCCEEDED(hr) && value && std::wstring_view(value) == L"true" ? 1 : -1;
                return S_OK;
            }).Get());
        return until([&] { return *state != 0; }, 1000) && *state == 1;
    };
    require(until([&] {
                return script(parent, LR"(!!document.querySelector('.file-main')?.dispatchEvent(
            new MouseEvent('dblclick',{bubbles:true})))");
            }),
            "double click an embedded attachment");
    require(until([&] { return root->readers.size() == 2 || !launched.empty(); }),
            "attachment open completed");
    require(launched.empty() && root->readers.size() == 2, "mail attachment bypasses the shell");
    auto child = root->readers.back();
    require(child->session.embeddedCopy && !parent->shutting,
            "embedded copy stays inside the application");
    require(until([&] {
                return script(child, LR"(
            document.querySelector('#message-subject')?.textContent.includes('Inside only') &&
            /AAAAAA|Forwarded text/.test(document.querySelector('.body-text')?.textContent)
        )");
            }),
            "render embedded message");
    close_reader(child->hwnd, parent->hwnd);
    if (parent->session.standaloneWindow) {
        require(script(parent, LR"(!!document.querySelector('.file-main')?.dispatchEvent(
            new MouseEvent('dblclick',{bubbles:true})))"),
                "reopen attached message");
        require(until([&] { return root->readers.size() == 2 && root->readers.back() != child; }),
                "new attachment reader");
        close_reader(root->readers.back()->hwnd, parent->hwnd, true);
        SetActiveWindow(parent->hwnd);
    }
    close_reader(parent->hwnd, root->hwnd);
}
void attachment_preview(const std::wstring& path, char marker) {
    using namespace browse;
    Json response;
    bool returned = false;
    Fixture fixture;
    auto& session = fixture.root->session;
    session.recordOpened = {};
    session.launchAttachment = capture_file;
    session.openReader = [](auto, auto&, auto&) { return false; };
    session.post = [&](const Json& message) {
        if (message.string_at("status") == "workspace_return")
            returned = true;
        if (message.uint_at("id").value_or(0) >= 10000 && message.string_at("status") != "progress")
            response = message;
    };
    uint64_t id = 10000;
    session.startSource(id, path, false, false);
    auto receive = [&] {
        require(until([&] { return response.uint_at("id") == id; }), "session reply");
        if (response.string_at("status") != "ok")
            throw std::runtime_error(encode(response));
        return *response.at("data");
    };
    receive();
    auto command = object();
    auto issue = [&](const char* action) {
        command.object["action"] = string(action);
        session.workspaceRequest(++id, command);
        return receive();
    };
    const auto original = response.uint_at("session");
    auto view = issue("inspect");
    require(bool_at(view, "retained") && response.uint_at("session") == original &&
                !session.workspaceBusy(),
            "viewing workspace keeps original reader");
    auto state = issue("enter");
    require(view.string_at("current") == state.string_at("current") &&
                response.uint_at("session") != original,
            "only real workspace work releases the reader");
    auto scope = array();
    scope.array.push_back(*state.at("sources")->array.front().at("id"));
    auto filter = object();
    const bool mail = marker == 'M';
    const auto matches = mail ? 3u : 1u;
    filter.object["subject"] = string(mail ? "Outer private" : "sample 0001");
    auto types = array();
    types.array.push_back(string(mail ? "emails" : "pdf"));
    filter.object["types"] = types;
    command.object = {{"scope", scope},
                      {"kind", string("attachments")},
                      {"filter", filter},
                      {"job", *state.at("job")}};
    state = issue("query");
    require(until([&] {
                state = issue("list");
                return !bool_at(state, "busy");
            }),
            "finish query");
    require(state.uint_at("matches") == matches, "matching parts");
    auto hit = state.at("rows")->array.front();
    command.object = {{"job", *state.at("job")},
                      {"revision", *state.at("revision")},
                      {"source", *hit.at("source")},
                      {"ref", *hit.at("ref")}};
    issue("preview");
    if (mail) {
        require(launched.empty() && !returned && fixture.root->readers.size() == 1,
                "workspace keeps the mail attachment reader open");
        auto child = fixture.root->readers.front();
        require(child->session.embeddedCopy && until([&] { return child->web != nullptr; }),
                "initialize the attached message reader");
        close_reader(child->hwnd, fixture.root->hwnd);
    } else {
        require(launched == std::string(1, marker) + "0", "launch exact attachment bytes");
    }
    require(until([&] { return returned; }), "return after launch");
    require(issue("list").uint_at("matches") == matches, "keep search results");
}

void pdf_export(const std::wstring& path, const std::wstring& output) {
    using namespace browse;
    Json response;
    Fixture fixture;
    auto& session = fixture.root->session;
    session.recordOpened = {};
    uint64_t id = 10000;
    session.post = [&](const Json& message) {
        if (message.uint_at("id") == id && message.string_at("status") != "progress")
            response = message;
    };
    auto receive = [&] {
        require(until([&] { return response.uint_at("id") == id; }), "PDF session reply");
        if (response.string_at("status") != "ok")
            throw std::runtime_error(encode(response));
        return *response.at("data");
    };
    session.startSource(id, path, false, false);
    receive();
    const auto epoch = *response.uint_at("session"), job = id + 1;
    auto issue = [&](std::string op, Json fields) {
        fields.object["id"] = number(++id);
        fields.object["op"] = string(op);
        fields.object["session"] = number(epoch);
        if (op != "pdf_begin")
            fields.object["job"] = number(job);
        session.receive(fields, HKEY_CURRENT_USER);
        return receive();
    };
    session.choosePdfFile = [&](OPENFILENAMEW* picker) {
        return wcscpy_s(picker->lpstrFile, picker->nMaxFile, output.c_str()) == 0;
    };
    {
        // A failed plain print must release its temporary output for the next save.
        ws::PdfJob plain;
        plain.count = 1;
        require(plain.pick(nullptr, session.choosePdfFile) == "ok", "choose PDF destination");
        Microsoft::WRL::ComPtr<IStream> stream;
        ULONG written = 0;
        require(SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) &&
                    SUCCEEDED(stream->Write("%PDF-1.7", 8, &written)) && written == 8 &&
                    SUCCEEDED(stream->Seek({}, STREAM_SEEK_SET, nullptr)) &&
                    !plain.beginCopy(stream.Get()) && !plain.step(),
                "stage a truncated plain PDF");
        const auto error = plain.step();
        require(error && std::string_view(error) == "pdf.invalid" && !std::filesystem::exists(output),
                "do not publish a truncated plain PDF");
    }
    auto begin = object();
    begin.object = {
        {"mode", string("single")}, {"count", number(1)}, {"subject", string("sample")}};
    issue("pdf_begin", begin);
    auto item = object();
    item.object["nid"] = number(1);
    auto mail = issue("pdf_item", item);
    const auto& files = mail.at("attachments")->array;
    require(files.size() == 2 && files[0].string_at("pdf_name") == "test.bin" &&
                files[1].string_at("pdf_name") == "test (2).bin",
            "worker file list with duplicate names");
    require(files[0].uint_at("pdf_index") == 1 && files[1].uint_at("pdf_index") == 2,
            "attachment markers follow PDF order");
    // Use the real WebView2 printer, including its page layout and URI annotation format.
    bool ready = false;
    const auto html = LR"js((()=>{
        document.body.innerHTML = '<a href="https://mail.invalid/pdf-attachment/1">test.bin</a>' +
            '<p style="break-before:page"><a href="https://mail.invalid/pdf-attachment/2">test (2).bin</a></p>';
        return true;
    })())js";
    require(SUCCEEDED(fixture.root->web->ExecuteScript(
                html,
                Callback<ICoreWebView2ExecuteScriptCompletedHandler>([&](HRESULT hr,
                                                                         LPCWSTR value) -> HRESULT {
                    ready = SUCCEEDED(hr) && value && std::wstring_view(value) == L"true";
                    return S_OK;
                }).Get())) &&
                until([&] { return ready; }),
            "prepare two printable attachment links");
    auto result = issue("pdf_write", object());
    require(bool_at(result, "showAttachmentNotice") == ws::showPdfNotice(HKEY_CURRENT_USER),
            "successful PDF publication respects the reader preference");
    issue("pdf_end", object());
}

// removable_drive.py owns the temporary drive mapping. Exercise the real file
// grants without a dialog, stopping at the last read before publication.
void desktop_storage(const std::filesystem::path& root, const std::filesystem::path& stable,
                     const std::wstring& worker) {
    ws::Conversion source, destination;
    source.worker = destination.worker = worker;
    source.reply = destination.reply = [](auto, auto, auto) {};
    source.selected((root.parent_path() / "selected.ost").wstring(), true);
    source.selected((stable / "steady.pst").wstring(), false);
    destination.selected((stable / "steady.ost").wstring(), true);
    destination.selected((root / "selected.pst").wstring(), false);
    require(source.error.empty() && destination.error.empty(), "conversion selection");
    ws::FolderExportTree tree;
    require(tree.begin(root.wstring()) && tree.enter(0, 1, L"Mail"), "open mail output");
    require(tree.record_failure(1, "sample", "test"), "start failure report");
    auto choose = [&](ws::PdfJob& pdf, const wchar_t* name) {
        pdf.count = 1;
        auto result = pdf.pick(nullptr, [&](OPENFILENAMEW* f) {
            return wcscpy_s(f->lpstrFile, f->nMaxFile, (root / name).c_str()) == 0;
        });
        require(result == "ok", "open PDF grant");
    };
    ws::PdfJob early, late;
    choose(early, L"early.pdf");
    choose(late, L"late.pdf");
    Microsoft::WRL::ComPtr<IStream> stream;
    require(SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)), "create PDF stream");
    ULONG written = 0;
    require(SUCCEEDED(stream->Write("%PDF-1.4", 8, &written)) && written == 8 &&
                SUCCEEDED(stream->Seek({}, STREAM_SEEK_SET, nullptr)) &&
                !late.beginCopy(stream.Get()) && !late.step(),
            "stage PDF before disconnect");
    struct Switch final : openmailstudio::util::ByteSource {
        uint64_t size() const override { return 4; }
        openmailstudio::util::Status read_at(uint64_t offset, uint8_t* out, size_t count) const override {
            require(offset == 0 && count == size(), "bounded attachment read");
            std::puts("ready");
            std::fflush(stdout);
            require(std::getchar() == '!', "receive drive change");
            std::fill_n(out, count, uint8_t{42});
            return {};
        }
    } payload;
    openmailstudio::util::OutputDirectory batch;
    require(batch.open(root.wstring(), true), "choose attachment destination");
    auto file = ws::write_attachment((root / L"one.bin").c_str(), payload);
    require(!ws::save_batch_entry(batch, L"next.bin", payload), "refuse batch after drive change");
    auto start = early.beginCopy(stream.Get());
    auto finish = late.step();
    const bool nested = tree.enter(1, 2, L"Child");
    const bool report = tree.finish_report();
    std::printf("attachment=%s PDF-start=%s PDF-finish=%s subfolder=%d report=%d\n", file,
                start ? start : "opened", finish ? finish : "pending", nested, report);
    require(std::string_view(file) == "error" && start && finish &&
                std::string_view(start) == "export.destination_changed" &&
                std::string_view(finish) == "export.destination_changed" && !nested && !report,
            "desktop exports must stop when a drive disappears or is replaced");
    auto request = browse::object();
    request.object = {{"id", browse::number(1)}, {"op", browse::string("convert_start")}};
    source.receive(request);
    destination.receive(request);
    std::printf("conversion input=%s output=%s\n",
                source.running ? "started" : source.error.c_str(),
                destination.running ? "started" : destination.error.c_str());
    require(!source.running && !destination.running && !source.error.empty() &&
                destination.error == "destination_changed",
            "conversion must recheck both selections before starting");
}

void stalled_archive(const std::wstring& exe, bool closeHost) {
    openmailstudio::gui::WorkerHandle process;
    {
        ws::ArchiveHost host;
        auto command = browse::object(), options = browse::object();
        options.object["stall"] = browse::boolean(true);
        command.object = {{"action", browse::string("preview")}, {"options", options}};
        require(host.handle(nullptr, exe, command).string_at("event") == "progress",
                "launch stalled preview");
        command.object["action"] = browse::string("poll");
        require(until(
                    [&] {
                        auto pid = host.handle(nullptr, exe, command).uint_at("pid");
                        if (pid)
                            process.value = OpenProcess(SYNCHRONIZE, FALSE, DWORD(*pid));
                        return process.value != nullptr;
                    },
                    5000),
                "receive test worker PID");
        if (!closeHost) {
            host.cancel();
            require(until([&] { return !host.busy(); }, 9000),
                    "cancel releases a stalled archive slot");
            require(host.handle(nullptr, exe, command).uint_at("exit") == 4,
                    "interrupted preview reports cancellation");
        }
    }
    require(WaitForSingleObject(process.value, 1500) == WAIT_OBJECT_0,
            "a stalled archive worker must not outlive its owning window");
}

void tool_activation() {
    Fixture fixture;
    const auto owner = fixture.root->hwnd;
    const auto other = CreateWindowW(L"STATIC", L"Unrelated window", WS_OVERLAPPEDWINDOW, 0, 0, 200,
                                     120, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    require(other != nullptr, "create unrelated top-level window");
    ShowWindow(other, SW_SHOW);
    enum class Scenario { canceledPicker, normalClose, backgroundClose };
    for (bool repair : {false, true}) {
        for (auto scenario :
             {Scenario::canceledPicker, Scenario::normalClose, Scenario::backgroundClose}) {
            std::shared_ptr<Window> child;
            if (repair) {
                require(fixture.root->showRecovery("en", {}, false), "create repair window");
                child = fixture.root->recovery;
                require(until([&] { return child->web != nullptr; }), "initialize repair window");
            } else {
                child = fixture.converter();
            }
            const HWND tool = child->hwnd;
            SetActiveWindow(tool);
            if (scenario == Scenario::canceledPicker) {
                const auto before = dialogs;
                pickerOwner = tool;
                if (repair) {
                    auto request = browse::object();
                    request.object = {
                        {"op", browse::string("recovery_pick")},
                        {"id", browse::number(1000)},
                        {"revision", browse::number(child->session.recoveryRevision)}};
                    child->session.receive(request, HKEY_CURRENT_USER);
                } else {
                    child->conversion->requestDialog(1000, ws::Conversion::Dialog::source);
                }
                require(until([&] { return dialogs > before && IsWindowEnabled(tool); }),
                        "cancel native picker");
                pickerOwner = nullptr;
            } else if (!repair) {
                child->conversion->phase = "complete";
            }
            // Another top-level window can be next in Z order after a modal picker.
            SetWindowPos(other, tool, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
            const bool background = scenario == Scenario::backgroundClose;
            if (background)
                SetActiveWindow(other);
            require(GetActiveWindow() == (background ? other : tool), "active before close");
            SendMessageW(tool, WM_CLOSE, 0, 0);
            require(child->shutting, "tool closed");
            require(GetActiveWindow() == (background ? other : owner),
                    repair ? "repair close activation" : "converter close activation");
        }
    }
    DestroyWindow(other);
}

void surviving_converter() {
    Fixture fixture;
    auto child = fixture.converter();
    fixture.run(child);
    const auto before = dialogs;
    PostMessageW(fixture.root->hwnd, workspaceFailed, 0, 0);
    require(until([&] { return fixture.root->waitingForConverter && dialogs >= before + 2; }),
            "failed owner waits when conversion close is declined");
    require(!IsWindowVisible(fixture.root->hwnd) && IsWindowVisible(child->hwnd),
            "surviving converter remains visible");
    require(GetWindow(child->hwnd, GW_OWNER) == nullptr,
            "surviving converter has an independent taskbar window");
    require(child->conversion->running && !child->conversion->stopping,
            "declining close preserves running conversion");
    SendMessageW(child->hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0);
    require(!child->conversion->docked && IsIconic(child->hwnd),
            "minimize does not dock into failed owner");
    ShowWindow(child->hwnd, SW_RESTORE);
    child->conversion->process.stop();
    require(until([&] { return fixture.root->shutting && child->shutting; }),
            "worker settlement closes failed owner and converter");
}

void pending_picker() {
    Fixture fixture;
    auto child = fixture.converter();
    child->conversion->picking = 1;
    EnableWindow(child->hwnd, FALSE);
    PostMessageW(fixture.root->hwnd, workspaceFailed, 0, 0);
    require(until([&] { return fixture.root->waitingForConverter; }),
            "failed owner waits for native picker");
    require(!fixture.root->shutting && !child->shutting, "picker keeps native owners alive");
    child->conversion->picking = 0;
    EnableWindow(child->hwnd, TRUE);
    child->check_failed_owner();
    require(until([&] { return fixture.root->shutting && child->shutting; }),
            "picker completion resumes failed owner close");
}

void crashed_renderer() {
    Fixture fixture;
    auto child = fixture.converter();
    fixture.run(child);
    // Terminate only this fixture's owned browser process. ProcessFailed must stop
    // and drain the conversion whose view can no longer control it.
    UINT32 pid = 0;
    require(SUCCEEDED(child->web->get_BrowserProcessId(&pid)) && pid,
            "identify owned WebView2 browser process");
    auto process = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    require(process != nullptr, "open owned browser process");
    const bool terminated = TerminateProcess(process, 1) != FALSE;
    CloseHandle(process);
    require(terminated, "terminate owned browser process");
    require(until([&] { return child->failedView && child->shutting; }),
            "real browser crash reaches failure callback and closes converter");
    const auto snapshot = child->conversion->process.snapshot();
    require(snapshot.finished && snapshot.stop_observed && !child->conversion->running,
            "crashed conversion view stops and drains owned worker");
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    // The workspace starts this executable for browsing too. Never let a
    // child process fall through to the GUI fixture and launch it recursively.
    if (argc == 2 && std::wstring_view(argv[1]) == L"--browse-worker")
        return openmailstudio::gui::ws::private_browse_pipe() ? openmailstudio::cli::run_browse_worker() : 5;
    if (argc == 2 && std::wstring_view(argv[1]) == L"--archive-worker") {
        char line[2048];
        if (!std::fgets(line, sizeof line, stdin))
            return 2;
        if (std::string_view(line).find("\"stall\":true") != std::string_view::npos) {
            std::printf(R"({"schema":1,"event":"progress","pid":%lu})"
                        "\n",
                        GetCurrentProcessId());
            std::fflush(stdout);
            Sleep(15000);
            return 1;
        }
        if (std::getchar() != '!')
            return 2;
        std::puts(R"({"schema":1,"event":"result","exit":4,"error":"canceled"})");
        return 4;
    }
    if (argc == 4 && std::wstring_view(argv[1]) == L"--events-json") {
        std::puts("{\"schema\":1,\"event\":\"start\",\"protocol\":1}");
        std::fflush(stdout);
        Sleep(INFINITE);
        return 1;
    }
    const bool preview = argc == 4 && std::wstring_view(argv[1]) == L"--test-preview";
    const bool pdf = argc == 4 && std::wstring_view(argv[1]) == L"--test-pdf";
    const bool embedded = argc == 4 && std::wstring_view(argv[1]) == L"--test-embedded";
    const bool storage = argc == 4 && std::wstring_view(argv[1]) == L"--test-storage";
    const bool cycles = argc == 3 && std::wstring_view(argv[1]) == L"--test-session-cycles";
    const bool caption = argc == 2 && std::wstring_view(argv[1]) == L"--test-caption";
    if (argc != 1 && !preview && !pdf && !embedded && !storage && !cycles && !caption)
        return 2;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 1;
    int result = 0;
    const auto timer = SetTimer(nullptr, 0, 30, answer_dialogs);
    try {
        require(timer != 0, "start dialog response timer");
        WNDCLASSEXW type{sizeof(type)};
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"OpenMailStudioWorkspace";
        type.lpfnWndProc = proc;
        require(RegisterClassExW(&type) != 0, "register production window procedure");
        if (caption) {
            caption_layout();
        } else if (cycles) {
            session_cycles(argv[0], argv[2]);
        } else if (storage) {
            desktop_storage(argv[2], argv[3], argv[0]);
        } else if (embedded) {
            embedded_reader(argv[2], std::stoul(argv[3]));
        } else if (pdf) {
            pdf_export(argv[2], argv[3]);
        } else if (preview) {
            attachment_preview(argv[2], static_cast<char>(*argv[3]));
        } else {
            {
                ws::Conversion conversion;
                conversion.running = true;
                conversion.lang = "en";
                conversion.reply = [](auto, const auto&, auto) {};
                finishing = &conversion;
                require(conversion.mayClose() && !finishing && !conversion.stopping &&
                            conversion.phase == "complete",
                        "completion during close confirmation preserves final state");
            }
            {
                ws::ArchiveHost host;
                auto command = browse::object();
                command.object = {{"action", browse::string("preview")},
                                  {"options", browse::object()}};
                require(host.handle(nullptr, argv[0], command).string_at("event") == "progress",
                        "start archive process");
                host.cancel();
                require(until([&] { return !host.busy(); }, 3000),
                        "canceled archive releases slot without a renderer poll");
                command.object["action"] = browse::string("poll");
                require(host.handle(nullptr, argv[0], command).uint_at("exit") == 4,
                        "late archive poll receives cancellation");
            }
            stalled_archive(argv[0], true);
            stalled_archive(argv[0], false);
            tool_activation();
            surviving_converter();
            pending_picker();
            crashed_renderer();
        }
        std::puts("PASS workspace_lifecycle_test");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        result = 1;
    }
    if (timer)
        KillTimer(nullptr, timer);
    CoUninitialize();
    return result;
}
