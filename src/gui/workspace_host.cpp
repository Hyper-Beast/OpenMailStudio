#include "workspace_window.h"
#pragma comment(                                                                                   \
    linker,                                                                                        \
    "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='amd64' publicKeyToken='6595b64144ccf1df' language='*'\"")

#include "icon.h"
#include "wizard.h"
#include "workspace_roles.h"
#include "workspace_support.h"
#include <shellapi.h>
#include "mcp/config.h"
#include <appmodel.h>
#include <roapi.h>

using namespace openmailstudio::gui;
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using namespace openmailstudio::gui::workspace_ui;

namespace openmailstudio::gui::workspace_ui {
// Only an installed package should use the Store alias and old client registrations.
// A portable build must never route configuration to a different installed app.
static bool packagedApp() {
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH]{};
    UINT32 count = PACKAGE_FAMILY_NAME_MAX_LENGTH;
    return GetCurrentPackageFamilyName(&count, family) == ERROR_SUCCESS &&
           std::wstring_view(family) == L"KirinHuang.OpenMailStudio_jc6wphgy2m3am";
}

const std::string& Window::currentLanguage(const std::string& requested) const {
    return root->uiLanguage.empty() ? requested : root->uiLanguage;
}

std::wstring Window::recoveryTitle(const std::string& lang) {
    return std::wstring(ws::productName) + L" · " +
           Strings({ws::wide(lang)}).get(Text::pst_recovery);
}

void Window::relabel(const std::string& lang) {
    if (shutting)
        return;
    locale = lang;
    if (conversion) {
        conversion->lang = lang;
        conversion->publish();
    } else if (session.recoveryWindow) {
        session.recoveryLang = lang;
        SetWindowTextW(hwnd, recoveryTitle(lang).c_str());
        session.reply(0, "recovery_source",
                      session.recoveryInfo()); // Same revision: keep scan/preview.
    } else if (session.boundNid) {
        session.setReaderLanguage(lang);
    }
    for (const auto& reader : readers)
        reader->relabel(lang);
    if (converter)
        converter->relabel(lang);
    if (recovery)
        recovery->relabel(lang);
}

bool Window::showRecovery(const std::string& requested, const std::wstring& source, bool scan) {
    const auto& lang = currentLanguage(requested);
    const auto title = recoveryTitle(lang);
    if (auto active = recovery; active && !active->shutting) {
        auto& s = active->session;
        ShowWindow(active->hwnd, IsIconic(active->hwnd) ? SW_RESTORE : SW_SHOW);
        if (active->shutting)
            return false;
        SetForegroundWindow(GetLastActivePopup(active->hwnd));
        if (active->shutting)
            return false;
        const bool replace = !source.empty() && source != s.recoverySource;
        if (replace && s.recoveryBusy())
            return false;
        s.fromMailbox = scan;
        s.recoveryLang = lang;
        SetWindowTextW(active->hwnd, title.c_str());
        if (active->shutting)
            return false;
        if (replace || (scan && !s.recoveryBusy()))
            s.selectRecovery(source, scan);
        else
            s.reply(0, "recovery_source", s.recoveryInfo());
        return true;
    }
    auto child = std::make_shared<Window>();
    child->session.recoveryWindow = true;
    child->locale = lang;
    child->session.viewRebuilt = [this](const std::wstring& output) {
        if (shutting || !recovery || recovery->shutting || !session.offerRebuilt(output))
            return false;
        if (IsIconic(hwnd))
            ShowWindow(hwnd, SW_RESTORE);
        ShowWindow(recovery->hwnd, SW_MINIMIZE);
        SetForegroundWindow(hwnd);
        return true;
    };
    child->session.recoveryLang = lang;
    child->session.recoverySource = source;
    child->session.scanOnHandoff = scan;
    child->session.fromMailbox = scan;
    child->session.worker = session.worker;
    if (!createChild(child, title, 840, 650))
        return false;
    recovery = child;
    return true;
}

