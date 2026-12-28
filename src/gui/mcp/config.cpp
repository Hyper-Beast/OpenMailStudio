#include "config.h"

#include <appmodel.h>
#include <commdlg.h>

#include "export.h"
#include "history.h"
#pragma warning(push, 0)
#include "../../../third_party/tomlplusplus/toml.hpp"
#pragma warning(pop)
namespace ost2pst::gui::mcp {
S read(const fs::path& path) {
    if (!fs::exists(path))
        return {};
    auto n = fs::file_size(path);
    require(n <= 8 * 1024 * 1024, "config_limit");
    std::ifstream f(path, std::ios::binary);
    S data(size_t(n), 0);
    require(bool(f.read(data.data(), n)) && f.peek() == EOF, "access_denied");
    return data;
}
void replace(const fs::path& path, const S& expected, const S& data) {
    fs::create_directories(path.parent_path());
    auto tmp = path.parent_path() / (id() + ".tmp");
    Handle out(CreateFileW(tmp.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, nullptr));
    require(out.valid(), "access_denied");
    try {
        DWORD done = 0;
        require(WriteFile(out.h, data.data(), DWORD(data.size()), &done, nullptr) &&
                    done == data.size() && FlushFileBuffers(out.h),
                "disk_full");
        Handle guard(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!guard.valid())
            require(GetLastError() == ERROR_FILE_NOT_FOUND && expected.empty(), "conflict");
        else
            require(!(GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) &&
                        read(path) == expected,
                    "conflict");
        auto dest = fs::absolute(path).native();
        std::vector<BYTE> buffer(sizeof(FILE_RENAME_INFO) + dest.size() * sizeof(wchar_t));
        auto info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
        info->Flags = guard.valid()
                          ? FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS
                          : 0;
        info->FileNameLength = DWORD(dest.size() * sizeof(wchar_t));
        memcpy(info->FileName, dest.data(), info->FileNameLength);
        require(SetFileInformationByHandle(out.h, FileRenameInfoEx, info, DWORD(buffer.size())) !=
                    0,
                "access_denied");
        out.reset();
        require(read(path) == data, "conflict");
    } catch (...) {
        out.reset();
        DeleteFileW(tmp.c_str());
        throw;
    }
}
namespace {
const S service = "openmailstudio";
const S clients[] = {"codex", "claude", "deepseek"};
auto storage(const fs::path& home, const S& client) {
    return home / (client + ".registration");
}
S block(const S& launch, const S& token) {
    return "[mcp_servers.openmailstudio]\ncommand = " + json_quote(launch) +
           "\nargs = [\"--mcp\", \"" + token + "\"]\n";
}
J client_entry(const S& launch, const S& token) {
    return obj({{"command", str(launch)}, {"args", arr({str("--mcp"), str(token)})}});
}
// A matching service name alone never grants permission to replace an entry.
fs::path other_registration(const fs::path& home, const S& client, const J& entry) {
    const bool store = home.filename() == L"Mcp";
    if (home.parent_path().filename() != L"OpenMailStudio" ||
        (!store && home.filename() != L"McpDev"))
        return {};
    auto command = fs::path(wide(entry.string_at("command")));
    if (!command.is_absolute())
        return {};
    if (store) {
        auto name = lower(command.filename().native());
        if (name != L"ost2pst-workspace.exe" && name != L"openmailstudio.exe" &&
            !(name.starts_with(L"openmailstudio-") && name.ends_with(L"-preview-x64.exe")))
            return {};
    } else if (command !=
               home.parent_path().parent_path() / L"Microsoft/WindowsApps/OpenMailStudioMcp.exe") {
        return {};
    }
    return storage(registrationHome(home.parent_path().parent_path(), !store), client);
}
struct Document {
    S raw;
    bool codex;
    J data = obj(), entry;
    S owned;
    Document(S content, bool tomlFile) : raw(std::move(content)), codex(tomlFile) {
        if (raw.empty())
            return;
        if (codex) {
            try {
                auto doc = toml::parse(raw);
                auto all = doc["mcp_servers"];
                if (all)
                    require(all.is_table(), "invalid_config");
                auto found = all[service];
                if (found) {
                    entry = obj();
                    auto cmd = found["command"].value<S>(), key = found["args"][1].value<S>();
                    if (cmd && key) {
                        auto exact = block(*cmd, *key);
                        auto pos = raw.find(exact);
                        if (found.is_table() && found.as_table()->size() == 2 &&
                            found["args"].is_array() && found["args"].as_array()->size() == 2 &&
                            found["args"][0].value_or(S{}) == "--mcp" && pos != S::npos &&
                            (pos == 0 || raw[pos - 1] == '\n') &&
                            raw.find(exact, pos + 1) == S::npos) {
                            owned = exact;
                            entry = client_entry(*cmd, *key);
                        }
                    }
                }
            } catch (const toml::parse_error&) {
                throw Error{"invalid_config"};
            }
        } else {
            auto parsed = parse_json(raw);
            require(parsed && parsed->kind == K::kObject, "invalid_config");
            data = *parsed;
            auto all = data.at("mcpServers");
            if (all) {
                require(all->kind == K::kObject, "invalid_config");
                if (auto e = all->at(service)) {
                    require(e->kind == K::kObject, "conflict");
                    entry = *e;
                }
            }
        }
    }
    S edit(bool remove, const J& desired, const S& addition) {
        if (codex) {
            if (remove) {
                require(!owned.empty(), "conflict");
                raw.erase(raw.find(owned), owned.size());
                return raw;
            }
            if (!owned.empty())
                return raw.replace(raw.find(owned), owned.size(), addition);
            return raw + (raw.empty() || raw.back() == '\n' ? "" : "\n") + addition;
        }
        if (!data.at("mcpServers"))
            data.object["mcpServers"] = obj();
        auto& servers = data.object["mcpServers"].object;
        if (remove)
            servers.erase(service);
        else
            servers[service] = desired;
        return encode(data);
    }
};
fs::path package(const wchar_t* family) {
    UINT32 count = 0, chars = 0;
    if (GetPackagesByPackageFamily(family, &count, nullptr, &chars, nullptr) !=
            ERROR_INSUFFICIENT_BUFFER ||
        !count)
        return {};
    std::vector<PWSTR> names(count);
    W storage(chars, 0);
    if (GetPackagesByPackageFamily(family, &count, names.data(), &chars, storage.data()) !=
        ERROR_SUCCESS)
        return {};
    for (auto name : names) {
        W path(32768, 0);
        UINT32 size = UINT32(path.size());
        if (GetPackagePathByFullName(name, &size, path.data()) == ERROR_SUCCESS)
            return path.c_str();
    }
    return {};
}
// Ask the packaged CLI to register into an empty staging home. Never let a CLI
// rewrite a live config or copy its unrelated secrets to a staging directory.
void stage(const Config& c, const S& token) {
    if (c.cli.empty())
        return;
    auto dir = c.home / id();
    require(fs::create_directories(dir), "io");
    try {
        W cmd = quote_argument(c.cli.native()) + L" mcp add openmailstudio -- " +
                quote_argument(c.launcher.native()) + L" --mcp " + wide(token);
        W vars;
        std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> all(GetEnvironmentStringsW(),
                                                                         FreeEnvironmentStringsW);
        if (!all)
            throw Error{"system"};
        for (auto p = all.get(); *p; p += wcslen(p) + 1)
            if (_wcsnicmp(p, L"CODEX_HOME=", 11) != 0)
                vars.append(p, wcslen(p) + 1);
        vars += L"CODEX_HOME=" + dir.native();
        vars.push_back(0);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        require(CreateProcessW(c.cli.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                               CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, vars.data(),
                               dir.c_str(), &si, &pi) != 0,
                "launcher");
        Handle proc(pi.hProcess), thread(pi.hThread);
        if (WaitForSingleObject(proc.h, 10000) != WAIT_OBJECT_0) {
            TerminateProcess(proc.h, 1);
            throw Error{"policy"};
        }
        DWORD code = 1;
        require(GetExitCodeProcess(proc.h, &code) && !code, "policy");
        auto t = toml::parse(read(dir / "config.toml"));
        auto item = t["mcp_servers"][service];
        require(item["command"].value_or(S{}) == utf(c.launcher.native()) &&
                    item["args"][0].value_or(S{}) == "--mcp" &&
                    item["args"][1].value_or(S{}) == token,
                "policy");
    } catch (...) {
        std::error_code ec;
        fs::remove_all(dir, ec);
        throw;
    }
    fs::remove_all(dir);
}
} // namespace
S registration(const fs::path& home, const S& key) {
    if (key.size() != 36)
        return {};
    for (auto& client : clients)
        if (read(storage(home, client)) == key)
            return client;
    return {};
}
Config detect(bool store) {
    auto localApp = fs::path(env(L"LOCALAPPDATA"));
    auto app = fs::path(env(L"APPDATA"));
    auto user = fs::path(env(L"USERPROFILE"));
    auto codex = env(L"CODEX_HOME").empty() ? user / L".codex" : fs::path(env(L"CODEX_HOME"));
    auto codexPackage = package(L"OpenAI.Codex_2p2nqsd0c76g0");
    auto cli = codexPackage / L"app/resources/codex.exe";
    if (codexPackage.empty() || !fs::exists(cli))
        cli.clear();
    auto launch =
        store ? localApp / L"Microsoft/WindowsApps/OpenMailStudioMcp.exe" : fs::path(module());
    return {registrationHome(localApp, store),
            codex,
            app / L"Claude",
            launch,
            cli,
            !cli.empty() || fs::exists(codex / L"config.toml"),
            fs::exists(localApp / L"AnthropicClaude/claude.exe") ||
                fs::exists(localApp / L"Programs/Claude/Claude.exe") ||
                fs::exists(app / L"Claude/claude_desktop_config.json"),
            fs::exists(localApp / L"Programs/DeepSeek Harness/DeepSeek Harness.exe")};
}
J Config::update(const S& client, const S& action) {
    require(std::find(std::begin(clients), std::end(clients), client) != std::end(clients));
    bool inspect = action == "inspect", remove = action == "remove", ds = client == "deepseek",
         cod = client == "codex";
    const bool switching = action == "switch";
    require(inspect || remove || action == "add" || (switching && !ds));
    auto record = storage(home, client);
    auto key = read(record);
    require(key.empty() || key.size() == 36, "conflict");
    auto state = [&](S label) { return obj({{"client", str(client)}, {"state", str(label)}}); };
    bool installed = ds ? deepseekInstalled : cod ? codexInstalled : claudeInstalled;
    if (!installed && key.empty())
        return state("missing");
    auto launch = utf(launcher.native());
    auto path = cod ? codex / "config.toml" : claude / "claude_desktop_config.json";
    if (!ds)
        local(utf(path.native()), true);
    S original = ds ? "" : read(path);
    Document doc(original, cod);
    auto token = (key.empty() || switching) ? id() : key;
    auto item = client_entry(launch, token);
    bool found = ds ? !key.empty() : doc.entry.kind != K::kNull;
    fs::path previous;
    S previousKey;
    if (!ds && found && (key.empty() || doc.entry != item)) {
        previous = other_registration(home, client, doc.entry);
        require(!previous.empty(), "conflict");
        previousKey = read(previous);
        require(previousKey.size() == 36 &&
                    doc.entry == client_entry(doc.entry.string_at("command"), previousKey),
                "conflict");
        if (inspect)
            return state("other_build");
        require(switching, "conflict");
    }
    require(!switching || !previous.empty(), "conflict");
    if (remove) {
        if (!key.empty()) {
            if (found && !ds) {
                auto after = doc.edit(true, {}, {});
                require(Document(after, cod).entry.kind == K::kNull, "conflict");
                replace(path, original, after);
            }
            replace(record, key, "");
        }
        return state(installed ? "ready" : "missing");
    }
    if (!found && inspect)
        return state("ready");
    require(fs::exists(launcher), "launcher");
    if (!found || switching) {
        if (cod)
            stage(*this, token);
        S after;
        if (!ds) {
            after = doc.edit(false, item, block(launch, token));
            require(Document(after, cod).entry == item, "conflict");
        }
        replace(record, key, token);
        try {
            if (!ds) {
                replace(path, original, after);
                // Revoke the previous registration only after publishing the new
                // entry. Restore the client file on failure unless it changed.
                try {
                    require(Document(read(path), cod).entry == item, "conflict");
                    if (switching)
                        replace(previous, previousKey, "");
                } catch (...) {
                    if (switching)
                        replace(path, after, original);
                    throw;
                }
            }
        } catch (...) {
            replace(record, token, key);
            throw;
        }
    }
    auto r = state(ds ? "guide" : "restart");
    if (ds && !inspect)
        r.object["guide"] = str(launch);
    return r;
}
J settings(const J& req, bool store, HWND owner) {
    try {
        auto c = detect(store);
        S action = req.string_at("action");
        if (!store && !env(L"OPENMAILSTUDIO_MCP_TEST_HOME").empty())
            c.home = env(L"OPENMAILSTUDIO_MCP_TEST_HOME");
        if (action == "notice" || action == "rememberNotice") {
            // A local display preference, separate from client registration and activity.
            const auto path = c.home / "notice-v1";
            auto value = read(path);
            if (action == "rememberNotice" && value != "1")
                replace(path, value, "1");
            return obj({{"acknowledged", boolean(action == "rememberNotice" || value == "1")}});
        }
        if (action == "history" || action == "cancel" || action == "clear" || action == "details" ||
            action == "openDirectory" || action == "export") {
            History log(c.home);
            auto key = req.string_at("jobId");
            if (action == "history")
                return log.snapshot(std::min<uint64_t>(500, num(req, "offset")), 50, true);
            if (action == "cancel" || action == "clear" || action == "details")
                return log.action(action, key);
            if (action == "openDirectory") {
                auto detail = log.action("details", key);
                auto dir = detail.at("output")
                               ? local(detail.string_at("output"), true).parent_path()
                               : local(detail.string_at("directory"));
                require(fs::is_directory(dir), "not_directory");
                require(INT_PTR(ShellExecuteW(owner, L"open", dir.c_str(), nullptr, nullptr,
                                              SW_SHOWNORMAL)) > 32,
                        "access_denied");
                return obj();
            }
            W file = L"OpenMailStudio-MCP.csv";
            file.resize(32768);
            OPENFILENAMEW dialog{sizeof dialog};
            dialog.hwndOwner = owner;
            dialog.lpstrFilter = L"CSV\0*.csv\0\0";
            dialog.lpstrFile = file.data();
            dialog.nMaxFile = DWORD(file.size());
            dialog.lpstrDefExt = L"csv";
            dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
            if (!GetSaveFileNameW(&dialog))
                return obj();
            auto dest = local(utf(file.c_str()), true);
            require(lower(dest.extension().native()) == L".csv" && !fs::exists(dest),
                    "target_exists");
            auto target = bindDestination(dest.parent_path());
            auto snapshot = log.snapshot();
            S bytes = "\xef\xbb\xbf";
            bytes += "time,client,op,jobId,duration,status,processed,total,saved,duplicates,failed,"
                     "error\r\n";
            for (auto& row : at(snapshot, "rows").array) {
                if (!num(row, "end"))
                    continue;
                bool first = true;
                for (auto k : {"end", "client", "op", "jobId", "duration", "status", "processed",
                               "total", "saved", "duplicates", "failed", "error"}) {
                    if (!first)
                        bytes += ',';
                    first = false;
                    bytes += util::csv_field(at(row, k).text);
                }
                bytes += "\r\n";
            }
            require(target.current(), "destination_changed");
            commit(dest, bytes, [&] { require(target.current(), "destination_changed"); });
            return obj();
        }
        if (action != "inspect") {
            auto name = req.string_at("client");
            bool args = action == "copyArgs" && name == "deepseek";
            auto reply = c.update(name, args ? "inspect" : action);
            if (args && reply.string_at("state") == "guide")
                reply.object["guide"] = str("--mcp\r\n" + read(storage(c.home, name)));
            if (reply.at("guide")) {
                auto command = wide(reply.string_at("guide"));
                reply.object.erase("guide");
                auto bytes = (command.size() + 1) * sizeof(wchar_t);
                require(OpenClipboard(owner) != 0, "busy");
                auto h = GlobalAlloc(GMEM_MOVEABLE, bytes);
                auto dest = h ? GlobalLock(h) : nullptr;
                if (dest) {
                    memcpy(dest, command.c_str(), bytes);
                    GlobalUnlock(h);
                }
                bool ok = dest && EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, h);
                CloseClipboard();
                if (!ok && h)
                    GlobalFree(h);
                require(ok, "busy");
            }
            return reply;
        }
        J rows = array();
        for (auto& name : clients) {
            try {
                rows.array.push_back(c.update(name, "inspect"));
            } catch (const Error& e) {
                rows.array.push_back(obj({{"client", str(name)}, {"state", str(e.code)}}));
            }
        }
        return obj({{"clients", rows}});
    } catch (const Error& e) {
        return failure(e.code);
    } catch (...) {
        return failure("access_denied");
    }
}
} // namespace ost2pst::gui::mcp
