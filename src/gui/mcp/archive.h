#pragma once
#include "../archive_receipts.h"
#include "../process_host.h"
#include "export.h"
namespace openmailstudio::gui::mcp {
struct Archive : Exporter {
    J worker(Job& j, const J& request, const J* preview = nullptr, const J* paths = nullptr) {
        Child child(L"--archive-worker");
        auto cmd = encode(request);
        require(cmd.size() < browse::kCommandBytes, "invalid_arguments");
        child.write(cmd);
        bool interrupted = false;
        std::jthread stop([&](std::stop_token token) {
            while (!token.stop_requested() &&
                   WaitForSingleObject(child.proc.h, 40) == WAIT_TIMEOUT) {
                if (j.cancel) {
                    DWORD n;
                    WriteFile(child.send.h, "!", 1, &n, nullptr);
                    if (WaitForSingleObject(child.proc.h, archiveCancelGraceMs) == WAIT_TIMEOUT)
                        interrupted = TerminateJobObject(child.group.h, ERROR_CANCELLED) != FALSE;
                    return;
                }
            }
        });
        J last;
        ArchiveReceipts receipts;
        for (;;) {
            auto line = child.line();
            if (line.empty())
                break;
            auto row = parse_json(line);
            require(row && num(*row, "schema") == 1 && !last.at("exit"), "report_mismatch");
            if (row->string_at("event") == "result")
                last = *row;
            else {
                require(row->string_at("event") == "progress", "report_mismatch");
                if (preview)
                    require(receipts.observe(*row, *preview), "report_mismatch");
                j.progress = num(*row, "completed");
            }
        }
        stop.request_stop();
        stop.join();
        auto code = child.finish();
        if ((interrupted || (code != 0 && code != 3)) && last.kind == K::kNull &&
            receipts.rows.array.empty()) {
            // No receipt proves that a committing worker left the directory
            // untouched. Never turn this into a successful retry on reconnect.
            throw Error{preview ? "reconcile_output" : interrupted ? "cancelled" : "worker_failed"};
        }
        const bool lost = preview && last.kind == K::kNull && code != 0 && code != 3 &&
                          !receipts.rows.array.empty();
        if (lost) {
            last = receipts.interrupted(*preview);
            last.object["archiveError"] = str("worker_failed");
        } else {
            require(last.uint_at("exit") == code, "report_mismatch");
        }
        if (preview && (code == 0 || code == 3 || num(last, "completed"))) {
            require(paths && paths->array.size() == at(*preview, "volumes").array.size() &&
                        receipts.verify(*preview, last,
                                        [&](size_t i) { return wide(paths->array[i].text); }),
                    "report_mismatch");
        }
        if (lost)
            return last;
        if (code != 0 && code != 3) {
            auto error = last.string_at("error");
            static const std::set<S> safe = {"profile",        "empty",           "archive.limit",
                                             "search.pending", "catalog.changed", "plan.changed",
                                             "output.exists",  "space",           "output.filename",
                                             "report",         "folder",          "range"};
            S reason = code == 4              ? "cancelled"
                       : safe.contains(error) ? error
                                              : "archive_failed";
            if (request.string_at("action") != "execute" || !num(last, "completed"))
                throw Error{reason};
            // A later failure does not roll back previously committed volumes.
            last.object["archiveError"] = str(reason);
        }
        return last;
    }
    J archive(Job& j) {
        auto& a = j.args;
        bool convert = j.name == "convert_ost_to_pst", merge = j.name == "merge_pst",
             split = j.name == "split_pst";
        auto input = merge ? at(a, "sources") : arr({at(a, "source")});
        require(input.array.size() <= 64 && (!merge || input.array.size() >= 2));
        auto paths = array();
        std::vector<std::unique_ptr<Handle>> locks;
        NewSources inputs(*this);
        S first;
        for (auto& arg : input.array) {
            auto key = inputs.resolve(arg.text, j);
            if (first.empty())
                first = key;
            auto path = local(utf(files.at(key).native()));
            require(lower(path.extension().native()) == (convert ? L".ost" : L".pst"),
                    "unsupported_format");
            auto guard = std::make_unique<Handle>(
                CreateFileW(ioPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            require(guard->valid(), "access_denied");
            locks.push_back(std::move(guard));
            if (snapshots.contains(key) && j.name != "repair_pst") {
                Reader verify;
                open(verify, key);
            }
            paths.array.push_back(str(utf(path.native())));
        }
        if (j.name == "check_pst") {
            Reader w;
            open(w, first);
            auto data = w.call("check_pst");
            data.object["scope"] = str("PST structural consistency only");
            return data;
        }
        auto dest = local(a.string_at("output"), true);
        require(lower(dest.extension().native()) == L".pst", "invalid_target");
        require(!fs::exists(ioPath(dest)) || bool_at(a, "resume"), "target_exists");
        auto parent = local(utf(dest.parent_path().native()));
        require(fs::is_directory(ioPath(parent)), "invalid_target");
        auto target = bindDestination(parent);
        require(fs::space(ioPath(parent)).available >= 65536, "disk_full");
        for (auto suffix : {L".work", L".report.json", L".items.jsonl"})
            local(utf(dest.native() + suffix), true);
        if (j.name == "repair_pst") {
            Reader w;
            auto info = open(w, first, true);
            auto recovery = at(info, "recovery");
            require(num(recovery, "confirmed") > 0, "empty");
            require(target.current(), "destination_changed");
            auto pre = w.call("export_prepare", obj({{"nid", number(0)},
                                                     {"format", str("pst")},
                                                     {"path", str(utf(dest.native()))}}));
            authorizePublish(j);
            require(target.current(), "destination_changed");
            local(utf(dest.native()), true);
            w.commitExport(pre);
            std::error_code ec;
            require(target.current() && fs::is_regular_file(ioPath(dest), ec), "reconcile_output");
            return obj(
                {{"recovery", recovery},
                 {"saved", at(recovery, "confirmed")},
                 {"outputs", arr({str(utf(dest.native()))})},
                 {"coverage", str(num(recovery, "unreadable") ? "partial" : "confirmed_only")}});
        }
        bool filtered =
            a.at("query") || a.at("folder") || a.at("sender") || a.at("from") || a.at("until");
        if (convert && !filtered) {
            require(!a.at("includeBody") && !a.at("subfolders") && !a.at("confirmedOnly"));
            ProcessHost host;
            authorizePublish(j);
            require(target.current(), "destination_changed");
            host.start(nullptr, 1, module(), files[first].native(), dest.native(),
                       bool_at(a, "resume"));
            Snapshot s;
            for (;;) {
                s = host.snapshot();
                j.progress = s.session.counts.terminal;
                if (s.finished)
                    break;
                if (j.cancel)
                    host.stop();
                Sleep(40);
            }
            require(!s.destination_changed && target.current(), "destination_changed");
            if (s.verdict == Verdict::kStopped)
                throw Error{"cancelled"};
            require((s.verdict == Verdict::kComplete || s.verdict == Verdict::kIncomplete) &&
                        s.session.result,
                    "report_mismatch");
            auto& doc = s.session.result->document;
            auto data = project(doc, {"terminal", "converted_normal", "converted_fai",
                                      "skipped_corrupt", "skipped_unsupported", "failed",
                                      "unknown_source_populations", "internal_verification"});
            data.object["outputs"] = arr({str(utf(dest.native()))});
            data.object["saved"] = number(num(doc, "converted_normal") + num(doc, "converted_fai"));
            data.object["coverage"] = str(s.verdict == Verdict::kComplete ? "complete" : "partial");
            return data;
        }
        auto options = project(a, {"query", "sender", "from", "until", "bytes", "combine"});
        auto mode = convert ? "select" : merge ? "merge" : a.string_at("mode");
        if (split) {
            require(mode == "year" || mode == "month" || mode == "folder" || mode == "size" ||
                    mode == "range");
            require((mode == "size") == bool(a.at("bytes")) &&
                    (mode == "range") == bool(a.at("from")) &&
                    (mode == "range") == bool(a.at("until")));
        }
        options.object["mode"] = str(mode);
        options.object["dedup"] = boolean(bool_at(a, "deduplicate"));
        J req = obj({{"paths", paths},
                     {"options", options},
                     {"output", str(utf(dest.native()))},
                     {"action", str("preview")},
                     {"resume", boolean(bool_at(a, "resume"))}});
        if (convert) {
            auto folders = array();
            if (a.at("folder")) {
                auto& f = ref(a.string_at("folder"));
                require(f.source == first && f.folder && !f.nid, "invalid_folder");
                folders.array.push_back(number(f.folder));
            }
            auto list = req;
            list.object["action"] = str("folders");
            auto info = worker(j, list);
            auto& sources = at(info, "sources").array;
            require(sources.size() == 1, "report_mismatch");
            options.object["snapshot"] = at(sources.front(), "hash");
            options.object["all"] = boolean(folders.array.empty());
            options.object["folders"] = folders;
            options.object["complete"] = boolean(true);
            options.object["children"] = boolean(bool_at(a, "subfolders"));
            options.object["body"] = boolean(bool_at(a, "includeBody"));
            req.object["options"] = options;
        }
        require(target.current(), "destination_changed");
        auto pre = worker(j, req);
        require(target.current() && pre.string_at("destinationId") == target.id(),
                "destination_changed");
        require(!num(pre, "uncertain") || bool_at(a, "confirmedOnly"), "search.pending");
        auto& volumes = at(pre, "volumes").array;
        require(!volumes.empty() && !pre.string_at("digest").empty(), "empty");
        J outputs = array();
        for (auto& v : volumes) {
            auto name = wide(v.string_at("name"));
            require(component(name) && lower(fs::path(name).extension().native()) == L".pst",
                    "invalid_target");
            auto path = local(utf((parent / name).native()), true);
            require(!fs::exists(ioPath(path)) || bool_at(a, "resume"), "target_exists");
            for (auto suffix : {L".work", L".report.json", L".items.jsonl"})
                local(utf(path.native() + suffix), true);
            outputs.array.push_back(str(utf(path.native())));
        }
        authorizePublish(j);
        require(target.current(), "destination_changed");
        req.object["action"] = str("execute");
        req.object["destinationId"] = at(pre, "destinationId");
        req.object["digest"] = at(pre, "digest");
        req.object["confirmedOnly"] = boolean(bool_at(a, "confirmedOnly"));
        auto done = worker(j, req, &pre, &outputs);
        auto result = volumeReport(pre, done, std::move(outputs));
        j.progress = num(result, "completed");
        return result;
    }
    static J volumeReport(const J& pre, const J& done, J outputs) {
        const auto& volumes = at(pre, "volumes").array;
        auto& results = at(done, "results").array;
        auto published = num(done, "published");
        auto exitCode = num(done, "exit");
        bool interrupted = exitCode != 0 && exitCode != 3;
        uint64_t saved = 0;
        for (const auto& row : results)
            saved += num(row, "written");
        auto result = project(done, {"volumes", "outcomes", "selected", "excluded", "duplicates",
                                     "unreadable", "uncertain", "reasons", "completed"});
        if (interrupted) {
            result.object["archiveError"] = at(done, "archiveError");
            result.object["remainingVolumes"] = number(volumes.size() - results.size());
            if (published > results.size())
                result.object["unverifiedVolumes"] = number(published - results.size());
            if (exitCode == 4)
                result.object["cancelled"] = boolean(true);
            outputs.array.resize(results.size());
        }
        result.object["outputs"] = std::move(outputs);
        result.object["saved"] = number(saved);
        result.object["coverage"] =
            str(exitCode || num(done, "uncertain") ? "partial" : "complete");
        return result;
    }
};
} // namespace openmailstudio::gui::mcp