bool Window::showConverter(const std::string& requested, const std::wstring& source) {
    const auto& lang = currentLanguage(requested);
    if (auto active = converter; active && !active->shutting) {
        auto& c = *active->conversion;
        c.dock(false);
        if (active->shutting)
            return false;
        if (!source.empty() && source != c.source) {
            if (c.running || c.picking)
                return false;
            c.selected(source, true);
            c.publish();
        }
        return true;
    }
    auto child = std::make_shared<Window>();
    child->conversion = std::make_unique<ws::Conversion>();
    child->locale = lang;
    child->conversion->lang = lang;
    child->conversion->worker = session.worker;
    if (!source.empty())
        child->conversion->selected(source, true);
    child->conversion->dockStatus = [this](Json d) {
        session.reply(0, "conversion", std::move(d));
    };
    child->conversion->reply = [w = child.get()](uint64_t id, const std::string& status, Json d) {
        w->session.reply(id, status, std::move(d));
    };
    if (!createChild(child, L"OpenMailStudio · OST → PST", 740, 620))
        return false;
    child->conversion->window = child->hwnd;
    converter = child;
    return true;
}

const std::wstring& Window::page() const {
    return conversion               ? convertEntry
           : session.recoveryWindow ? recoveryEntry
           : session.boundNid       ? readerEntry
           : directOpen             ? openEntry
                                    : entry;
}

void Window::closeReaders() {
    for (const auto& child : readers) {
        if (!child->shutting)
            DestroyWindow(child->hwnd);
        child->session.stop();
        child->session.unbindReader();
    }
    readers.clear();
}

void Window::reap() {
    std::erase_if(readers, [](const auto& reader) {
        if (!reader->shutting || !reader->session.settled())
            return false;
        reader->session.unbindReader();
        return true;
    });
}

bool Window::openReader(uint32_t nid, const std::string& requested, const std::wstring& file,
                        const Json& terms, std::shared_ptr<void> embedded,
                        std::weak_ptr<Window> opener) {
    const auto& lang = currentLanguage(requested);
    if (!file.empty() && !embedded)
        for (const auto& old : readers)
            if (old->session.standaloneWindow && !old->session.embeddedCopy && !old->shutting)
                DestroyWindow(old->hwnd);
    reap();
    for (const auto& reader : readers)
        if (!reader->session.standaloneWindow && file.empty() && !reader->shutting &&
            reader->session.boundNid == nid) {
            reader->session.readerTerms = terms;
            reader->session.reply(0, "reader_terms", terms);
            if (IsIconic(reader->hwnd))
                ShowWindow(reader->hwnd, SW_RESTORE);
            SetForegroundWindow(reader->hwnd);
            return true;
        }
    if (readers.size() >= 4 || !env)
        return false;
    auto child = std::make_shared<Window>();
    child->locale = lang;
    child->readerOpener = std::move(opener);
    if (file.empty()) {
        child->session.bindReader(session, nid, lang);
        child->session.readerTerms = terms;
    } else {
        child->session.worker = session.worker;
        child->session.embeddedCopy = std::move(embedded);
        child->session.standalone(file, lang);
    }
    const auto title = ws::readerTitle(
        file.empty() ? session.sourceFilename() : std::filesystem::path(file).filename().wstring());
    if (!createChild(child, title, 780, 760)) {
        child->session.unbindReader();
        return false;
    }
    readers.push_back(child);
    return true;
}

