#define NOMINMAX
// Windows extension headers require the base Windows types before include sorting.
// clang-format off
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
// clang-format on

#include "wizard.h"
#include "offline_preview.h"

_Use_decl_annotations_ int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32))
        return 1;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(com))
        return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&controls);
    int code = 1;
    {
        openmailstudio::gui::Wizard wizard;
        if (wizard.create(instance, show)) {
            MSG message{};
            int result;
            while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
                if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN &&
                    (message.hwnd == GetDlgItem(wizard.window(), openmailstudio::gui::kPath) ||
                     message.hwnd == wizard.window())) {
                    const auto action = LOWORD(SendMessageW(wizard.window(), DM_GETDEFID, 0, 0));
                    SendMessageW(wizard.window(), WM_COMMAND, action, 0);
                    continue;
                }
                HWND root = message.hwnd ? GetAncestor(message.hwnd, GA_ROOT) : wizard.window();
                if (!IsDialogMessageW(root, &message)) {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
            }
            code = result == -1 ? 1 : static_cast<int>(message.wParam);
        }
    }
    openmailstudio::gui::OfflinePreview::retire_exit_watches();
    CoUninitialize();
    return code;
}
