// Test-only harness. Production paths always come from native pickers.
#include <iostream>

#include "../src/gui/multi_workspace.h"
using namespace openmailstudio::gui;
int wmain(int argc, wchar_t** argv) {
    if (argc != 3 && argc != 4)
        return 1;
    BrowseHost worker;
    ws::MultiWorkspace workspace(worker, argc == 4 ? std::stoull(argv[3])
                                                   : ws::MultiWorkspace::maxIndexBytes);
    workspace.bind(nullptr, argv[1], {std::stoull(argv[2]) << 20, 4});
    std::string line;
    while (std::getline(std::cin, line)) {
        auto j = parse_json(line);
        if (!j)
            return 2;
        auto op = j->string_at("action");
        bool ok = true;
        auto path = [](const std::string& s) {
            return std::filesystem::path(std::u8string(s.begin(), s.end())).wstring();
        };
        try {
            if (op == "add") {
                std::vector<std::wstring> paths;
                for (auto& v : j->at("paths")->array)
                    paths.push_back(path(v.text));
                ok = workspace.add(paths, browse::bool_at(*j, "extend") && workspace.valid(*j));
            } else if (op == "save")
                ok = workspace.extract(*j, path(j->string_at("directory")));
            else if (op == "reset")
                workspace.reset();
            else if (op == "park")
                workspace.park();
            else if (op == "resume")
                workspace.resume();
            else if (op == "resize")
                workspace.bind(nullptr, argv[1], {*j->uint_at("mib") << 20, 2});
            else if (op == "drain" || op == "until_saved") {
                auto end = GetTickCount64() + j->uint_at("ms").value_or(180000);
                while (workspace.running() && GetTickCount64() < end) {
                    workspace.pump();
                    if (op == "until_saved" && workspace.writing() &&
                        workspace.status().at("report")->uint_at("saved").value_or(0))
                        break;
                    SwitchToThread();
                }
            } else if (op == "locate")
                ok = workspace.locate(*j).id != 0;
            else
                ok = workspace.command(*j);
            auto result = workspace.status(j->uint_at("offset").value_or(0));
            result.object["ok"] = browse::boolean(ok);
            std::cout << browse::encode(result) << std::endl;
        } catch (const std::exception& e) {
            std::cerr << e.what() << std::endl;
            return 3;
        }
    }
}