bool Window::createChild(const std::shared_ptr<Window>& child, const std::wstring& title, int width,
                         int height) {
    child->root = root;
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    if (child->conversion || child->session.recoveryWindow) {
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
            const auto& r = mi.rcWork;
            const auto dpi = GetDpiForWindow(hwnd);
            width = std::min<int>(r.right - r.left, MulDiv(width, dpi, 96));
            height = std::min<int>(r.bottom - r.top, MulDiv(height, dpi, 96));
            x = r.left + (r.right - r.left - width) / 2;
            y = r.top + (r.bottom - r.top - height) / 2;
        }
    } else {
        RECT parent{};
        MONITORINFO mi{sizeof(mi)};
        if (GetWindowRect(hwnd, &parent) &&
            GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
            // Window and monitor rectangles already use the same physical pixels.
            const auto& work = mi.rcWork;
            if (IsIconic(hwnd))
                parent = work;
            auto axis = [](LONG first, LONG last, LONG low, LONG high, int& pos, int& size) {
                size = std::min<int>(high - low, MulDiv(last - first, 4, 5));
                pos = std::clamp(first + (last - first - size) / 2, low, high - size);
            };
            axis(parent.left, parent.right, work.left, work.right, x, width);
            axis(parent.top, parent.bottom, work.top, work.bottom, y, height);
        }
    }
    if (!CreateWindowW(L"OpenMailStudioWorkspace", title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x,
                       y, width, height, hwnd, nullptr, GetModuleHandleW(nullptr), child.get()))
        return false;
    child->env = env;
    child->connect();
    ShowWindow(child->hwnd, SW_SHOW);
    auto hr = privateController(child->hwnd,
                                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                                    [child](HRESULT r, ICoreWebView2Controller* c) -> HRESULT {
                                        if (child->shutting) {
                                            if (c)
                                                c->Close();
                                            return S_OK;
                                        }
                                        if (FAILED(r) || !c)
                                            return child->failed();
                                        child->controller = c;
                                        if (FAILED(c->get_CoreWebView2(&child->web)) ||
                                            FAILED(child->configure()))
                                            return child->failed();
                                        return S_OK;
                                    })
                                    .Get());
    if (FAILED(hr))
        DestroyWindow(child->hwnd);
    return SUCCEEDED(hr);
}

