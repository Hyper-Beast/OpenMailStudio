// Standalone SDK control: no product code, file dialog, CDP connection or worker.
// Run through handle_control.py on the isolated QA desktop.
#define NOMINMAX
#include <WebView2.h>
#include <cstdio>
#include <string_view>
#include <windows.h>
#include <wrl.h>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {
void check(HRESULT hr) {
    if (FAILED(hr)) {
        std::fprintf(stderr, "WebView control failed: 0x%08lx\n", hr);
        ExitProcess(1);
    }
}
void pump() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
}
template <class T> void wait_for(const ComPtr<T>& object) {
    const auto until = GetTickCount64() + 20000;
    while (!object && GetTickCount64() < until)
        pump();
    if (!object)
        check(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
}
HWND window(HWND owner) {
    auto hwnd =
        CreateWindowExW(0, L"STATIC", L"QA controller", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 20,
                        420, 300, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd)
        check(E_FAIL);
    return hwnd;
}
ComPtr<ICoreWebView2Controller> view(ICoreWebView2Environment* env, HWND hwnd) {
    ComPtr<ICoreWebView2Controller> ctl;
    check(env->CreateCoreWebView2Controller(
        hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                  [&](HRESULT hr, ICoreWebView2Controller* value) -> HRESULT {
                      check(hr);
                      ctl = value;
                      return S_OK;
                  })
                  .Get()));
    wait_for(ctl);
    return ctl;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 && !(argc == 3 && std::wstring_view(argv[2]) == L"--window-only"))
        return 2; // new, private QA output directory supplied by driver
    check(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    {
        ComPtr<ICoreWebView2Environment> env;
        check(CreateCoreWebView2EnvironmentWithOptions(
            nullptr, argv[1], nullptr,
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [&](HRESULT hr, ICoreWebView2Environment* value) -> HRESULT {
                    check(hr);
                    env = value;
                    return S_OK;
                })
                .Get()));
        wait_for(env);
        auto owner = window(nullptr);
        auto root = view(env.Get(), owner);
        ComPtr<ICoreWebView2> web;
        UINT32 browser = 0;
        check(root->get_CoreWebView2(&web));
        check(web->get_BrowserProcessId(&browser));
        for (int i = 0; i < 20; ++i) {
            auto hwnd = window(owner);
            if (argc == 2) {
                auto child = view(env.Get(), hwnd);
                check(child->Close());
            }
            DestroyWindow(hwnd);
            const auto until = GetTickCount64() + 1000;
            while (GetTickCount64() < until)
                pump();
            std::printf("%d %lu\n", i, static_cast<unsigned long>(browser));
            std::fflush(stdout);
            if (getchar() != '\n')
                return 2;
        }
        check(root->Close());
        DestroyWindow(owner);
    }
    CoUninitialize();
}
