#pragma once
#include "openmailstudio/util/csv_field.h"
#include "openmailstudio/util/output_directory.h"
#include "openmailstudio/util/pending_output.h"
#include "openmailstudio/util/sha256.h"

#include "query.h"
namespace openmailstudio::gui::mcp {
inline W leaf(W name) {
    for (auto& c : name)
        if (c < 32 || W(L"<>:\"/\\|?*").find(c) != W::npos)
            c = '_';
    while (!name.empty() && (name.back() == '.' || name.back() == ' '))
        name.pop_back();
    if (name.size() > 150) {
        auto ext = fs::path(name).extension().native();
        name.resize(120);
        if (IS_HIGH_SURROGATE(name.back()))
            name.pop_back();
        if (ext.size() < 25)
            name += ext;
    }
    if (!component(name))
        name = L"_" + name;
    return component(name) ? name : L"item";
}
inline fs::path directory(const S& value) {
    auto dir = local(value, true);
    std::error_code ec;
    fs::create_directories(ioPath(dir), ec);
    require(!ec && fs::is_directory(ioPath(dir)), "access_denied");
    return local(value);
}
inline util::OutputDirectory bindDestination(const fs::path& path) {
    util::OutputDirectory bound;
    require(bound.open(path.native()), "access_denied");
    return bound;
}
inline fs::path unused(const fs::path& dir, W name) {
    local(utf(dir.native()));
    auto base = fs::path(leaf(name)), out = dir / base;
    for (size_t n = 2; fs::exists(ioPath(out)); ++n) {
        require(n < 100000, "target_exists");
        out = dir / (base.stem().native() + L" (" + std::to_wstring(n) + L")" +
                     base.extension().native());
    }
    return local(utf(out.native()), true);
}
struct Stats {
    uint64_t saved = 0, duplicate = 0, unsupported = 0, readFailed = 0,
             writeFailed = 0, unscannedMessages = 0;
    std::optional<J> scope;
    std::map<S, S> sourceErrors;
    bool stopped = false;
    S outputError, unverifiedOutput;
    std::optional<util::OutputDirectory> destination;
    void checkDestination() const {
        require(!destination || destination->current(), "destination_changed");
    }
    J outputs = array(), errors = array(), incompleteAttachmentSources = array();
    void fail(const S& code, const S& key, bool readingSource = false) {
        if (code == "unsupported")
            ++unsupported;
        else if (readingSource || code == "read_failed" || code == "unreadable_source" ||
                 code == "source_changed")
            ++readFailed;
        else
            ++writeFailed;
        if (errors.array.size() < 100)
            errors.array.push_back(obj({{"item", str(key)}, {"error", str(code)}}));
    }
    void itemError(const S& code, const S& key) {
        if (code == "destination_changed" || (destination && !destination->current()))
            outputError = "destination_changed";
        else if (code == "disk_full")
            outputError = code;
        fail(outputError.empty() ? code : outputError, key);
    }
    void done(const fs::path& file, Job& job, size_t& pathBudget) {
        ++saved;
        auto path = utf(file.native());
        if (outputs.array.size() < 3)
            outputs.array.push_back(str(path));
        // Only retain a contiguous prefix. Accounting never depends on path retention.
        const size_t cost = sizeof(S) + path.size();
        if (job.outputPaths.size() + 1 == saved && cost <= pathBudget) {
            pathBudget -= cost;
            job.outputPaths.push_back(std::move(path));
        }
    }
    J report(Job& j, std::optional<uint64_t> examined = {}) {
        auto completed = examined.value_or(saved + duplicate);
        auto accounted = completed + unsupported + readFailed + writeFailed;
        require(accounted <= j.total, "accounting");
        auto report = obj({{"saved", number(saved)},
                           {"duplicates", number(duplicate)},
                           {"unsupported", number(unsupported)},
                           {"readFailed", number(readFailed)},
                           {"writeFailed", number(writeFailed)},
                           {"remaining", number(j.total - accounted)},
                           {"outputs", outputs},
                           {"failures", errors},
                           {"coverage", str(j.total == completed ? "complete" : "partial")},
                           {"outputsTruncated", boolean(saved > outputs.array.size())}});
        if (j.name == "export_messages" || j.name == "export_attachments") {
            report.object["directory"] = at(j.args, "directory");
            if (outputs.array.size() < j.outputPaths.size())
                report.object["nextOutputOffset"] = number(outputs.array.size());
            if (j.outputPaths.size() < saved)
                report.object["pathsLimited"] = boolean(true);
        }
        if (unscannedMessages)
            report.object["unscannedMessages"] = number(unscannedMessages);
        if (!outputError.empty()) {
            report.object["exportError"] = str(outputError);
            report.object["action"] = at(failure(outputError), "action");
            if (!unverifiedOutput.empty())
                report.object["unverifiedOutput"] = str(unverifiedOutput);
        }
        if (scope) {
            auto& sources = report.object["perSource"] = at(*scope, "perSource");
            for (auto& source : sources.array) {
                auto error = sourceErrors.find(source.string_at("source"));
                if (error != sourceErrors.end())
                    source.object["exportError"] = str(error->second);
            }
            if (report.string_at("coverage") == "complete")
                report.object["coverage"] = at(*scope, "coverage");
        }
        if (stopped || (j.cancel && accounted < j.total))
            report.object["cancelled"] = boolean(true);
        if (!incompleteAttachmentSources.array.empty())
            report.object["incompleteAttachmentSources"] = incompleteAttachmentSources;
        if (stopped || unscannedMessages || !incompleteAttachmentSources.array.empty())
            report.object["coverage"] = str("partial");
        return report;
    }
};
inline Error outputFailure(DWORD code) {
    return Error{code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL ? "disk_full"
                                                                           : "write_failed"};
}
inline void commit(const fs::path& file, const S& bytes, const std::function<void()>& authorize) {
    auto parent = local(utf(file.parent_path().native()));
    auto location = bindDestination(parent);
    require(fs::space(ioPath(parent)).available >= bytes.size(), "disk_full");
    // Never close the staging handle and then rename or delete a file by a
    // drive letter that may now refer to another disk.
    util::PendingOutput out;
    if (!out.open(location.path()))
        throw outputFailure(GetLastError());
    DWORD done = 0;
    if (!WriteFile(out.h, bytes.data(), DWORD(bytes.size()), &done, nullptr))
        throw outputFailure(GetLastError());
    require(done == bytes.size(), "write_failed");
    if (!FlushFileBuffers(out.h))
        throw outputFailure(GetLastError());
    authorize();
    require(location.current(), "destination_changed");
    local(utf(file.native()), true);
    auto dest = fs::path(location.path()) / file.filename();
    if (auto error = out.publish_to(dest.native())) {
        require(location.current(), "destination_changed");
        if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ||
            GetFileAttributesW(dest.c_str()) != INVALID_FILE_ATTRIBUTES)
            throw Error{"target_exists"};
        throw outputFailure(error);
    }
}
inline W month(const J& row) {
    auto ticks = _strtoui64(row.string_at("date").c_str(), nullptr, 10);
    if (!ticks)
        return L"undated";
    FILETIME ft{DWORD(ticks), DWORD(ticks >> 32)};
    SYSTEMTIME utc{}, st{};
    if (!FileTimeToSystemTime(&ft, &utc) || !SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &st))
        return L"undated";
    return std::to_wstring(st.wYear) + (st.wMonth < 10 ? L"-0" : L"-") + std::to_wstring(st.wMonth);
}
struct Exporter : Catalog {
    // Compare freshly computed membership, never reuse a previous scan. Equal
    // immutable receipts can share storage for the lifetime of the session.
    struct GroupOrder {
        bool operator()(const std::shared_ptr<const Job::DuplicateGroups>& a,
                        const std::shared_ptr<const Job::DuplicateGroups>& b) const {
            return *a < *b;
        }
    };
    std::set<std::shared_ptr<const Job::DuplicateGroups>, GroupOrder> groupReceipts;