HRESULT Window::failed() {
    if (!shutting && !failedView) {
        failedView = true;
        const auto strings = locale.empty() ? Strings{} : Strings({ws::wide(locale)});
        if (root == this) {
            fallback = MessageBoxW(hwnd, strings.get(Text::workspace_fallback).c_str(),
                                   ws::productName, MB_YESNO | MB_ICONQUESTION) == IDYES;
        } else
            MessageBoxW(
                hwnd,
                strings.get(conversion ? Text::workspace_conversion_failed : Text::workspace_failed)
                    .c_str(),
                ws::productName, MB_OK | MB_ICONERROR);
        if (conversion && conversion->running) {
            conversion->closing = conversion->stopping = true;
            conversion->process.stop();
            ShowWindow(hwnd, SW_HIDE);
        }
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
    return E_FAIL;
}

void Window::check_failed_owner() {
    if (conversion && root != this && root->failedView && root->waitingForConverter &&
        !conversion->running && !conversion->picking)
        PostMessageW(root->hwnd, WM_CLOSE, 0, 0);
}

void Window::promptSupport(const std::string& kind) {
    if (!web || shutting)
        return;
    auto data = browse::object();
    data.object["kind"] = browse::string(kind);
    session.reply(0, "support", std::move(data));
}

void Window::clearSupportPrompts() {
    repairReminder = false;
    promptSupport("disabled");
    for (const auto& child : readers)
        child->clearSupportPrompts();
    if (converter)
        converter->clearSupportPrompts();
    if (recovery)
        recovery->clearSupportPrompts();
}

void Window::dispatch(const Json& j) {
    if (failedView)
        return;
    const auto op = j.string_at("op");
    const auto id = j.uint_at("id").value_or(0);
    if (op == "copy_choice") {
        if (id && j.object.size() == 4 && copyDeferral && j.uint_at("ticket") == copyTicket)
            finishCopy(j.uint_at("choice").value_or(0));
        return;
    }
    if (op == "mcp" && id && root == this) {
        return session.reply(id, "ok", mcp::settings(j, packagedApp(), hwnd));
    }
    if (op == "support_open" && id) {
        const auto url = support::destination(j.string_at("channel"));
        const bool ok = j.object.size() == 3 && url &&
                        INT_PTR(ShellExecuteW(hwnd, L"open", url, nullptr, nullptr, SW_SHOWNORMAL)) > 32;
        return session.reply(id, ok ? "ok" : "error");
    }
    if (op == "support_disable" && id) {
        const bool ok = j.object.size() == 2 && support::disable(HKEY_CURRENT_USER);
        if (ok)
            root->clearSupportPrompts();
        return session.reply(id, ok ? "ok" : "error");
    }
    // Viewing a rebuilt file minimizes the repair window. Follow the user's choice.
    if (op == "support_repair_result" && id && session.recoveryWindow && j.object.size() == 2) {
        if (std::exchange(repairReminder, false))
            (IsIconic(hwnd) ? root : this)->promptSupport("pst");
        return;
    }
    if (op == "support_count" && id) {
        const auto event = j.string_at("event");
        const auto count = j.uint_at("count").value_or(0);
        if (j.object.size() != 4 || count > 11 || (event == "launch" && root != this) ||
            (event == "ost" && !conversion) || (event == "pst" && !session.recoveryWindow))
            return;
        const bool due = support::record(HKEY_CURRENT_USER, event, static_cast<unsigned>(count));
        if (event == "pst") {
            repairReminder = due;
        } else if (due) {
            (conversion && conversion->docked ? root : this)
                ->promptSupport(event == "ost" ? "ost" : "general");
        }
        return;
    }
    if (op == "ui_language") {
        if (root == this && id && j.object.size() == 3) {
            const auto lang = j.string_at("lang");
            if (lang != uiLanguage &&
                std::any_of(std::begin(kCatalogs), std::end(kCatalogs),
                            [&](const auto& catalog) { return catalog.locale == lang; })) {
                uiLanguage = lang;
                relabel(uiLanguage);
            }
        }
        return;
    }
    if (op == "workspace") {
        if (root != this || !id)
            return session.reply(id, "error");
        if (archiveHost.busy() || (converter && converter->conversion->running) ||
            (recovery && recovery->session.recoveryBusy()))
            return session.reply(id, "busy");
    }
    if (root->session.workspaceBusy() &&
        (op == "convert_start" || op == "recovery_scan" || op == "archive" || op == "open_rebuilt"))
        return session.reply(id, "busy");
    if (root == this && op == "archive" && id) {
        if (j.string_at("action") != "poll" && j.string_at("action") != "cancel" &&
            ((converter && converter->conversion->running) ||
             (recovery && recovery->session.recoveryBusy()) || session.archiveBusy()))
            return session.reply(id, "busy");
        if (j.string_at("action") == "source" || j.string_at("action") == "output") {
            if (archivePicker || !PostMessageW(hwnd, archiveDialog, 0, 0))
                return session.reply(id, "busy");
            archivePicker = j;
            return;
        }
        return session.reply(id, "ok", archiveHost.handle(hwnd, session.worker, j));
    }
    if (root->archiveHost.busy() &&
        (op == "pick" || op == "recent_open" || op == "conversion_open" || op == "recovery_open" ||
         op == "convert_start" || op == "recovery_scan" || op == "center"))
        return session.reply(id, "busy");
    if (conversion)
        conversion->receive(j);
    else
        session.receive(j, HKEY_CURRENT_USER);
}

void Window::connect() {
    session.window = hwnd;
#ifdef OPENMAILSTUDIO_ONEOCR_ENABLED
    session.recognizer = ws::previewRecognizer();
#endif
    session.focusShell = [this] {
        if (controller)
            controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    };
    session.openEmbedded = [this](const std::wstring& file, std::shared_ptr<void> copy) {
        return root->openReader(1, locale, file, browse::array(), std::move(copy),
                                weak_from_this());
    };
    if (root == this || session.recoveryWindow) {
        session.openReader = [this](uint32_t nid, const std::string& lang, const Json& terms) {
            return openReader(nid, lang, {}, terms);
        };
        session.closeReaders = [this] { closeReaders(); };
    }
    session.recordOpened = [this](const std::wstring& path) {
        if (!root->shutting && root->session.recent.record(path))
            root->session.reply(0, "recent", root->session.recentData());
    };
    if (!conversion)
        session.initializeBody(copyHandler());
    session.printPdf = [this](std::function<void(IStream*)> done) {
        ComPtr<ICoreWebView2_16> printer;
        ComPtr<ICoreWebView2Environment6> printEnv;
        ComPtr<ICoreWebView2PrintSettings> settings;
        if (!web || FAILED(web.As(&printer)) || FAILED(env.As(&printEnv)) ||
            FAILED(printEnv->CreatePrintSettings(&settings)) ||
            FAILED(settings->put_ShouldPrintHeaderAndFooter(FALSE)) ||
            FAILED(settings->put_ShouldPrintBackgrounds(FALSE)))
            return false;
        return SUCCEEDED(printer->PrintToPdfStream(
            settings.Get(), Callback<ICoreWebView2PrintToPdfStreamCompletedHandler>(
                                [done = std::move(done)](HRESULT hr, IStream* stream) -> HRESULT {
                                    done(SUCCEEDED(hr) ? stream : nullptr);
                                    return S_OK;
                                })
                                .Get()));
    };
    session.post = [this](const Json& value) {
        if (web && !shutting && !failedView &&
            FAILED(web->PostWebMessageAsJson(ws::wide(browse::encode(value)).c_str())))
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
    };
}

} // namespace openmailstudio::gui::workspace_ui

