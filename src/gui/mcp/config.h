#pragma once
#include "common.h"
namespace openmailstudio::gui::mcp {
struct Config {
    fs::path home, codex, claude, launcher, cli;
    bool codexInstalled, claudeInstalled, deepseekInstalled;
    J update(const S& client, const S& action);
};
inline fs::path registrationHome(const fs::path& local, bool packaged) {
    return local / L"OpenMailStudio" / (packaged ? L"Mcp" : L"McpDev");
}
Config detect(bool store);
S read(const fs::path& path);
void replace(const fs::path& path, const S& expected, const S& data);
S registration(const fs::path& home, const S& key);
J settings(const J& request, bool store, HWND owner);
} // namespace openmailstudio::gui::mcp
