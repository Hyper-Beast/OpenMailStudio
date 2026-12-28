#pragma once
#include <algorithm>
#include <chrono>

#include "worker.h"
namespace openmailstudio::gui::mcp {
inline uint64_t day(S s, bool next) {
    using namespace std::chrono;
    require(s.size() == 10 && s[4] == '-' && s[7] == '-' &&
            std::count(s.begin(), s.end(), '-') == 2 &&
            s.find_first_not_of("0123456789-") == S::npos);
    year_month_day date{year{atoi(s.c_str())}, month{unsigned(atoi(s.c_str() + 5))},
                        std::chrono::day{unsigned(atoi(s.c_str() + 8))}};
    require(date.ok() && int(date.year()) >= 1601 && int(date.year()) < 9999);
    date = year_month_day{sys_days{date} + days{next ? 1 : 0}};
    SYSTEMTIME st{WORD(int(date.year())), WORD(unsigned(date.month())), 0,
                  WORD(unsigned(date.day()))},
        utc{};
    FILETIME ft{};
    require(TzSpecificLocalTimeToSystemTimeEx(nullptr, &st, &utc) &&
            SystemTimeToFileTime(&utc, &ft));
    return (uint64_t(ft.dwHighDateTime) << 32 | ft.dwLowDateTime) / 10000;
}
inline J project(const J& row, std::initializer_list<const char*> keys) {
    J data = obj();
    for (auto k : keys)
        if (auto v = row.at(k))
            data.object[k] = *v;
    return data;
}
struct Ref {
    S source;
    uint64_t folder = 0, nid = 0, key = 0, part = 0;
};
// Up to 100,000 rows survive for the session. All their fields are scalar.
// Keep keys and values together, with offsets that survive moves of the row.
// Only displayed pages need Json trees. Exports can read fields directly.
class FrozenRow {
    struct Field {
        uint32_t end;
        uint16_t keySize;
        uint8_t kind;
    };
    S data;
    std::vector<Field> fields;
    struct View {
        std::string_view name, text;
        K kind;
    };
    View field(size_t i) const {
        auto start = i ? fields[i - 1].end : 0;
        const auto& f = fields[i];
        auto pair = std::string_view(data).substr(start, f.end - start);
        return {pair.substr(0, f.keySize), pair.substr(f.keySize), K(f.kind)};
    }

