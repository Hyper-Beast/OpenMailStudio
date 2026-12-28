#include <iostream>

#include "mcp/common.h"
#include "mcp/config.h"
#include "mcp/history.h"
using namespace ost2pst::gui::mcp;
int wmain(int argc, wchar_t** argv) {
    if (argc != 4)
        return 2;
    auto root = fs::path(argv[1]);
    Config c{root / L"state",
             root / L"codex",
             root / L"claude",
             root / L"launcher.exe",
             {},
             true,
             true,
             true};
    try {
        if (std::wstring_view(argv[3]) == L"store-entry") {
            // Use Store discovery only with the isolated test paths and never write.
            auto store = detect(true);
            if (store.home != root / L"OpenMailStudio/Mcp" || store.codex != root / L"codex" ||
                store.claude != root / L"roaming/Claude")
                return 2;
            c.home = store.home;
            c.claude = store.claude;
            c.launcher = store.launcher;
            std::cout << encode(c.update(utf(argv[2]), "inspect"));
            return 0;
        }
        if (utf(argv[2]) == "display" || utf(argv[2]) == "details" ||
            utf(argv[2]) == "history" || utf(argv[2]) == "clear" || utf(argv[2]) == "cancel") {
            History log(c.home);
            auto reply = utf(argv[2]) == "display"
                             ? log.snapshot(std::wcstoul(argv[3], nullptr, 10), 50, true)
                             : log.action(utf(argv[2]), utf(argv[3]));
            std::cout << encode(reply);
            return 0;
        }
        if (std::wstring_view(argv[3]) == L"race") {
            auto path = root / "codex/config.toml";
            replace(path, "outdated bytes", "wrong");
            return 1;
        }
        if (std::wstring_view(argv[3]) == L"cli") {
            c.cli = detect(false).cli;
            if (c.cli.empty()) {
                std::cout << "{\"state\":\"unavailable\"}";
                return 0;
            }
            std::cout << encode(c.update("codex", "add"));
            return 0;
        }
        auto action = utf(argv[3]);
        if (action.starts_with("store-") || action.starts_with("dev-")) {
            const bool store = action.starts_with("store-");
            c.home = registrationHome(root, store);
            c.launcher = store ? root / L"Microsoft/WindowsApps/OpenMailStudioMcp.exe"
                               : root / L"OpenMailStudio-1.0.0.0-Preview-x64.exe";
            action.erase(0, action.find('-') + 1);
        }
        auto r = c.update(utf(argv[2]), action);
        std::cout << encode(r);
    } catch (const Error& e) {
        std::cout << encode(failure(e.code));
    }
}
