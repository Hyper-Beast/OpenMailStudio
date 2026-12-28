#include "mcp/common.h"
#include "mcp/export.h"
#include "workspace_roles.h"
int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring_view(argv[1]) == L"--test-frozen-pages") {
        using namespace openmailstudio::gui::mcp;
        using openmailstudio::gui::browse::boolean;
        auto meta =
            obj({{"perSource", arr({obj({{"source", str("a")}}), obj({{"source", str("b")}})})}});
        auto text = S("A\0B", 3) + utf(L"中文") + "\"\r\n";
        auto row = obj({{"source", str("b")},
                        {"mailbox", str("hidden")},
                        {"subject", str(text)},
                        {"attachment", boolean(false)},
                        {"size", number(9007199254740993ULL)},
                        {"issue", str("")},
                        {"oversize", boolean(false)},
                        {"date", J{}}});
        Set result{"search_messages", meta, {}};
        result.rows.emplace_back(row);
        auto large = obj({{"source", str("a")}, {"subject", str(S(100000, '"'))}});
        result.rows.emplace_back(large);
        result.rows.emplace_back(large);
        if (result.rows.front().at("subject") != text || result.rows.front().at("missing") ||
            result.rows.front().at("issue") != "" ||
            Catalog::pageRows(result, 0, 3, false, true) != arr({row, large}))
            return 1;
        auto summary = row;
        for (auto name : {"mailbox", "source", "issue", "oversize"})
            summary.object.erase(name);
        summary.object["sourceIndex"] = number(1);
        if (Catalog::pageRows(result, 0, 1, true, true) != arr({summary}) ||
            Catalog::pageRows(result, 2, 1, false, false) != arr({large}))
            return 2;
        return 0;
    }
    if (argc == 4 && std::wstring_view(argv[1]) == L"--test-export-references") {
        using namespace openmailstudio::gui::mcp;
        Exporter exporter;
        auto path = str(utf(argv[2])), dir = str(utf(argv[3]));
        Job folders("list_folders", obj({{"source", path}}));
        auto listing = exporter.query(folders);
        auto& rows = at(listing, "rows").array;
        auto it =
            std::find_if(rows.begin(), rows.end(), [](auto& r) { return num(r, "normal") > 0; });
        if (it == rows.end())
            return 1;
        Job query("search_messages", obj({{"sources", arr({path})}}));
        auto hit = exporter.query(query);
        auto before = exporter.refs.size(), cursors = exporter.cursors.size();
        // Only a failed item is exposed for a follow-up request.
        bool fail = true;
        exporter.publish = [&]() {
            if (fail) {
                fail = false;
                throw Error{"write_failed"};
            }
        };
        Job attachments("export_attachments",
                        obj({{"directory", dir},
                             {"deduplicate", openmailstudio::gui::browse::boolean(true)},
                             {"resultId", at(hit, "resultId")}}));
        auto result = exporter.attachments(attachments);
        if (num(result, "saved") != 10 || num(result, "duplicates") != 139 ||
            num(result, "writeFailed") != 1 || at(result, "failures").array.size() != 1)
            return 2;
        if (exporter.refs.size() != before + 1)
            return 5;
        auto key = at(result, "failures").array.front().string_at("item");
        if (!exporter.ref(key).key)
            return 3;
        // A folder export runs an internal search, with no user-visible result or cursor.
        auto expected = num(*it, "normal");
        exporter.indexed = Catalog::maxIndexed - expected;
        auto count = exporter.sets.size();
        for (int pass = 0; pass < 2; ++pass) {
            Job save(
                "export_messages",
                obj({{"folder", at(*it, "folder")}, {"format", str("eml")}, {"directory", dir}}));
            auto written = exporter.save(save);
            if (num(written, "saved") != expected ||
                exporter.indexed != Catalog::maxIndexed - expected ||
                exporter.refs.size() != before + 1 || exporter.sets.size() != count ||
                exporter.cursors.size() != cursors)
                return 4;
        }
        return 0;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--test-result-limit") {
        using namespace openmailstudio::gui::mcp;
        Catalog catalog;
        catalog.indexed = 99900;
        Job job("search_messages", obj({{"sources", arr({str(utf(argv[2]))})}}));
        try {
            catalog.query(job);
        } catch (const Error& e) {
            if (e.code != "result_limit" || !catalog.refs.empty() || !catalog.sets.empty() ||
                !catalog.files.empty() || !catalog.snapshots.empty() || !catalog.stamps.empty() ||
                catalog.indexed != 99900 || job.progress)
                return 1;
            // The entire fixture must still fit when exactly 150 rows remain.
            catalog.indexed = 99850;
            Job retry("search_messages", job.args);
            const auto result = catalog.query(retry);
            return num(result, "total") == 150 && catalog.indexed == 100000 &&
                           catalog.refs.size() == 150
                       ? 0
                       : 1;
        }
        return 1;
    }
    if (argc == 3 && (std::wstring_view(argv[1]) == L"--test-cancel-publish" ||
                      std::wstring_view(argv[1]) == L"--test-stale-publish" ||
                      std::wstring_view(argv[1]) == L"--test-exit-publish" ||
                      std::wstring_view(argv[1]) == L"--test-target-publish")) {
        using namespace openmailstudio::gui::mcp;
        const bool cancel = std::wstring_view(argv[1]) == L"--test-cancel-publish";
        const bool collision = std::wstring_view(argv[1]) == L"--test-target-publish";
        Handle occupied;
        Exporter exporter;
        exporter.files["input"] = module();
        exporter.snapshots["input"] = "frozen";
        exporter.stamps["input"] = Catalog::identity(exporter.files.at("input"));
        auto state = obj({{"source", str("input")}, {"status", str("complete")}});
        auto meta = obj({{"perSource", arr({state})}, {"coverage", str("complete")}});
        exporter.sets.emplace(
            "rows", std::make_shared<const Set>(Set{"search_messages", meta, {FrozenRow(obj())}}));
        Job job("export_manifest",
                obj({{"resultId", str("rows")}, {"directory", str(utf(argv[2]))}}));
        // Change state while the flushed CSV is still private.
        exporter.publish = [&]() {
            if (std::wstring_view(argv[1]) == L"--test-exit-publish")
                ExitProcess(73);
            if (collision) {
                auto target = fs::path(argv[2]) / L"OpenMailStudio.csv";
                occupied.reset(CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                           FILE_ATTRIBUTE_NORMAL, nullptr));
                DWORD done = 0;
                require(occupied.valid() && WriteFile(occupied.h, "held", 4, &done, nullptr) &&
                            done == 4,
                        "fixture_failed");
            } else if (cancel)
                job.cancel = true;
            else
                exporter.stamps.clear();
        };
        try {
            exporter.manifest(job);
        } catch (const Error& e) {
            if (job.progress || !job.outputPaths.empty())
                return 1;
            if (!collision)
                return e.code == (cancel ? "cancelled" : "source_changed") ? 0 : 1;
            if (e.code != "target_exists")
                return 1;
            // The second request must succeed while the first name is still locked.
            exporter.publish = []() {};
            Job retry("export_manifest", job.args);
            return num(exporter.manifest(retry), "saved") == 1 ? 0 : 1;
        }
        return 1;
    }
    if (argc == 2 && std::wstring_view(argv[1]) == L"--browse-worker" &&
        openmailstudio::gui::ws::private_browse_pipe())
        return openmailstudio::cli::run_browse_worker();
    return 5;
}