  public:
    explicit FrozenRow(const J& row) {
        require(row.kind == K::kObject, "read_failed");
        size_t bytes = 0;
        for (const auto& [name, v] : row.object) {
            require(v.kind != K::kObject && v.kind != K::kArray, "read_failed");
            require(name.size() <= UINT16_MAX, "result_limit");
            bytes += name.size() + v.text.size();
        }
        require(bytes <= kMaxJsonBytes, "result_limit");
        data.reserve(bytes);
        fields.reserve(row.object.size());
        for (const auto& [name, v] : row.object) {
            data += name;
            data += v.text;
            fields.push_back({uint32_t(data.size()), uint16_t(name.size()), uint8_t(v.kind)});
        }
    }
    std::optional<std::string_view> at(std::string_view name) const {
        for (size_t i = 0; i < fields.size(); ++i) {
            auto f = field(i);
            if (f.name == name)
                return f.text;
        }
        return {};
    }
    S required(std::string_view name) const {
        auto text = at(name);
        require(text.has_value(), "read_failed");
        return S(*text);
    }
    J unpack(bool summary) const {
        static constexpr std::string_view visible[] = {
            "message",   "attachment", "date",    "name",     "size",
            "subject",   "sender",     "address", "state",    "issue",
            "truncated", "supported",  "known",   "oversize"};
        auto row = obj();
        for (size_t i = 0; i < fields.size(); ++i) {
            auto [name, text, kind] = field(i);
            if (summary && std::ranges::find(visible, name) == std::end(visible))
                continue;
            J item;
            item.kind = kind;
            item.text = text;
            row.object.emplace_hint(row.object.end(), S(name), std::move(item));
        }
        return row;
    }
};
using FrozenRows = std::vector<FrozenRow>;
struct Set {
    S kind;
    J meta;
    FrozenRows rows;
};
struct Catalog {
    std::map<S, fs::path> files;
    std::map<S, S> snapshots;
    using Links = std::map<S, Ref>;
    Links refs;
    std::map<S, std::shared_ptr<const Set>> sets;
    std::map<S, std::pair<S, size_t>> cursors;
    static constexpr size_t maxIndexed = 100000;
    size_t indexed = 0;
    // The reader needs a source ID immediately, but only IDs exposed to the
    // client should consume a session slot after the operation returns.
    struct NewSources {
        Catalog& owner;
        std::set<S> pending;
        explicit NewSources(Catalog& catalog) : owner(catalog) {}
        NewSources(const NewSources&) = delete;
        ~NewSources() {
            for (const auto& key : pending) {
                owner.stamps.erase(key);
                owner.snapshots.erase(key);
                owner.files.erase(key);
            }
        }
        S add(const fs::path& file) {
            require(owner.files.size() < 10000, "result_limit");
            auto key = id();
            pending.insert(key);
            owner.files.emplace(key, file);
            return key;
        }
        S resolve(const S& arg, const Job& job) {
            if (owner.files.contains(arg)) {
                // Discovery returns references before any content has been read.
                // They still belong to the particular file the user selected.
                if (!owner.snapshots.contains(arg) && owner.stamps.contains(arg))
                    require(owner.stamps.at(arg) == identity(owner.files.at(arg)),
                            "source_changed");
                return arg;
            }
            if (arg.size() == 36 && arg.find(':') == S::npos)
                throw Error{"expired_reference"};
            auto file = local(arg);
            require(mailbox(file) && fs::is_regular_file(ioPath(file)), "unsupported_format");
            job.submitted.checkSource(arg, file);
            auto key = add(file);
            auto it = job.submitted.files.find(arg);
            if (it != job.submitted.files.end() && it->second)
                owner.stamps.emplace(key, *it->second);
            return key;
        }
        void retain(const J& meta) {
            for (const auto& state : at(meta, "perSource").array)
                pending.erase(state.string_at("source"));
        }
    };
    J open(Reader& reader, const S& key, bool recover = false) {
        require(files.contains(key), "expired_reference");
        const auto& path = files.at(key);
        auto name = utf(path.native());
        local(name);
        const auto before = SourceStamp::read(path.native());
        auto args = obj({{"path", str(name)}});
        if (recover)
            args.object["recover"] = boolean(true);
        else
            args.object["workspace"] = boolean(true);
        auto info = reader.call("open", args);
        // The reader holds the file open, but a remounted drive can point the
        // same path at a different file before the snapshot reply arrives.
        const auto pinned = identity(path);
        require(before && *before == pinned, "source_changed");
        if (!snapshots.contains(key) && stamps.contains(key))
            require(stamps.at(key) == pinned, "source_changed");
        require(snapshots.try_emplace(key, reader.snapshot).first->second == reader.snapshot,
                "source_changed");
        stamps.try_emplace(key, pinned);
        return info;
    }
    const Ref& ref(const S& key) const {
        auto it = refs.find(key);
        require(it != refs.end(), "expired_reference");
        return it->second;
    }
    S link(Ref v, Links* pending = nullptr) {
        require(refs.size() + (pending ? pending->size() : 0) < 300000, "result_limit");
        auto key = id();
        (pending ? *pending : refs).emplace(key, std::move(v));
        return key;
    }
    void checkSources(const Set& set) {
        for (const auto& row : at(set.meta, "perSource").array) {
            auto src = row.string_at("source");
            if (row.string_at("status") != "failed" && snapshots.contains(src))
                checkStamp(src);
        }
    }
    static J pageRows(const Set& set, size_t start, size_t size, bool summary, bool limitBytes) {
        J items = array();
        if (!size)
            return items;
        const auto& rows = set.rows;
        // Project only the returned page. The frozen rows stay complete for export and drill-down.
        std::map<S, size_t> sources;
        if (summary) {
            const auto& states = at(set.meta, "perSource").array;
            for (size_t i = 0; i < states.size(); ++i)
                sources.emplace(states[i].string_at("source"), i);
        }
        size_t bytes = 0;
        while (start < rows.size() && items.array.size() < size) {
            const auto& row = rows[start];
            auto item = row.unpack(summary);
            if (summary) {
                if (sources.size() > 1)
                    item.object["sourceIndex"] = number(sources.at(row.required("source")));
                if (item.string_at("issue").empty())
                    item.object.erase("issue");
                if (!bool_at(item, "oversize"))
                    item.object.erase("oversize");
            }
            if (limitBytes && (bytes += encode(item).size()) > 380000) {
                require(!items.array.empty(), "result_limit");
                break;
            }
            items.array.push_back(std::move(item));
            ++start;
        }
        return items;
    }
    J page(const S& key, Job& job) {
        const auto& args = job.args;
        require(sets.contains(key), "expired_reference");
        const auto& set = sets.at(key);
        if (args.at("resultId"))
            checkSources(*set);
        const auto view = args.string_at("view");
        size_t start = 0;
        if (args.at("cursor")) {
            require(view != "count");
            auto c = cursors.find(args.string_at("cursor"));
            require(c != cursors.end() && c->second.first == key, "expired_cursor");
            start = c->second.second;
        }
        const bool search = set->kind == "search_messages" || set->kind == "search_attachments";
        const bool summary = search && view != "detail";
        auto size = view == "count" ? 0 : args.uint_at("pageSize").value_or(summary ? 5 : 20);
        auto items = pageRows(*set, start, size, summary, true);
        const auto count = items.array.size();
        auto result = set->meta;
        result.object["resultId"] = str(key);
        result.object["total"] = number(set->rows.size());
        result.object["rows"] = std::move(items);
        if (size && start + count < set->rows.size()) {
            auto cur = id();
            cursors[cur] = {key, start + count};
            result.object["nextCursor"] = str(cur);
        }
        // Reuse the exact byte-limited range and original cursor even if the
        // mailbox subsequently goes offline. New get_results still checks it.
        job.restorePage = [set, start, count, summary](J& report) {
            report.object.insert(set->meta.object.begin(), set->meta.object.end());
            report.object["rows"] = pageRows(*set, start, count, summary, false);
        };
        return result;
    }
    std::map<S, SourceStamp> stamps;
    static SourceStamp identity(const fs::path& path) {
        local(utf(path.native()));
        auto stamp = SourceStamp::read(path.native());
        require(stamp.has_value(), "source_changed");
        return *stamp;
    }
    void checkStamp(const S& src) {
        auto old = stamps.find(src);
        require(old != stamps.end(), "source_changed");
        auto now = identity(files.at(src));
        require(old->second.file == now.file, "source_changed");
        if (now.change && now == old->second)
            return;
        // A rename back to the original path can also change ChangeTime. Let the
        // interruptible reader verify the full snapshot before reusing the rows.
        Reader verify;
        open(verify, src);
        require(now == identity(files.at(src)), "source_changed");
        old->second = now;
    }
    Set snapshot(Job& j, FrozenRows rows, J meta) {
        meta.object.try_emplace("perSource", array());
        auto& states = meta.object.at("perSource").array;
        std::set<S> stale;
        for (auto& state : states) {
            auto src = state.string_at("source");
            if (state.string_at("status") == "failed" || !snapshots.contains(src))
                continue;
            try {
                checkStamp(src);
            } catch (const Error& e) {
                if (states.size() == 1)
                    throw;
                stale.insert(src);
                state.object["status"] = str("failed");
                state.object["error"] = str(e.code);
                state.object["count"] = number(0);
                meta.object["coverage"] = str("partial");
            }
        }
        if (!stale.empty())
            std::erase_if(
                rows, [&](const FrozenRow& row) { return stale.contains(row.required("source")); });
        if (j.cancel)
            meta.object["coverage"] = str("partial");
        return Set{j.name, std::move(meta), std::move(rows)};
    }
    J freeze(Job& j, FrozenRows rows, J meta) {
        auto data = snapshot(j, std::move(rows), std::move(meta));
        require(sets.size() < 256 && indexed + data.rows.size() <= maxIndexed, "result_limit");
        auto key = id();
        sets.emplace(key, std::make_shared<const Set>(std::move(data)));
        try {
            auto result = page(key, j);
            indexed += sets.at(key)->rows.size();
            return result;
        } catch (...) {
            sets.erase(key);
            throw;
        }
    }
    J message(Job& j) {
        auto& a = j.args;
        auto hit = ref(a.string_at("message"));
        require(hit.nid && !hit.key, "invalid_reference");
        Reader w;
        open(w, hit.source);
        auto item = w.call("item", obj({{"nid", number(hit.nid)}}));
        const auto metadata =
            project(item, {"subject", "sender", "sender_address", "recipients", "cc", "date",
                           "state", "truncated", "html_available", "plain_available"});
        auto fields = a.at("fields");
        if (!fields)
            return metadata;
        auto r = project(metadata, {"state", "truncated"});
        for (auto& field : fields->array) {
            if (field.text == "attachments") {
                auto parts = array();
                for (auto& part : at(item, "attachments").array)
                    parts.array.push_back(
                        project(part, {"name", "size", "size_known", "state", "hidden"}));
                r.object["attachments"] = parts;
            } else if (field.text == "headers" || field.text == "body") {
                bool headers = field.text == "headers";
                size_t start = num(a, "offset"),
                       count = a.uint_at("length").value_or(start ? 4096 : 512);
                require(count >= 2 && count <= 32768 && start <= 16 * 1024 * 1024);
                if (headers || item.string_at("body_state") == "truncated") {
                    try {
                        S bytes;
                        bool more = true;
                        while (bytes.size() < count * 2 && more && !j.cancel) {
                            auto chunk = w.call(
                                "resource",
                                obj({{"nid", number(hit.nid)},
                                     {"property", number(headers ? 0x007d : 0x1000)},
                                     {"offset", number(start * 2 + bytes.size())},
                                     {"count",
                                      number(std::min<size_t>(4096, count * 2 - bytes.size()))}}));
                            require(num(chunk, "property_type") == 0x001f, "unsupported_encoding");
                            auto part = hexBytes(chunk.string_at("hex"));
                            more = bool_at(chunk, "more");
                            require(!part.empty() || !more, "read_failed");
                            bytes += part;
                        }
                        require(bytes.size() % 2 == 0, "read_failed");
                        W text(bytes.size() / 2, 0);
                        memcpy(text.data(), bytes.data(), bytes.size());
                        if (!text.empty() && more && IS_HIGH_SURROGATE(text.back()))
                            text.pop_back();
                        auto next = start + text.size();
                        while (!text.empty() && text.back() == 0)
                            text.pop_back();
                        r.object[field.text] = str(utf(text));
                        r.object[field.text + "State"] = str("ok");
                        if (more)
                            r.object[headers ? "nextHeaderOffset" : "nextOffset"] = number(next);
                        r.object[headers ? "headersTruncated" : "truncated"] = boolean(more);
                        continue;
                    } catch (const Error& e) {
                        if (headers) {
                            r.object["headersState"] =
                                str(e.code == "unsupported_encoding" ? e.code : "unavailable");
                            continue;
                        }
                    }
                }
                auto body = wide(item.string_at("body"));
                require(count >= 2 && count <= 32768 && start <= body.size() &&
                        (start == body.size() || !IS_LOW_SURROGATE(body[start])));
                size_t end = std::min(start + count, body.size());
                if (end && IS_HIGH_SURROGATE(body[end - 1]))
                    --end;
                r.object["body"] = str(utf(body.substr(start, end - start)));
                r.object["bodyState"] = str(item.string_at("body_state"));
                r.object["truncated"] = boolean(end < body.size() || bool_at(item, "truncated") ||
                                                item.string_at("body_state") == "truncated");
                if (end < body.size())
                    r.object["nextOffset"] = number(end);
            } else {
                auto value = metadata.at(field.text);
                if (!value)
                    throw Error{"invalid_arguments"};
                r.object.try_emplace(field.text, *value);
            }
        }
        return r;
    }
    J filter(const J& a, bool parts) {
        J f = obj();
        if (parts) {
            if (a.at("minBytes") && a.at("maxBytes"))
                require(num(a, "minBytes") <= num(a, "maxBytes"));
            f = project(a, {"sender", "subject", "name", "types", "subfolders"});
            if (a.at("minBytes"))
                f.object["low"] = at(a, "minBytes");
            if (a.at("maxBytes"))
                f.object["high"] = at(a, "maxBytes");
        } else {
            f = project(a, {"subject"});
            if (a.at("sender"))
                f.object["from"] = at(a, "sender");
            if (a.at("recipient"))
                f.object["to"] = at(a, "recipient");
        }
        if (a.at("from"))
            f.object[parts ? "from" : "dateMin"] = number(day(a.string_at("from"), false));
        if (a.at("until"))
            f.object[parts ? "to" : "dateEnd"] = number(day(a.string_at("until"), true));
        if (a.at("from") && a.at("until"))
            require(a.string_at("from") <= a.string_at("until"));
        return f;
    }
    J collect(Job& j, FrozenRows& all, Links& pending, NewSources& sources) {
        auto& a = j.args;
        bool parts = j.name == "search_attachments", folders = j.name == "list_folders";
        auto inputs = a.at("sources") ? at(a, "sources") : arr({at(a, "source")});
        require(inputs.array.size() <= 64, "source_limit");
        J states = array(), info = obj();
        bool incomplete = false;
        auto filterArgs = filter(a, parts);
        std::set<W> seen;
        for (auto& file : inputs.array) {
            if (j.cancel) {
                // Keep sourceIndex aligned with the caller's order without opening more mailboxes.
                states.array.push_back(obj({{"status", str("cancelled")}, {"count", number(0)}}));
                continue;
            }
            S key;
            J state = obj();
            size_t before = all.size();
            try {
                key = sources.resolve(file.text, j);
                auto& path = files.at(key);
                require(seen.insert(lower(path.native())).second, "duplicate_source");
                state.object["source"] = str(key);
                state.object["name"] = str(utf(path.filename().native()));
                Reader w;
                info = open(w, key);
                info.object["source"] = str(key);
                info.object["name"] = state.object["name"];
                J tree = array();
                bool partial = false;
                std::map<uint64_t, S> dirs;
                for (size_t n = 0; n < num(info, "folders") && !j.cancel;) {
                    auto f = w.call("folders", obj({{"offset", number(n)}, {"count", number(64)}}));
                    auto& list = at(f, "folders").array;
                    require(!list.empty(), "read_failed");
                    for (auto& row : list) {
                        if (folders)
                            dirs[num(row, "nid")] = link({key, num(row, "nid")}, &pending);
                        tree.array.push_back(row);
                    }
                    n += list.size();
                }
                uint64_t folder = 0;
                if (a.at("folder")) {
                    auto d = ref(a.string_at("folder"));
                    require(d.source == key && !d.nid && d.folder, "invalid_folder");
                    folder = d.folder;
                }
                auto remaining = [&] { return maxIndexed - indexed - all.size(); };
                auto push = [&](J row) {
                    require(remaining() > 0, "result_limit");
                    row.object["source"] = str(key);
                    row.object["mailbox"] = state.object["name"];
                    all.emplace_back(row);
                };
                if (folders) {
                    for (auto& row : tree.array) {
                        auto item = project(row, {"name", "normal", "mail_visible", "state"});
                        item.object["folder"] = str(dirs.at(num(row, "nid")));
                        auto parent = num(row, "parent");
                        if (dirs.contains(parent) && parent != num(row, "nid"))
                            item.object["parent"] = str(dirs.at(parent));
                        push(item);
                    }
                } else if (parts) {
                    if (folder)
                        filterArgs.object["folder"] = number(folder);
                    auto scan = w.scanCenter(j, obj({{"filter", filterArgs}}), before);
                    require(num(scan, "matches") <= remaining(), "result_limit");
                    state.object["unreadable"] = number(num(scan, "bad"));
                    state.object["unknown"] = number(num(scan, "bad"));
                    partial = browse::incomplete_center_scan(scan);
                    do {
                        for (auto& row : at(scan, "rows").array) {
                            auto item = project(row, {"name", "date", "type", "size", "known",
                                                      "supported", "state", "issue",
                                                      "address", "subject", "folder", "oversize"});
                            Ref hit{key, num(row, "folderId"), num(row, "messageId"),
                                    num(row, "key"), num(row, "partId")};
                            if (!hit.nid) {
                                auto m = w.center("locate", obj({{"job", at(scan, "job")},
                                                                 {"key", at(row, "key")}}));
                                hit.nid = num(m, "nid");
                                hit.folder = num(m, "folder");
                            }
                            item.object["attachment"] = str(link(hit, &pending));
                            if (hit.nid)
                                item.object["message"] =
                                    str(link({key, hit.folder, hit.nid}, &pending));
                            push(item);
                        }
                    } while (w.nextCenterPage(j, scan));
                } else if (j.name == "search_messages") {
                    auto addMail = [&](const J& row) {
                        auto item = project(row, {"subject", "sender", "recipients", "attachment",
                                                  "state", "truncated", "date"});
                        item.object["message"] =
                            str(link({key, num(row, "folder"), num(row, "nid")}, &pending));
                        push(item);
                    };
                    if (!a.at("query") && filterArgs.object.empty()) {
                        std::set<uint64_t> chosen{folder};
                        if (folder && bool_at(a, "subfolders")) {
                            bool change = true;
                            while (change) {
                                change = false;
                                for (auto& row : tree.array)
                                    if (chosen.contains(num(row, "parent")))
                                        change |= chosen.insert(num(row, "nid")).second;
                            }
                        }
                        // The folder table already gives the exact size of this scope.
                        // Reject an oversized result before fetching any message pages.
                        auto budget = remaining();
                        for (const auto& row : tree.array) {
                            if (folder && !chosen.contains(num(row, "nid")))
                                continue;
                            auto count = num(row, "normal");
                            require(count <= budget, "result_limit");
                            budget -= count;
                        }
                        for (auto& row : tree.array) {
                            auto which = num(row, "nid");
                            if (folder && !chosen.contains(which))
                                continue;
                            auto count = num(row, "normal");
                            for (size_t n = 0; n < count && !j.cancel;) {
                                auto d = w.call("page", obj({{"nid", number(which)},
                                                             {"offset", number(n)},
                                                             {"count", number(64)},
                                                             {"associated", boolean(false)}}));
                                auto& list = at(d, "items").array;
                                require(!list.empty(), "read_failed");
                                for (auto& item : list)
                                    addMail(item);
                                n += list.size();
                                j.progress = all.size();
                            }
                        }
                    } else {
                        J args = obj({{"nid", number(folder)},
                                      {"query", str(a.string_at("query"))},
                                      {"include_body", boolean(bool_at(a, "includeBody"))},
                                      {"criteria", filterArgs}});
                        if (folder)
                            args.object["subfolders"] = boolean(bool_at(a, "subfolders"));
                        auto d = w.call("search", args);
                        while (!bool_at(d, "finished") && !j.cancel) {
                            j.progress = before + num(d, "scanned");
                            d = w.call("search_step", obj({{"token", at(d, "token")}}));
                        }
                        state.object["unknown"] = number(num(d, "incomplete"));
                        partial = num(d, "incomplete") != 0;
                        if (!j.cancel)
                            require(num(d, "matches") <= remaining(), "result_limit");
                        for (size_t n = 0; n < num(d, "matches") && !j.cancel;) {
                            auto out = w.call("search_page", obj({{"offset", number(n)},
                                                                  {"count", number(64)},
                                                                  {"token", at(d, "token")}}));
                            auto& list = at(out, "items").array;
                            require(!list.empty(), "read_failed");
                            for (auto& row : list)
                                addMail(row);
                            n += list.size();
                        }
                    }
                }
                incomplete |= partial;
                state.object["status"] = str(j.cancel  ? "cancelled"
                                             : partial ? "partial"
                                                       : "complete");
            } catch (const Error& e) {
                if (inputs.array.size() == 1 || e.code == "result_limit" ||
                    e.code == "invalid_arguments")
                    throw;
                incomplete = true;
                if (e.code != "cancelled")
                    all.erase(all.begin() + before, all.end());
                state.object["error"] = str(e.code);
                state.object["status"] = str(e.code == "cancelled" ? "cancelled" : "failed");
            }
            state.object["count"] = number(all.size() - before);
            states.array.push_back(state);
        }
        auto meta = obj({{"perSource", states},
                         {"coverage", str(incomplete || j.cancel ? "partial" : "complete")}});
        if (j.name == "get_mailbox_info") {
            info.object.insert(meta.object.begin(), meta.object.end());
            return info;
        }
        return meta;
    }
    J query(Job& j) {
        if (j.name == "get_results")
            return page(j.args.string_at("resultId"), j);
        if (j.name == "get_message")
            return message(j);
        // References become visible only when the search produces a reusable result.
        Links pending;
        FrozenRows rows;
        NewSources sources(*this);
        auto meta = collect(j, rows, pending, sources);
        if (j.name == "get_mailbox_info") {
            sources.retain(meta);
            return meta;
        }
        auto result = freeze(j, std::move(rows), std::move(meta));
        std::set<S> failed;
        for (const auto& state : at(result, "perSource").array)
            if (state.string_at("status") == "failed")
                failed.insert(state.string_at("source"));
        if (!failed.empty())
            std::erase_if(pending,
                          [&](const auto& item) { return failed.contains(item.second.source); });
        refs.merge(pending);
        sources.retain(result);
        return result;
    }
};
} // namespace openmailstudio::gui::mcp
