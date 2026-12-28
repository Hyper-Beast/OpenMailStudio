#include "multi_workspace.h"

#include <algorithm>
#include <utility>

namespace ost2pst::gui::ws {
using namespace browse;
namespace {
std::string pathText(const std::filesystem::path& path) {
    auto s = path.u8string();
    return {s.begin(), s.end()};
}
uint64_t idOf(const Json& j, const char* key = "source") {
    return WorkspaceResults::decimal(j.string_at(key));
}
uint64_t value(const Json& j, const char* key) {
    return j.uint_at(key).value_or(0);
}
bool mailboxPath(const std::wstring& path) {
    auto ext = std::filesystem::path(path).extension();
    return !_wcsicmp(ext.c_str(), L".ost") || !_wcsicmp(ext.c_str(), L".pst");
}
} // namespace
void MultiWorkspace::bind(HWND owner, const std::wstring& program, ViewerResources limit) {
    window = owner;
    worker = program;
    resize(limit);
}
void MultiWorkspace::resize(ViewerResources limit) {
    resources = limit;
    // An in-flight lease keeps its old ceiling. A new worker only starts after
    // stop() has joined the old process and released its entire lease.
    if (!running())
        host.memory_limit(resources.memory);
}
const MultiWorkspace::Source* MultiWorkspace::get(uint64_t id) const {
    auto i = sources.find(id);
    return i == sources.end() ? nullptr : &i->second;
}
void MultiWorkspace::attach(const std::wstring& path, uint64_t gen, const std::string& digest) {
    for (auto& [id, s] : sources)
        if (!_wcsicmp(s.path.c_str(), path.c_str())) {
            foreground = id;
            if (!digest.empty() && s.ref.snapshot != digest)
                invalidate(id, "browse.source_changed");
            return;
        }
    auto ref = catalog.registerReader(path, gen, digest);
    foreground = ref.id;
    auto& added = sources.emplace(ref.id, Source{path, ref}).first->second;
    added.fileStamp = SourceStamp::metadata(path, true);
}
bool MultiWorkspace::add(const std::vector<std::wstring>& paths, bool extend) {
    if (running() || paths.empty() || paths.size() + sources.size() > 128 ||
        !std::all_of(paths.begin(), paths.end(), mailboxPath))
        return false;
    extend = extend && !scope.empty() && scope.size() == sources.size() &&
             sources.size() + paths.size() <= queryLimit;
    mode = extend ? Mode::query : Mode::probe;
    if (extend) {
        for (auto& [id, s] : sources) {
            if (s.state != "complete" && s.state != "partial")
                continue;
            if (s.reusable())
                continue;
            clearHits(id);
            s.state = "queued";
            queue.push_back(id);
        }
    }
    for (auto& path : paths) {
        auto size = sources.size();
        attach(path, 0, {});
        if (sources.size() == size)
            continue;
        auto id = foreground;
        if (extend)
            scope.insert(id);
        sources.at(id).state = "queued";
        queue.push_back(id);
    }
    beginJob();
    next();
    return true;
}
void MultiWorkspace::beginJob() {
    ++job;
    ++revision;
    // Indexes and selections can survive a rescan. Export receipts belong
    // exclusively to their original job, even on sources that were not rescanned.
    for (auto& [_, source] : sources)
        source.report = object();
}
void MultiWorkspace::stop() {
    if (!current)
        return;
    host.stop();
    host.snapshot();
    host.budget.release_source(current);
    inBatch = stopping = false;
    current = expected = token = generation = offset = through = centerRevision = workerScratch =
        selectedKey = 0;
    folders.clear();
}
void MultiWorkspace::releaseVolume() {
    volume.reset();
    directory = {};
}
void MultiWorkspace::reset() {
    stop();
    queue.clear();
    releaseVolume();
    for (auto& [id, _] : sources)
        catalog.close(id);
    sources.clear();
    scope.clear();
    restrictions.clear();
    results.clear();
    foreground = 0;
    search = {};
    filter = {};
    predicate.clear();
    attachments = false;
    ++job;
    ++revision;
}
// The foreground reader borrows the single worker. Restart only the unfinished
// source on return, without discarding results from completed mailboxes.
void MultiWorkspace::park() {
    if (!current || exporting())
        return;
    auto id = current;
    stop();
    clearHits(id);
    sources.at(id).state = "queued";
    queue.push_front(id);
}
void MultiWorkspace::resume() {
    if (!current && !queue.empty())
        next();
}
void MultiWorkspace::clearHits(uint64_t id) {
    results.erase(id);
    auto& s = sources.at(id);
    s.matches = s.scanned = s.unknown = 0;
    s.counts = object();
    // Invalidating a source during export removes stale hits, but its outstanding
    // selections and any acknowledged writes still belong to the current batch.
    if (!exporting())
        s.report = object();
    ++revision;
}
void MultiWorkspace::invalidate(uint64_t id, std::string error) {
    if (!get(id))
        return;
    clearHits(id);
    auto& s = sources.at(id);
    std::erase(queue, id);
    s.state = error == "browse.source_changed" ? "invalid" : "error";
    s.error = std::move(error);
}
void MultiWorkspace::cancel(uint64_t id, bool close) {
    if (!get(id))
        return;
    auto& s = sources.at(id);
    bool active = current == id;
    if (active && inBatch) {
        stopping = true;
        return;
    }
    if (active)
        stop();
    std::erase(queue, id);
    if (close || mode != Mode::save)
        clearHits(id);
    if (close) {
        catalog.close(id);
        scope.erase(id);
        restrictions.erase(id);
        sources.erase(id);
        if (foreground == id)
            foreground = sources.empty() ? 0 : sources.begin()->first;
        if (sources.empty())
            results.clear();
    } else {
        s.state = "canceled";
        s.error.clear();
    }
    if (active)
        next();
}
bool MultiWorkspace::valid(const Json& j) const {
    return idOf(j, "job") == job && idOf(j, "revision") == revision;
}
WorkspaceResults::Hit MultiWorkspace::locate(const Json& j) const {
    if (!valid(j))
        return {};
    auto hit = results.find(idOf(j, "ref"));
    if (hit.src != idOf(j) || !get(hit.src) || !results.visible(hit.src))
        return {};
    return hit;
}
bool MultiWorkspace::command(const Json& j) {
    auto op = j.string_at("action");
    auto id = idOf(j);
    if (op == "list")
        return true;
    if (op == "close" || op == "cancel") {
        if (!get(id) || idOf(j, "job") != job || (op == "close" && exporting()))
            return false;
        if (op == "cancel" && current != id && sources.at(id).state != "queued")
            return true;
        cancel(id, op == "close");
        return true;
    }
    if (op == "stop") {
        if (idOf(j, "job") != job)
            return false;
        while (!queue.empty())
            cancel(queue.back(), false);
        if (current)
            cancel(current, false);
        return true;
    }
    if (op == "clear_search") {
        if (idOf(j, "job") != job || exporting())
            return false;
        if (mode == Mode::query) {
            stop();
            queue.clear();
        }
        for (auto source : scope) {
            auto& s = sources.at(source);
            s.matches = s.scanned = s.unknown = 0;
            s.counts = object();
            if (s.state != "invalid" && s.state != "error") {
                s.state = "suspended";
                s.error.clear();
            }
        }
        scope.clear();
        restrictions.clear();
        results.clear();
        search = {};
        filter = {};
        predicate.clear();
        attachments = false;
        mode = Mode::probe;
        beginJob();
        return true;
    }
    if (op == "query" || op == "visibility") {
        auto list = j.at("scope");
        if (idOf(j, "job") != job || exporting() || !list || list->kind != Json::Kind::kArray ||
            list->array.size() > sources.size() ||
            (op == "query" && list->array.size() > queryLimit))
            return false;
        std::set<uint64_t> ids;
        for (auto& item : list->array) {
            auto source = WorkspaceResults::decimal(item.text);
            if (item.kind != Json::Kind::kString || !get(source) || !ids.insert(source).second)
                return false;
        }
        if (op == "visibility") {
            if (scope.empty())
                return false;
            auto hidden = scope;
            for (auto source : ids)
                hidden.erase(source);
            results.hide(std::move(hidden));
            ++revision;
            return true;
        }
        if (ids.empty())
            return false;
        decltype(restrictions) limits;
        if (auto requested = j.at("folders")) {
            if (requested->kind != Json::Kind::kObject || requested->object.size() > ids.size())
                return false;
            for (auto& [key, v] : requested->object) {
                auto source = WorkspaceResults::decimal(key);
                auto ref = WorkspaceResults::decimal(v.text);
                if (!ids.contains(source) || !ref || v.kind != Json::Kind::kString)
                    return false;
                auto hit = results.find(ref);
                if (!hit.id && restrictions.contains(source))
                    hit = restrictions.at(source);
                if (hit.id != ref || hit.src != source || !limits.emplace(source, hit).second)
                    return false;
            }
        }
        auto type = j.string_at("kind");
        Request r;
        r.op = "search";
        r.query = j.string_at("query");
        r.include_body = bool_at(j, "body");
        if (auto criteria = j.at("criteria")) {
            auto c = search_criteria(*criteria);
            if (!c)
                return false;
            r.criteria = *c;
        }
        if (type == "mail") {
            if ((r.query.empty() && r.criteria.empty()) || r.query.size() > 1024 ||
                r.query.find('\0') != std::string::npos)
                return false;
        } else if (type != "attachments" || !j.at("filter") ||
                   j.at("filter")->kind != Json::Kind::kObject || value(*j.at("filter"), "folder"))
            return false;
        // Reuse requires the native predicate and each source's folder to match.
        // The renderer can request reuse but cannot declare two filters equivalent.
        auto criteria = object();
        for (auto key : {"kind", "query", "body", "criteria", "filter"})
            if (auto field = j.at(key))
                criteria.object[key] = *field;
        auto keyText = encode(criteria);
        const bool reuse = bool_at(j, "reuse") && valid(j) && !running() && !scope.empty() &&
                           predicate == keyText &&
                           std::includes(ids.begin(), ids.end(), scope.begin(), scope.end());
        WorkspaceResults fresh;
        if (reuse)
            results.arrange(j.string_at("sort"), bool_at(j, "descending"));
        else
            fresh.reset(j.string_at("sort"), bool_at(j, "descending"), indexBytes);
        stop();
        queue.clear();
        scope.swap(ids);
        restrictions.swap(limits);
        beginJob();
        mode = Mode::query;
        search = r;
        attachments = type == "attachments";
        filter = attachments ? *j.at("filter") : object();
        predicate = std::move(keyText);
        if (!reuse)
            results.swap(fresh);
        results.hide({});
        for (auto& [key, s] : sources) {
            if (reuse && ids.contains(key)) {
                auto folder = restrictions.find(key);
                auto old = limits.find(key);
                const bool same =
                    folder == restrictions.end()
                        ? old == limits.end()
                        : old != limits.end() && folder->second.folder == old->second.folder;
                if (same && s.state == "complete" && s.reusable())
                    continue;
                results.erase(key);
            }
            s.matches = s.scanned = s.unknown = 0;
            s.counts = object();
            if (s.state == "invalid" || (s.state == "error" && !scope.contains(key)))
                continue;
            s.error.clear();
            s.state = "suspended";
            if (scope.contains(key)) {
                queue.push_back(key);
                s.state = "queued";
            }
        }
        next();
        return true;
    }
    if (!valid(j))
        return false;
    if (op == "page")
        return true;
    if (op == "sort" && !running() && is_bool(j, "descending")) {
        auto sort = j.string_at("sort");
        if (sort != "date" && sort != "title" && sort != "sender" && sort != "source" &&
            !(attachments && sort == "size"))
            return false;
        results.arrange(sort, bool_at(j, "descending"));
        ++revision;
        return true;
    }
    if (op == "select" && attachments && !running() && is_bool(j, "checked")) {
        auto hit = locate(j);
        bool all = bool_at(j, "all");
        if ((all && (j.at("source") || j.at("ref"))) || (!all && !hit.id))
            return false;
        if (!results.select(hit.id, bool_at(j, "checked")))
            return false;
        ++revision;
        return true;
    }
    if (op == "retry" && get(id) && !running()) {
        auto& s = sources.at(id);
        if (s.state == "invalid")
            return false;
        beginJob();
        clearHits(id);
        mode = scope.contains(id) ? Mode::query : Mode::probe;
        s.state = "queued";
        s.error.clear();
        queue.push_back(id);
        next();
        return true;
    }
    return false;
}
bool MultiWorkspace::extract(const Json& j, const std::wstring& path) {
    if (path.empty() || !valid(j) || running() || !attachments || !results.chosen())
        return false;
    util::OutputDirectory target;
    if (!target.open(path, true) || !volume.acquire(target.path()))
        return false;
    directory = std::move(target);
    mode = Mode::save;
    beginJob();
    for (auto& [id, s] : sources) {
        if (auto selected = results.chosen(id)) {
            s.report.object["remaining"] = number(selected);
            queue.push_back(id);
            s.state = "queued";
            s.error.clear();
        }
    }
    next();
    return true;
}
void MultiWorkspace::next() {
    if (!queue.empty() && mode == Mode::save && !directory.current()) {
        for (auto id : queue) {
            auto& source = sources.at(id);
            source.state = "error";
            source.error = "center.destination";
        }
        queue.clear();
    }
    if (queue.empty()) {
        releaseVolume();
        host.memory_limit(resources.memory);
        return;
    }
    current = queue.front();
    queue.pop_front();
    auto& s = sources.at(current);
    s.state = "active";
    ++s.opens;
    host.budget.configure({resources.memory, resources.threads, 1, 1ull << 30}, false);
    if (!host.budget.acquire(current, job, {resources.memory, resources.threads, 1, 1ull << 30}))
        return finish("error", "workspace.capacity");
    host.memory_limit(resources.memory);
    host.start(window, worker);
    expected = 1;
}
void MultiWorkspace::finish(std::string state, std::string error) {
    auto& s = sources.at(current);
    if (mode == Mode::query && (state == "complete" || state == "partial")) {
        const auto now = SourceStamp::read(s.path, true);
        if (!now || now != s.fileStamp) {
            state = "error";
            error = now ? "browse.source_changed" : "FileReader.open";
        }
    }
    if (error == "browse.source_changed")
        invalidate(current, error);
    else {
        // A failed scan can leave an unexportable prefix in the shared index.
        // Free its pages before the next reader starts. A failed export must
        // retain the existing selection and its acknowledged writes.
        if (state == "error" && mode == Mode::query)
            clearHits(current);
        s.state = std::move(state);
        s.error = std::move(error);
    }
    stop();
    ++revision;
    next();
}
void MultiWorkspace::send(Request r) {
    if (r.op != "configure" && r.op != "open") {
        r.generation = generation;
        r.snapshot = sources.at(current).ref.snapshot;
    }
    expected = host.send(std::move(r));
    if (!expected)
        finish("error", "workspace.command");
}
void MultiWorkspace::center(const std::string& action, uint64_t argument) {
    Request r;
    r.op = "center";
    r.args = object();
    auto& a = r.args.object;
    a["action"] = string(action);
    if (action == "start") {
        a["filter"] = filter;
        if (restrictions.contains(current))
            a["filter"].object["folder"] = number(restrictions.at(current).folder);
    } else
        a["job"] = number(token);
    if (action == "page" || action == "select")
        a["revision"] = number(centerRevision);
    if (action == "page")
        a["offset"] = number(offset);
    if (action == "select") {
        a["mode"] = string(argument ? "toggle" : "all");
        if (argument)
            a["key"] = number(argument);
    }
    if (action == "begin") {
        a["selection"] = number(argument);
        a["mode"] = string("extract");
        a["directory"] = string(pathText(directory.selected()));
    }
    if (action == "advance" || action == "stop")
        a["batch"] = number(argument);
    inBatch = action == "begin" || action == "advance" || action == "stop";
    send(std::move(r));
}
void MultiWorkspace::advanceSelection(uint64_t selection) {
    auto n = results.chosen(current);
    if (!selectedKey && n == through) {
        selectedKey = UINT64_MAX;
        return center("select");
    }
    if (selectedKey != UINT64_MAX) {
        auto k = results.nextSelected(current, selectedKey);
        if (k) {
            selectedKey = k;
            return center("select", k);
        }
    }
    if (!selection)
        return finish("error", "center.stale");
    if (!directory.current())
        return finish("error", "center.destination");
    center("begin", selection);
}
void MultiWorkspace::consume(const Json& result) {
    auto& s = sources.at(current);
    auto op = result.string_at("op");
    auto& d = *result.at("data");
    if (value(result, "id") != expected)
        return finish("error", "workspace.stale");
    if (result.string_at("status") == "progress")
        return;
    if (result.string_at("status") != "ok") {
        auto code = d.string_at("code");
        return finish("error", code.empty() ? "worker_failed" : code);
    }
    Request r;
    if (op == "hello") {
        if (!bool_at(d, "workspace") || !bool_at(d, "center"))
            return finish("error", "workspace.unsupported");
        r.op = "configure";
        r.decode_threads = static_cast<unsigned>(host.budget.usage().threads);
        return send(r);
    }
    if (op == "configure") {
        const auto now = SourceStamp::read(s.path, true);
        if (!now)
            return finish("error", "FileReader.open");
        if (s.ref.snapshot.empty() && s.fileStamp && s.fileStamp != now)
            return finish("invalid", "browse.source_changed");
        s.fileStamp = now;
        r.op = "open";
        r.path = pathText(s.path);
        r.workspace = true;
        r.progress = true;
        return send(r);
    }
    if (op == "open") {
        const auto now = SourceStamp::read(s.path, true);
        if (!now)
            return finish("error", "FileReader.open");
        if (now != s.fileStamp)
            return finish("invalid", "browse.source_changed");
        generation = value(result, "generation");
        auto ref = catalog.rebind(current, generation, result.string_at("snapshot"));
        if (!ref.id)
            return finish("invalid", "browse.source_changed");
        s.ref = ref;
        auto kind = d.string_at("source_kind");
        if (kind != "pst" && kind != "ost")
            return finish("error", "workspace.unsupported");
        if (mode == Mode::probe)
            return finish("suspended");
        if (attachments)
            return center("start");
        r.op = "folders";
        return send(r);
    }
    if (op == "folders") {
        for (auto& f : d.at("folders")->array)
            folders[value(f, "nid")] = f.string_at("name");
        auto end = value(d, "offset") + d.at("folders")->array.size();
        if (end < value(d, "total")) {
            r.op = "folders";
            r.offset = end;
            return send(r);
        }
        auto request = search;
        if (restrictions.contains(current))
            request.nid = restrictions.at(current).folder;
        return send(request);
    }
    bool last = false;
    if (op == "search" || op == "search_step") {
        token = value(d, "token");
        s.scanned = value(d, "scanned");
        s.unknown = value(d, "incomplete");
        through = value(d, "matches");
        r.token = token;
        if (!bool_at(d, "finished")) {
            r.op = "search_step";
            return send(r);
        }
        if (!through)
            return finish(s.unknown ? "partial" : "complete");
        r.op = "search_page";
        return send(r);
    }
    if (op == "center") {
        auto action = d.string_at("action");
        token = value(d, "job");
        centerRevision = value(d, "revision");
        workerScratch = value(d, "scratch");
        if (action == "advance" || action == "begin" || action == "stop") {
            for (auto name : {"saved", "remaining", "duplicates", "unsupported",
                              "readErrors", "writeErrors"})
                s.report.object[name] = number(value(d, name));
            // A replacement between sending begin and receiving its reply must
            // not become the next reader's destination.
            if (action == "begin" && !directory.current())
                return finish("error", "center.destination");
            if (!bool_at(d, "finished"))
                return center(stopping ? "stop" : "advance", value(d, "batch"));
            if (stopping && value(d, "remaining"))
                return finish("canceled");
            auto failed = value(d, "remaining") + value(d, "unsupported") +
                          value(d, "readErrors") + value(d, "writeErrors");
            return finish(failed || s.unknown ? "partial" : "complete",
                          failed ? "center.partial" : "");
        }
        if (action == "select") {
            if (value(d, "selected") > results.chosen(current))
                return finish("error", "center.stale");
            return advanceSelection(value(d, "selection"));
        }
        if (mode != Mode::save)
            s.scanned = value(d, "scanned");
        if (d.string_at("state") == "running")
            return center("step");
        if (d.string_at("state") != "complete" && d.string_at("state") != "partial")
            return finish("error", "center.partial");
        if (mode != Mode::save) {
            s.unknown = value(d, "bad");
            if (!s.unknown && browse::incomplete_center_scan(d))
                s.unknown = 1;
            if (auto counts = d.at("counts"))
                s.counts = *counts;
        }
        through = value(d, "matches");
        if (mode == Mode::save && through != s.matches)
            return finish("error", "center.stale");
    }
    if (op != "center" && op != "search_page")
        return finish("error", "workspace.command");
    auto& rows = d.at(attachments ? "rows" : "items")->array;
    if (value(d, "offset") != offset || (offset < through && rows.empty()) ||
        offset + rows.size() > through)
        return finish("error", "workspace.stale");
    std::vector<WorkspaceResults::Entry> entries;
    if (mode != Mode::save)
        entries.reserve(rows.size());
    for (auto& row : rows) {
        auto folder = value(row, attachments ? "folderId" : "folder");
        auto msg = value(row, attachments ? "messageId" : "nid");
        auto part = value(row, "partId");
        auto key = attachments ? value(row, "key") : msg;
        if (!key || !msg || !folder)
            return finish("error", "workspace.stale");
        if (mode == Mode::save) {
            if (!results.same(current, key, folder, msg, part))
                return finish("error", "center.stale");
            continue;
        }
        auto info = object();
        info.object["folder"] = string(attachments ? row.string_at("folder") : folders[folder]);
        if (attachments) {
            info.object["subject"] = string(row.string_at("subject"));
            if (bool_at(row, "known"))
                info.object["size"] = string(std::to_string(value(row, "size")));
            info.object["supported"] = boolean(bool_at(row, "supported"));
        }
        entries.push_back({key, folder, msg, part,
                           attachments ? idOf(row, "date") : value(row, "date"),
                           row.string_at(attachments ? "name" : "subject"),
                           row.string_at(attachments ? "address" : "sender"), std::move(info)});
    }
    if (mode != Mode::save) {
        results.insertPage(current, std::move(entries));
        s.matches += rows.size();
    }
    offset += rows.size();
    last = offset == through;
    if (mode != Mode::save)
        ++revision;
    if (!last) {
        if (attachments)
            return center("page");
        r.op = "search_page";
        r.token = token;
        r.offset = offset;
        return send(r);
    }
    if (mode == Mode::save)
        return advanceSelection(0);
    finish(s.unknown ? "partial" : "complete");
}
void MultiWorkspace::pump() {
    if (!current)
        return;
    auto updates = host.snapshot();
    if (!updates.failure.empty())
        return finish("error", "worker_failed");
    for (auto& reply : updates.replies) {
        auto id = current;
        try {
            consume(reply);
        } catch (const std::exception& e) {
            if (current == id)
                finish("error", std::string_view(e.what()) == "workspace.disk" ? "workspace.disk"
                                                                               : "workspace.index");
        }
        if (id != current)
            break;
    }
}
Json MultiWorkspace::status(uint64_t start) const {
    auto data = object(), list = array(), counts = object(), report = object();
    bool partial = false;
    uint64_t matches = 0;
    for (auto& [id, s] : sources) {
        auto entry = object();
        entry.object = {{"id", string(std::to_string(id))},
                        {"name", string(pathText(std::filesystem::path(s.path).filename()))},
                        {"state", string(s.state)},
                        {"error", string(s.error)},
                        {"inScope", boolean(scope.contains(id))},
                        {"hidden", boolean(!results.visible(id))},
                        {"matches", number(s.matches)},
                        {"opens", number(s.opens)},
                        {"scanned", number(s.scanned)},
                        {"bad", number(s.unknown)},
                        {"report", s.report}};
        list.array.push_back(std::move(entry));
        if (!results.visible(id))
            continue;
        matches += s.matches;
        if (scope.contains(id) && s.state != "complete")
            partial = true;
        for (auto& [name, _] : s.counts.object)
            counts.object[name] =
                number(value(counts, name.c_str()) + value(s.counts, name.c_str()));
        for (auto& [name, _] : s.report.object)
            report.object[name] =
                number(value(report, name.c_str()) + value(s.report, name.c_str()));
    }
    auto usage = host.usage();
    data.object = {{"job", string(std::to_string(job))},
                   {"revision", string(std::to_string(revision))},
                   {"current", string(std::to_string(foreground))},
                   {"sources", std::move(list)},
                   {"busy", boolean(running())},
                   {"saving", boolean(exporting())},
                   {"partial", boolean(partial)},
                   {"attachments", boolean(attachments)},
                   {"counts", std::move(counts)},
                   {"report", std::move(report)},
                   {"matches", number(matches)},
                   {"selected", number(results.chosen())},
                   {"rows", start < matches ? results.page(start) : array()},
                   {"offset", number(start)},
                   {"queued", number(waiting())},
                   {"committed", number(usage.committed)},
                   {"assigned", number(host.budget.usage().memory)},
                   {"scratch", number(scratch())},
                   {"heavy", number(host.budget.usage().heavy)}};
    return data;
}
} // namespace ost2pst::gui::ws
