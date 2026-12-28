#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlwapi.h>

#include "preview_profile.h"
#include "workspace_session.h"
#include "archive_host.h"
#include <wrl.h>

#include "workspace_conversion.h"
#include "workspace_caption.h"

namespace openmailstudio::gui::workspace_ui {
using Microsoft::WRL::ComPtr;
inline constexpr wchar_t origin[] = L"https://workspace.openmailstudio.invalid/";
inline constexpr UINT workspaceFailed = WM_APP + 60;
inline constexpr UINT archiveDialog = WM_APP + 71;
inline const std::wstring entry = std::wstring(origin) + L"index.html";
inline const std::wstring readerEntry = std::wstring(origin) + L"reader.html";
inline const std::wstring convertEntry = std::wstring(origin) + L"convert.html";
inline const std::wstring recoveryEntry = std::wstring(origin) + L"recovery.html";
inline const std::wstring openEntry = std::wstring(origin) + L"open.html";

struct Window : std::enable_shared_from_this<Window> {
    Window* root = this;
    bool fallback = false, failedView = false;
    std::string locale;
    HWND hwnd{};
    WorkspaceCaption caption;
    ws::Session session;
    ws::ArchiveHost archiveHost;
    std::optional<Json> archivePicker;
    std::unique_ptr<PreviewProfile> profile;
    ComPtr<ICoreWebView2Environment> env;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> web;
    OfflinePreview::CopyMenu copyHandler();
    ComPtr<ICoreWebView2ContextMenuRequestedEventArgs> copyArgs;
    ComPtr<ICoreWebView2Deferral> copyDeferral;
    std::vector<INT32> copyCommands;
    uint64_t copyTicket = 0;
    void finishCopy(uint64_t choice = 0);
    ComPtr<ICoreWebView2Environment5> env5;
    EventRegistrationToken exitToken{};
    bool shutting = false, exited = false, watching = false;
    std::vector<std::shared_ptr<Window>> readers;
    std::weak_ptr<Window> readerOpener;
    std::shared_ptr<Window> converter;
    std::shared_ptr<Window> recovery;
    std::unique_ptr<ws::Conversion> conversion;
    bool waitingForConverter = false;
    std::string uiLanguage; // Authoritative on the main window, including while a child is loading.
    bool directOpen = false;
    bool repairReminder = false;
    void promptSupport(const std::string& kind);
    void clearSupportPrompts();

    const std::string& currentLanguage(const std::string& requested) const;
    static std::wstring recoveryTitle(const std::string& lang);
    void relabel(const std::string& lang);
    bool showRecovery(const std::string& requested, const std::wstring& source, bool scan);
    bool showConverter(const std::string& requested, const std::wstring& source);
    const std::wstring& page() const;
    void closeReaders();
    void reap();
    bool openReader(uint32_t nid, const std::string& requested, const std::wstring& file = {},
                    const Json& terms = browse::array(), std::shared_ptr<void> embedded = {},
                    std::weak_ptr<Window> opener = {});
    bool createChild(const std::shared_ptr<Window>& child, const std::wstring& title, int width,
                     int height);
    HRESULT failed();
    void check_failed_owner();
    void resize();
    HRESULT resource(ICoreWebView2WebResourceRequestedEventArgs* a);
    void dispatch(const Json& j);
    HRESULT privateController(HWND target,
                              ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* done);
    HRESULT configure();
    void connect();
    void start();
    void finish();
    void closeWebView();
};
} // namespace openmailstudio::gui::workspace_ui
