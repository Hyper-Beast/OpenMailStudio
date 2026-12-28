// Standalone control experiment (not linked to the app). Run on the isolated QA desktop.
#define NOMINMAX
#include <windows.h> // commdlg.h requires the Win32 base types first.

#include <commdlg.h>
#include <cstdio>
#include <shobjidl.h>
#include <vector>

int wmain(int argc, wchar_t** argv) {
    const bool observe = argc == 3 && wcscmp(argv[2], L"--observe") == 0;
    if ((argc != 2 && !observe) || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 2;
    const bool modern = wcscmp(argv[1], L"modern") == 0;
    auto owner = CreateWindowExW(0, L"STATIC", L"QA picker control", WS_OVERLAPPEDWINDOW, 0, 0, 400,
                                 300, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!owner)
        return 2;
    ShowWindow(owner, SW_SHOW);
    if (!SetTimer(owner, 1, 250, [](HWND owner, UINT, UINT_PTR, DWORD) {
            const HWND dialog = GetLastActivePopup(owner);
            if (dialog != owner && GetWindow(dialog, GW_OWNER) == owner && IsWindowVisible(dialog))
                PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
        }))
        return 2;
    for (int i = 0; i < 12; ++i) {
        if (modern) {
            IFileOpenDialog* dialog = nullptr;
            if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&dialog))))
                return 1;
            const auto hr = dialog->Show(owner);
            dialog->Release();
            if (hr != HRESULT_FROM_WIN32(ERROR_CANCELLED))
                return 1;
        } else {
            std::vector<wchar_t> path(32768);
            OPENFILENAMEW f{sizeof(f)};
            f.hwndOwner = owner;
            f.lpstrFile = path.data();
            f.nMaxFile = 32768;
            f.lpstrFilter = L"Outlook (*.ost;*.pst)\0*.ost;*.pst\0*.*\0*.*\0\0";
            f.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
                      OFN_DONTADDTORECENT | OFN_EXPLORER;
            if (GetOpenFileNameW(&f) || CommDlgExtendedError())
                return 1;
        }
        DWORD handles = 0;
        if (!GetProcessHandleCount(GetCurrentProcess(), &handles))
            return 1;
        if (observe)
            std::printf("%d %lu\n", i, GetCurrentProcessId());
        else
            std::printf("cancel %d: %lu handles\n", i + 1, handles);
        std::fflush(stdout);
        if (observe && getchar() != '\n')
            return 2;
    }
    KillTimer(owner, 1);
    DestroyWindow(owner);
    CoUninitialize();
    return 0;
}