namespace {
LRESULT CALLBACK proc(HWND hwnd, UINT m, WPARAM w, LPARAM l) {
    auto app = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        app = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        app->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    // A native file dialog may dispatch mailbox close while a child handler is still on-stack.
    auto hold = app ? app->weak_from_this().lock() : nullptr;
    if (app && m != WM_NCDESTROY)
        if (auto handled = app->caption.handle(hwnd, m, w, l))
            return *handled;
    if (app)
        switch (m) {
        case workspaceFailed:
            app->failed();
            return 0;
        case WM_CLOSE:
            if (app->recovery && !app->recovery->shutting) {
                const auto child = app->recovery;
                if (!IsWindowEnabled(child->hwnd)) {
                    SetForegroundWindow(GetLastActivePopup(child->hwnd));
                    return 0;
                }
                SendMessageW(child->hwnd, WM_CLOSE, 0, 0);
                if (!child->shutting)
                    return 0;
            }
            if ((app->session.recoveryWindow && app->session.recoveryWriting()) ||
                app->session.workspaceWriting()) {
                SetForegroundWindow(GetLastActivePopup(hwnd));
                if (app->web && !app->failedView)
                    app->session.reply(0, "close_busy");
                else
                    MessageBoxW(hwnd, Strings({ws::wide(app->session.recoveryLang)})
                                          .get(Text::viewer_busy).c_str(),
                                ws::productName, MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (app->conversion && !app->conversion->mayClose())
                return 0;
            if (app->converter && !app->converter->shutting) {
                const auto child = app->converter;
                if (app->failedView) {
                    app->waitingForConverter = true;
                    // Give the surviving converter its own taskbar entry before
                    // hiding the failed owner. It must remain reachable after minimize.
                    SetWindowLongPtrW(child->hwnd, GWLP_HWNDPARENT, 0);
                    ShowWindow(hwnd, SW_HIDE);
                }
                if (!IsWindowEnabled(child->hwnd)) {
                    SetForegroundWindow(GetLastActivePopup(child->hwnd));
                    return 0;
                }
                child->conversion->dock(false);
                SendMessageW(child->hwnd, WM_CLOSE, 0, 0);
                if (!child->shutting) {
                    app->waitingForConverter = app->failedView || child->conversion->closing;
                    if (app->failedView) {
                        ShowWindow(hwnd, SW_HIDE);
                        ShowWindow(child->hwnd, SW_RESTORE);
                        SetForegroundWindow(child->hwnd);
                    }
                    return 0;
                }
            }
            // All readers are owned by the workspace, even when opened from a
            // different reader. Restore the opener before Windows picks a Z-order
            // successor, but never take activation from a different window.
            if (app->root != app && GetActiveWindow() == hwnd && !app->root->failedView &&
                !app->root->shutting) {
                auto available = [](HWND target) {
                    return IsWindowVisible(target) && IsWindowEnabled(target) && !IsIconic(target);
                };
                const HWND owner = GetWindow(hwnd, GW_OWNER);
                auto opener = app->readerOpener.lock();
                if (opener && !opener->shutting && !opener->failedView && available(opener->hwnd))
                    SetActiveWindow(opener->hwnd);
                else if (owner && owner == app->root->hwnd && available(owner))
                    SetActiveWindow(owner);
            }
            break;
        case WM_SYSCOMMAND:
            if (app->conversion && !app->root->failedView && (w & 0xfff0) == SC_MINIMIZE) {
                app->conversion->dock(true);
                return 0;
            }
            break;
        case WM_DPICHANGED: {
            const auto& bounds = *reinterpret_cast<const RECT*>(l);
            SetWindowPos(hwnd, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                         bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
            app->resize();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_SIZE:
            if (app->conversion && !app->root->failedView && w == SIZE_MINIMIZED) {
                app->conversion->dock(true);
                return 0;
            }
            app->resize();
            return 0;
        case kWorkerChanged:
            if (app->conversion) {
                app->conversion->changed();
                app->check_failed_owner();
            }
            return 0;
        case ws::conversion_dialog:
            if (app->conversion) {
                app->conversion->pick();
                app->check_failed_owner();
            }
            return 0;
        case archiveDialog:
            if (auto job = std::exchange(app->archivePicker, {})) {
                auto id = job->uint_at("id").value_or(0);
                auto data = app->archiveHost.handle(hwnd, app->session.worker, *job);
                app->session.reply(id, "ok", std::move(data));
            }
            return 0;
        case ws::workspace_dialog:
            app->session.workspaceDialog();
            return 0;
        case ws::pick_file:
            app->session.pick();
            return 0;
        case ws::recent_checked:
            app->session.checkedRecent(w, l != 0);
            return 0;
        case ws::attachment_action:
            app->session.finish_attachment(w);
            // Standalone attachment readers aren't in Session::views. Returning
            // to the workspace releases the source and closes all its readers.
            if (app->readers.empty())
                app->session.finishWorkspacePreview();
            return 0;
        case ws::mail_export_dialog:
            app->session.save_mail(w);
            return 0;
        case ws::batch_folder_dialog:
            app->session.choose_batch_folder(w);
            return 0;
        case ws::pdf_dialog:
            app->session.pickPdf(w);
            return 0;
        case ws::pdf_copy_step:
            app->session.copyPdf(w);
            return 0;
        case kBrowseChanged:
            app->session.pump();
            app->reap();
            if (app->readers.empty())
                app->session.finishWorkspacePreview();
            return 0;
        case kPreviewChanged:
            app->session.bodyChanged();
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            if (app->root != app) {
                if (app->root->converter.get() == app)
                    app->root->converter.reset();
                if (app->root->recovery.get() == app)
                    app->root->recovery.reset();
            }
            break;
        case WM_DESTROY:
            app->shutting = true;
            app->session.cancelRecentProbe();
            if (app->conversion) {
                app->conversion->process.stop();
                app->conversion->docked = false;
                app->conversion->dockStatus(app->conversion->summary());
                if (app->root != app && app->root->waitingForConverter)
                    PostMessageW(app->root->hwnd, WM_CLOSE, 0, 0);
                app->closeWebView();
            } else if (app->session.recoveryWindow) {
                app->session.release("closed");
                app->closeWebView();
            } else if (app->session.boundNid) {
                app->session.retireReader();
                if (app->root != app && !app->root->shutting)
                    PostMessageW(app->root->hwnd, kBrowseChanged, 0, 0);
                if (app->session.standaloneWindow)
                    app->session.stop();
                app->closeWebView();
            } else
                PostQuitMessage(0);
            return 0;
        }
    return DefWindowProcW(hwnd, m, w, l);
}
int nativeFallback(HINSTANCE instance, int show, const std::wstring& engine) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),
                                  ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS | ICC_LINK_CLASS};
    if (!InitCommonControlsEx(&controls))
        return 1;
    Strings strings(preferred_ui_languages(), ws::productName);
    Wizard wizard(strings, 0, false, engine);
    if (!wizard.create(instance, SW_HIDE))
        return 1;
    ShowWindow(wizard.window(), show);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(GetAncestor(msg.hwnd, GA_ROOT), &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return 0;
}
} // namespace
_Use_decl_annotations_ int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR |
                                  LOAD_LIBRARY_SEARCH_SYSTEM32))
        return 1;
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv)
        return 2;