    struct PendingMail {
        Reader& reader;
        uint64_t token;
        ~PendingMail() {
            if (token)
                try {
                    reader.call("export_abort", obj({{"token", number(token)}}));
                } catch (...) {
                    // Closing the reader also discards unpublished mail.
                }
        }
    };
    size_t pathBudget = 16 * 1024 * 1024;
    std::function<void()> publish;
    void authorizePublish(const Job& job) {
        require(!job.cancel, "cancelled");
        publish();
        // Refreshing access can block while the caller cancels the job.
        require(!job.cancel, "cancelled");
    }
    const Set& selection(const J& args, const Set* internal = nullptr) {
        auto key = args.string_at("resultId");
        require(internal || sets.contains(key), "expired_reference");
        const auto& set = internal ? *internal : *sets.at(key);
        require(set.meta.string_at("coverage") != "partial" || bool_at(args, "allowPartial"),
                "incomplete_selection");
        return set;
    }
    using Groups = std::map<S, std::vector<S>>;
    // Only the failure list exposes references produced by an internal search.
    // Keep those usable for retry without retaining every successfully saved item.
    void retainFailures(const Stats& stats, Links& pending) {
        for (const auto& error : stats.errors.array) {
            auto item = pending.extract(error.string_at("item"));
            if (item)
                refs.insert(std::move(item));
        }
    }
    Groups choose(Job& job, const S& field, Stats& stats, Links& pending) {
        auto& a = job.args;
        Groups groups;
        auto refsKey = field + "s";
        require(int(!!a.at("resultId")) + int(!!a.at(refsKey)) + int(!!a.at("folder")) == 1);
        auto add = [&](const S& key) {
            const auto& v = a.at("folder") ? pending.at(key) : ref(key);
            require(field == "message" ? (v.nid && !v.key) : v.key != 0, "invalid_reference");
            groups[v.source].push_back(key);
            ++job.total;
        };
        if (auto selected = a.at(refsKey)) {
            for (auto& item : selected->array)
                add(item.text);
        } else {
            std::optional<Set> folder;
            if (a.at("folder")) {
                auto f = ref(a.string_at("folder"));
                Job scan("search_messages",
                         obj({{"sources", arr({str(f.source)})},
                              {"folder", at(a, "folder")},
                              {"subfolders", boolean(bool_at(a, "subfolders"))}}));
                // Validate the same snapshot as a public query, without allocating
                // a session result, a pagination cursor or permanent message IDs.
                FrozenRows rows;
                NewSources sources(*this);
                auto meta = collect(scan, rows, pending, sources);
                folder = snapshot(scan, std::move(rows), std::move(meta));
            }
            auto& result = selection(a, folder ? &*folder : nullptr);
            stats.scope = result.meta;
            require(result.kind == "search_" + refsKey, "invalid_selection");
            for (const auto& row : result.rows)
                add(row.required(field));
        }
        return groups;
    }
    // Reopening a later mailbox must not discard the receipts of earlier ones.
    // For message-based attachment export the number of files is unknown until
    // the center has enumerated the selected messages.
    template <class Visit>
    void forSources(Job& job, Stats& stats, const Groups& groups, bool expand, Visit visit) {
        if (expand) {
            stats.unscannedMessages = job.total.load();
            job.total = 0;
        }
        for (const auto& [src, keys] : groups) {
            if (!stats.outputError.empty())
                break;
            if (job.cancel) {
                stats.stopped = true;
                break;
            }
            try {
                Reader reader;
                auto info = open(reader, src);
                visit(reader, info, src, keys);
            } catch (const Error& e) {
                if (e.code == "cancelled") {
                    stats.stopped = true;
                    break;
                }
                if (groups.size() == 1 ||
                    (e.code != "source_changed" && e.code != "local_path_required" &&
                     e.code != "unreadable_source" && e.code != "not_found" &&
                     e.code != "access_denied" && e.code != "unsafe_path" &&
                     e.code != "read_failed" && e.code != "worker_failed"))
                    throw;
                stats.sourceErrors[src] = e.code;
                if (expand) {
                    if (!stats.scope && stats.errors.array.size() < 100)
                        stats.errors.array.push_back(
                            obj({{"source", str(src)}, {"error", str(e.code)}}));
                    continue;
                }
                for (auto& key : keys)
                    stats.fail(e.code, key, true);
                job.progress += keys.size();
            }
        }
    }
    template <class Write>
    static void forItems(Job& job, Stats& stats, const S& src, const std::vector<S>& keys,
                         Write write) {
        for (size_t i = 0; i < keys.size(); ++i) {
            const auto& key = keys[i];
            if (job.cancel || !stats.outputError.empty())
                break;
            try {
                stats.checkDestination();
                write(key);
            } catch (const fs::filesystem_error&) {
                stats.itemError("write_failed", key);
            } catch (const Error& e) {
                if (e.code == "cancelled") {
                    stats.stopped = true;
                    break;
                }
                if (e.code == "reconcile_output") {
                    // Neither saved nor known to have failed. Keep this item in
                    // remaining and out of the list of individually retryable items.
                    stats.outputError = e.code;
                    stats.sourceErrors[src] = e.code;
                    break;
                }
                if (e.code == "worker_failed") {
                    // The reader is gone. Keep prior receipts and skip the dead pipe.
                    stats.sourceErrors[src] = e.code;
                    for (size_t n = i; n < keys.size(); ++n)
                        stats.fail(e.code, keys[n], true);
                    job.progress += keys.size() - i;
                    break;
                }
                stats.itemError(e.code, key);
                if (e.code == "revoked")
                    job.cancel = true;
            }
            ++job.progress;
        }
    }
    J manifest(Job& j) {
        auto& data = selection(j.args);
        require(data.kind == "search_messages" || data.kind == "search_attachments",
                "invalid_selection");
        checkSources(data);
        auto root = directory(j.args.string_at("directory"));
        auto target = bindDestination(root);
        auto file = unused(root, L"OpenMailStudio.csv");
        // Preserve the seven-column manifest and never include the local path.
        // For duplicate basenames use the same zero-based index as search summaries.
        const auto& states = at(data.meta, "perSource").array;
        std::map<W, size_t> occurrences;
        for (const auto& state : states)
            ++occurrences[lower(wide(state.string_at("name")))];
        std::map<S, S, std::less<>> mailboxes;
        for (size_t i = 0; i < states.size(); ++i) {
            auto name = states[i].string_at("name");
            if (occurrences.at(lower(wide(name))) > 1)
                name += " | sourceIndex=" + std::to_string(i);
            mailboxes.emplace(states[i].string_at("source"), util::csv_field(name));
        }
        S bytes = "\xef\xbb\xbfmailbox,subject,sender,date,name,size,state\r\n";
        j.total = 1;
        for (const auto& row : data.rows) {
            if (j.cancel)
                throw Error{"cancelled"};
            if (auto source = row.at("source")) {
                auto mailbox = mailboxes.find(*source);
                require(mailbox != mailboxes.end(), "read_failed");
                bytes += mailbox->second;
            }
            for (auto key :
                 {"subject", data.kind == "search_messages" ? "sender" : "address",
                  "date", "name", "size", "state"}) {
                bytes += ',';
                if (auto f = row.at(key))
                    bytes += util::csv_field(*f);
            }
            bytes += "\r\n";
            require(bytes.size() <= 64 * 1024 * 1024, "result_limit");
        }
        require(target.current(), "destination_changed");
        commit(file, bytes, [&] {
            authorizePublish(j);
            // Unlike individual exports, the CSV has no open reader pinning its inputs.
            checkSources(data);
            require(target.current(), "destination_changed");
            require(!j.cancel, "cancelled");
        });
        j.progress = 1;
        Stats stats;
        stats.scope = data.meta;
        stats.done(file, j, pathBudget);
        return stats.report(j);
    }
    J attachments(Job& j) {
        auto& a = j.args;
        bool compare = j.name == "find_duplicate_attachments",
             dedup = compare || bool_at(a, "deduplicate");
        auto grouping = a.string_at("groupBy");
        require(grouping.empty() || grouping == "month" || grouping == "sender");
        bool messages =
            a.at("messages") || (a.at("resultId") && selection(a).kind == "search_messages");
        require(!messages || (!compare && !a.at("attachments")));
        Stats stats;
        Links pending;
        auto groups = choose(j, messages ? "message" : "attachment", stats, pending);
        fs::path root;
        if (!compare) {
            root = directory(a.string_at("directory"));
            stats.destination = bindDestination(root);
        }
        std::map<S, std::vector<S>> hashes;
        uint64_t examined = 0;
        forSources(
            j, stats, groups, messages,
            [&](Reader& reader, const J&, const S& src, const std::vector<S>& keys) {
                pending.clear();
                std::vector<S> expanded;
                auto scan = reader.scanCenter(j);
                // Scan diagnostics cover the mailbox. They cannot be charged to
                // particular selected messages or counted as failed file writes.
                if (messages && browse::incomplete_center_scan(scan))
                    stats.incompleteAttachmentSources.array.push_back(
                        obj({{"source", str(src)}, {"unreadable", number(num(scan, "bad"))}}));
                std::map<uint64_t, J> rows;
                auto job = at(scan, "job");
                std::set<uint64_t> wanted;
                for (auto& key : keys)
                    wanted.insert(messages ? ref(key).nid : ref(key).key);
                do {
                    for (auto& row : at(scan, "rows").array) {
                        auto k = num(row, "key"), msg = num(row, "messageId");
                        if (messages && !msg) {
                            auto owner = reader.center("locate", obj({{"job", job}, {"key", number(k)}}));
                            msg = num(owner, "nid");
                        }
                        if (!wanted.contains(messages ? msg : k))
                            continue;
                        rows[k] = row;
                        if (messages) {
                            expanded.push_back(link(
                                {src, num(row, "folderId"), msg, k, num(row, "partId")}, &pending));
                        }
                    }
                } while (reader.nextCenterPage(j, scan));
                if (messages) {
                    stats.unscannedMessages -= keys.size();
                    j.total += expanded.size();
                }
                forItems(j, stats, src, messages ? expanded : keys, [&](const S& key) {
                    const auto& hit = messages ? pending.at(key) : ref(key);
                    require(rows.contains(hit.key), "source_changed");
                    auto& row = rows.at(hit.key);
                    require(!hit.part || (num(row, "partId") == hit.part &&
                                          num(row, "messageId") == hit.nid &&
                                          num(row, "folderId") == hit.folder),
                            "source_changed");
                    require(!bool_at(row, "oversize"), "unsupported");
                    require(row.string_at("state") != "unavailable", "read_failed");
                    require(bool_at(row, "supported"), "unsupported");
                    S bytes;
                    for (;;) {
                        auto chunk =
                            reader.center("open_chunk", obj({{"key", number(hit.key)},
                                                             {"job", job},
                                                             {"offset", number(bytes.size())}}));
                        auto total = num(chunk, "total");
                        require(total <= browse::kAttachmentLimit, "unsupported");
                        auto data = hexBytes(chunk.string_at("hex"));
                        bytes += data;
                        if (bytes.size() == total)
                            break;
                        require(!data.empty() && bytes.size() < total, "read_failed");
                    }
                    S digest;
                    if (dedup) {
                        util::Sha256 hash;
                        require(hash.update({reinterpret_cast<const uint8_t*>(bytes.data()),
                                             bytes.size()})
                                    .ok(),
                                "read_failed");
                        digest = util::sha256_hex(hash.digest());
                    }
                    if (compare)
                        ++examined;
                    if (dedup && hashes.contains(digest)) {
                        hashes[digest].push_back(key);
                        ++stats.duplicate;
                    } else {
                        if (!compare) {
                            stats.checkDestination();
                            fs::path dir = root;
                            if (!grouping.empty())
                                dir = directory(
                                    utf((root / (grouping == "month"
                                                     ? month(row)
                                                     : leaf(wide(row.string_at("address")))))
                                            .native()));
                            auto file = unused(dir, wide(row.string_at("name")));
                            commit(file, bytes, [&] {
                                authorizePublish(j);
                                stats.checkDestination();
                            });
                            stats.done(file, j, pathBudget);
                        }
                        if (dedup)
                            hashes[digest].push_back(key);
                    }
                });
                if (messages)
                    retainFailures(stats, pending);
            });
        auto result = stats.report(j, compare ? std::optional{examined} : std::nullopt);
        if (compare) {
            Job::DuplicateGroups membership;
            for (auto& [_, items] : hashes)
                if (items.size() > 1)
                    membership.push_back(std::move(items));
            auto group = std::make_shared<const Job::DuplicateGroups>(std::move(membership));
            j.groupReceipt = *groupReceipts.insert(std::move(group)).first;
            result.object["examined"] = number(examined);
        }
        return result;
    }
    J save(Job& j) {
        auto& a = j.args;
        auto fmt = a.string_at("format");
        require(fmt == "eml" || fmt == "msg", "unsupported");
        Stats stats;
        Links temporary;
        auto groups = choose(j, "message", stats, temporary);
        auto root = directory(a.string_at("directory"));
        stats.destination = bindDestination(root);
        forSources(
            j, stats, groups, false,
            [&](Reader& reader, const J& info, const S& src, const std::vector<S>& items) {
                std::map<uint64_t, J> tree;
                if (a.at("folder")) {
                    for (size_t n = 0; n < num(info, "folders");) {
                        auto result = reader.call(
                            "folders", obj({{"offset", number(n)}, {"count", number(64)}}));
                        auto& rows = at(result, "folders").array;
                        require(!rows.empty(), "read_failed");
                        for (auto& row : rows)
                            tree[num(row, "nid")] = row;
                        n += rows.size();
                    }
                }
                forItems(j, stats, src, items, [&](const S& key) {
                    const auto& m = a.at("folder") ? temporary.at(key) : ref(key);
                    auto dir = root;
                    if (a.at("folder")) {
                        fs::path rel;
                        auto f = m.folder;
                        auto first = ref(a.string_at("folder")).folder;
                        std::set<uint64_t> visited;
                        for (;;) {
                            require(tree.contains(f) && visited.insert(f).second, "invalid_folder");
                            rel = fs::path(leaf(wide(tree[f].string_at("name")))) / rel;
                            if (f == first)
                                break;
                            f = num(tree[f], "parent");
                        }
                        dir = directory(utf((root / rel).native()));
                    }
                    auto mail = reader.call("item", obj({{"nid", number(m.nid)}}));
                    stats.checkDestination();
                    auto path =
                        unused(dir, leaf(wide(mail.string_at("subject"))) + L"." + wide(fmt));
                    auto prepared =
                        reader.call("export_prepare", obj({{"nid", number(m.nid)},
                                                           {"format", str(fmt)},
                                                           {"path", str(utf(path.native()))}}));
                    PendingMail pending{reader, num(prepared, "token")};
                    authorizePublish(j);
                    stats.checkDestination();
                    local(utf(path.native()), true);
                    require(!fs::exists(ioPath(path)), "target_exists");
                    try {
                        reader.commitExport(prepared);
                    } catch (const Error& e) {
                        if (e.code == "reconcile_output")
                            stats.unverifiedOutput = utf(path.native());
                        throw;
                    }
                    pending.token = 0;
                    stats.done(path, j, pathBudget);
                });
            });
        retainFailures(stats, temporary);
        return stats.report(j);
    }
};
} // namespace openmailstudio::gui::mcp
