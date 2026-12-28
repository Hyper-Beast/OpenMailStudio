// The CLI handles browsing and message export. Conversion modes use the integrated engine.
#include <cstdio>
#include <string_view>
#define NOMINMAX
#include <windows.h>

#include "browse_worker.h"
#include "converter.h"
#include "message_export.h"
#ifdef OPENMAILSTUDIO_MSG_COMPARISON_BUILD
#include "msg_comparison.h"
#endif

constexpr int kExitUsage = 1;
int wmain(int argc, wchar_t** argv) {
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32))
        return 1;
    if (argc >= 2 && (std::wstring_view(argv[1]) == L"--export-eml" ||
                      std::wstring_view(argv[1]) == L"--export-msg")) {
        try {
#ifdef OPENMAILSTUDIO_MSG_COMPARISON_BUILD
            if (argc >= 8 && std::wstring_view(argv[1]) == L"--export-msg" &&
                std::wstring_view(argv[3]) == L"--snapshot" &&
                std::wstring_view(argv[7]) == L"--comparison-copy") {
                bool omit = false;
                const wchar_t* supplement = nullptr;
                for (int i = 8; i < argc; ++i) {
                    const std::wstring_view arg(argv[i]);
                    if (arg == L"--omit-sent-folder" && !omit)
                        omit = true;
                    else if (arg == L"--account-supplement" && !supplement && i + 1 < argc &&
                             argv[i + 1][0] && !std::wstring_view(argv[i + 1]).starts_with(L"--"))
                        supplement = argv[++i];
                    else
                        return kExitUsage;
                }
                return openmailstudio::cli::run_msg_comparison(argv[4], argv[2], argv[5], argv[6], true,
                                                        true, omit, supplement);
            }
#endif
            return openmailstudio::cli::run_message_export(argc, argv);
        } catch (...) {
            std::fprintf(stderr, "export.resource_limit\n");
            return 2;
        }
    }
    if (argc >= 2 && std::wstring_view(argv[1]) == L"--browse-worker")
        return argc == 2 ? openmailstudio::cli::run_browse_worker() : kExitUsage;
    const auto result = openmailstudio::cli::run_converter(argc, argv);
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view option(argv[i]);
        if (option == L"--help" || option == L"-h") {
            std::puts("  openmailstudio-cli --browse-worker\n"
                      "      read-only duplex JSONL API\n"
                      "  openmailstudio-cli --export-eml <NID> --snapshot <SHA256> <input> <output.eml>\n"
                      "  openmailstudio-cli --export-msg <NID> --snapshot <SHA256> <input> <output.msg>");
            break;
        }
    }
    return result;
}