#ifdef OPENMAILSTUDIO_ONEOCR_ENABLED
    if (argc == 2 && std::wstring_view(argv[1]) == L"--picture-worker") {
        LocalFree(argv);
        return ws::runVisionWorker();
    }
#endif
#ifdef OPENMAILSTUDIO_RELEASE
    if (argc == 2 && std::wstring_view(argv[1]) == L"--browse-worker" &&
        !ws::private_browse_pipe()) {
        LocalFree(argv);
        return 5;
    }
    constexpr bool development = false;
#else
    constexpr bool development = true;
#endif
    if (argc >= 2 && std::wstring_view(argv[1]) == L"--mcp") {
        int code = mcp::serve(argc, argv, packagedApp(), development);
        LocalFree(argv);
        return code;
    }
    auto result = ws::internal_role(argc, argv);
    std::wstring argument = argc == 2 ? argv[1] : L"";
    LocalFree(argv);
    if (result)
        return *result;
    if (argc > 2)
        return 2;
    if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED)))
        return 1;
    // Also cover browser-process startup, before a controller exists to receive its color.
    SetEnvironmentVariableW(L"WEBVIEW2_DEFAULT_BACKGROUND_COLOR", L"FFFFFFFF");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int code = 1;
    {
        auto rootWindow = std::make_shared<Window>();
        auto& app = *rootWindow;
        if (!argument.empty()) {
            std::error_code ec;
            auto source = std::filesystem::absolute(argument, ec);
            if (!ec) {
                app.session.startupPath = source.wstring();
                app.directOpen = true;
            }
        }
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = instance;
        wc.lpszClassName = L"OpenMailStudioWorkspace";
        wc.lpfnWndProc = proc;
        auto loadIcon = [instance](int cx, int cy) {
            return static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_OPENMAILSTUDIO),
                                                 IMAGE_ICON, GetSystemMetrics(cx),
                                                 GetSystemMetrics(cy), LR_SHARED));
        };
        wc.hIcon = loadIcon(SM_CXICON, SM_CYICON);
        wc.hIconSm = loadIcon(SM_CXSMICON, SM_CYSMICON);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
        const bool maximize = show == SW_SHOWNORMAL || show == SW_SHOWDEFAULT || show == SW_SHOW ||
                              show == SW_SHOWMAXIMIZED;
        const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | (maximize ? WS_MAXIMIZE : 0);
        if (RegisterClassExW(&wc) &&
            CreateWindowW(wc.lpszClassName, ws::productName, style, CW_USEDEFAULT, CW_USEDEFAULT,
                          1180, 800, nullptr, nullptr, instance, &app)) {
            ShowWindow(app.hwnd, maximize ? SW_SHOWMAXIMIZED : show);
            app.start();
            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            app.finish();
#ifdef OPENMAILSTUDIO_ONEOCR_ENABLED
            ws::stopPreviewRecognizer();
#endif
            code = 0;
            if (app.fallback)
                code = nativeFallback(instance, show, app.session.worker);
        }
    }
    RoUninitialize();
    return code;
}
