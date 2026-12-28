#define NOMINMAX
#include "archive_worker.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <sstream>
#include <windows.h>

#include "openmailstudio/archive.h"
#include "openmailstudio/ltp/layout.h"
#include "openmailstudio/msg/browse.h"
#include "openmailstudio/util/directory_pin.h"
#include "openmailstudio/util/output_directory.h"
#include "openmailstudio/util/output_volume_lease.h"
#include "openmailstudio/util/windows_filename.h"

#include "../gui/browse_protocol.h"
#include "../gui/source_catalog.h"
#include "archive_calendar.h"
#include "archive_outcome.h"

namespace openmailstudio::cli {
namespace {
using namespace util;
using namespace archive;
using gui::Json;
namespace wire = gui::browse;
namespace fs = std::filesystem;
DataError fail(std::string field, uint64_t value = 0) {
    return make_error(ErrorKind::kBadField, std::move(field), 0, value);
}
std::wstring widen(const std::string& t) {
    auto n =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, t.data(), int(t.size()), nullptr, 0);
    std::wstring w(n, 0);
    if (n)
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, t.data(), int(t.size()), w.data(), n);
    return w;
}
std::string narrow(const std::u16string& t) {
    auto p = reinterpret_cast<const wchar_t*>(t.data());
    auto n = WideCharToMultiByte(CP_UTF8, 0, p, int(t.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    if (n)
        WideCharToMultiByte(CP_UTF8, 0, p, int(t.size()), s.data(), n, nullptr, nullptr);
    return s;
}
bool contains(const std::u16string& t, const std::wstring& needle) {
    return needle.empty() ||
           (!t.empty() &&
            FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | NORM_IGNORECASE,
                            reinterpret_cast<const wchar_t*>(t.data()), int(t.size()),
                            needle.data(), int(needle.size()), nullptr, nullptr, nullptr, 0) >= 0);
}
bool emit(Json value) {
    value.object["schema"] = wire::number(1);
    auto line = wire::encode(value) + "\n";
    DWORD sent = 0;
    return line.size() <= gui::kMaxJsonBytes &&
           WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line.data(), DWORD(line.size()), &sent,
                     nullptr) &&
           sent == line.size();
}
struct FilenameLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};
// A folder property is a label, never a path. Keep text on both sides of slashes.
std::wstring folder_label(std::wstring name, size_t limit) {
    if (name.size() > limit) {
        name.resize(limit);
        if (!name.empty() && name.back() >= 0xd800 && name.back() <= 0xdbff)
            name.pop_back();
    }
    for (auto& c : name)
        if (c < 32 || c == 127 || std::wcschr(L"<>:\"/\\|?*", c) || (c >= 0x202a && c <= 0x202e) ||
            (c >= 0x2066 && c <= 0x2069))
            c = L'_';
    while (!name.empty() && (name.back() == L'.' || name.back() == L' '))
        name.pop_back();
    if (name.empty())
        return L"Folder";
    if (windows_device_name(name))
        name.insert(0, 1, L'_');
    return name;
}
struct Job {
    // Serialize archive jobs per target volume within the desktop session.
    // Every invocation checks free space under this lease, including resume.
    OutputVolumeLease lease;
    OutputDirectory directory;
    std::shared_ptr<Workspace> metadata;
    Json out = wire::object();
    gui::WorkspaceBudget budget;
    wire::SourceCatalog catalog{budget};
    std::vector<wire::SourceRef> refs;
    std::vector<SourceOutcome> totals;
    Json outcomes() const {
        auto rows = wire::array();
        for (const auto& s : totals)
            rows.array.push_back(s.json());
        return rows;
    }
    void summarize() {
        if (metadata) {
            out.object["planPeak"] = wire::string(std::to_string(metadata->memory->peak()));
            out.object["planSpilled"] = wire::string(std::to_string(metadata->spilled_bytes));
        }
        out.object["outcomes"] = outcomes();
        out.object["activePeak"] = wire::number(catalog.peak());
        out.object["activeNow"] = wire::number(budget.usage().heavy);
    }
    ArchiveCheckpoint beforeVolume = nullptr;
    Plan plan;
    std::optional<DYNAMIC_TIME_ZONE_INFORMATION> zone;
    fs::path target;
    std::vector<fs::path> destinations;
    std::vector<std::string> labels;
    std::vector<uint64_t> sizes;
    uint64_t missing = 0, excluded = 0, duplicates = 0, unreadable = 0, selected = 0,
             associated = 0;
    uint64_t last = 0;
    size_t current = 0;
    std::map<std::string, uint64_t> reasons;
    uint64_t uncertain = 0;
    std::vector<uint32_t> matches;
    Status search(const std::wstring& path, const Json& cfg, const std::set<uint32_t>& scope) {
        auto query = cfg.string_at("query");
        if (query.empty())
            return {};
        auto stop = [&] { return !tick("search", 0, matches.size()).ok(); };
        auto opened = msg::BrowseSession::open(path, stop);
        if (!opened.ok())
            return opened.error();
        auto session = opened.take();
        if (session->snapshot() != refs.front().snapshot || session->index_preview())
            return fail("catalog.changed");
        session->decode_threads(1);
        msg::SearchCriteria criteria;
        criteria.fields[msg::Subject] = query;
        criteria.definite_only = true;
        criteria.subject_or_body = wire::bool_at(cfg, "body");
        auto state = session->search_begin(1, "", 0, false, false, criteria,
                                           [&](uint32_t nid) { return scope.contains(nid); });
        if (state.ok() && state.value().total != scope.size())
            return fail("search.pending");
        while (state.ok() && !state.value().finished)
            state = session->search_step(1, stop);
        if (!state.ok())
            return state.error();
        auto ids = session->take_selection(1);
        if (!ids.ok())
            return ids.error();
        matches = ids.take();
        uncertain = state.value().incomplete;
        if (uncertain > scope.size() - matches.size() ||
            !std::is_sorted(matches.begin(), matches.end()) ||
            std::adjacent_find(matches.begin(), matches.end()) != matches.end())
            return fail("search.pending");
        if (uncertain) {
            out.object["uncertain"] = wire::number(uncertain);
            plan.options += "|unverified=" + std::to_string(uncertain);
        }
        return {};
    }
    Job() {
        budget.configure({512ull << 20, 1, 1, 0}, false);
        out.object["completed"] = wire::number(0);
        out.object["results"] = wire::array();
    }
    Status tick(std::string_view phase, size_t i, uint64_t n) {
        if (phase == "source" || phase == "scan")
            current = i;
        // A rename has committed the candidate. Finish its receipts before honoring
        // a late cancellation. Recheck the source before starting the next volume.
        if (phase == "published") {
            out.object["published"] = wire::number(n + 1);
            return {};
        }
        DWORD available = 0;
        auto input = GetStdHandle(STD_INPUT_HANDLE);
        if (GetFileType(input) == FILE_TYPE_PIPE &&
            PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr) && available)
            return fail("canceled");
        auto now = GetTickCount64();
        if (!directory.selected().empty() &&
            (phase == "start" || phase == "publish" || phase == "volume" || now - last > 180) &&
            !directory.current())
            return fail("plan.changed");
        if (now - last > 180 || phase == "volume") {
            last = now;
            auto update = wire::object();
            update.object = {{"event", wire::string("progress")},
                             {"phase", wire::string(std::string(phase))},
                             {"source", wire::number(current + 1)},
                             {"value", wire::string(std::to_string(n))},
                             {"completed", out.object["completed"]}};
            if (!emit(update))
                return fail("canceled");
        }
        return {};
    }
    Check check = [this](const char* phase, size_t i, uint64_t n) { return tick(phase, i, n); };
    Access access = [this](size_t i, const Visitor& v) {
        current = i;
        return catalog.visit(
            refs.at(i).id, {512ull << 20, 1, 1, 0}, [&](auto&, auto& file) { return v(file); },
            [&](auto n, auto) { return tick("hash", i, n); });
    };
    Status name_volumes(const Json& cfg) {
        const auto mode = cfg.string_at("mode");
        const auto stem = target.stem().wstring();
        // Leave space in the 255 UTF-16 unit component for .work.init-<uuid>.
        constexpr size_t max_leaf = 208;
        const bool split =
            mode != "select" && mode != "merge" && (mode != "size" || labels.size() > 1);
        if (target.filename().native().size() > max_leaf || (split && stem.size() + 5 >= max_leaf))
            return fail("output.filename");
        const size_t room = split ? std::min<size_t>(180, max_leaf - stem.size() - 5) : 0;
        std::map<std::string, const Folder*> folders;
        std::map<std::wstring, size_t, FilenameLess> frequencies, next;
        std::set<std::wstring, FilenameLess> used;
        auto folder_name = [&](const Folder& f) {
            return folder_label(widen(narrow(f.name)), room);
        };
        if (mode == "folder") {
            if (room < 12)
                return fail("output.filename");
            for (auto& f : plan.sources.front().folders)
                folders.emplace(std::to_string(f.nid), &f);
            for (auto& key : labels)
                if (folders.contains(key))
                    ++frequencies[folder_name(*folders.at(key))];
        }
        auto names = wire::array();
        for (size_t i = 0; i < labels.size(); ++i) {
            auto& key = labels[i];
            auto suffix = widen(key);
            if (mode == "size")
                suffix = std::to_wstring(i + 1);
            if (mode == "range") {
                auto from = widen(cfg.string_at("from")), until = widen(cfg.string_at("until"));
                if (key == "before")
                    suffix = L"before-" + from;
                else if (key == "after")
                    suffix = L"after-" + until;
                else if (key == "range")
                    suffix = from + L"_to_" + until;
            }
            if (mode == "folder") {
                suffix = L"Folder";
                if (folders.contains(key)) {
                    auto& f = *folders.at(key);
                    suffix = folder_name(f);
                    auto parent = folders.find(std::to_string(f.parent));
                    if (frequencies[suffix] > 1 && parent != folders.end() &&
                        parent->second != &f) {
                        auto prefix = folder_label(folder_name(*parent->second), room / 2);
                        suffix = prefix + L"-" + folder_label(suffix, room - prefix.size() - 1);
                    }
                }
                const auto base = suffix;
                while (!used.insert(suffix).second) {
                    auto tail = L" (" + std::to_wstring(++next[base] + 1) + L")";
                    if (tail.size() + 5 > room)
                        return fail("output.filename");
                    suffix = folder_label(base, room - tail.size()) + tail;
                }
                key = "folder";
            }
            auto path = split ? target.parent_path() / (stem + L"-" + suffix + L".pst") : target;
            if (path.filename().native().size() > max_leaf)
                return fail("output.filename");
            auto location = output_location(path.wstring());
            if (!location.ok())
                return location.error();
            names.array.push_back(wire::string(narrow(path.filename().u16string())));
            if (!directory.current())
                return fail("plan.changed");
            destinations.emplace_back(location.take().path);
        }
        if (split)
            plan.options += "|" + wire::encode(names);
        return {};
    }
    // Measure a complete unpublished store, including all PST structure overhead.
    Result<uint64_t> measure(const Volume& v) {
        if (!directory.current())
            return fail("plan.changed");
        auto root =
            fs::path(directory.path()) / (L".size-" + std::to_wstring(std::random_device{}()));
        std::error_code ec;
        if (!fs::create_directory(root, ec))
            return fail("archive.scratch");
        auto file = root / L"measure.pst";
        uint64_t bytes = 0;
        plan.volumes.push_back(v);
        auto result = archive::write(plan, plan.volumes.size() - 1, file.wstring(), false, access,
                                     check, &bytes);
        plan.volumes.pop_back();
        auto work = root / L"measure.pst.work";
        // Limit cleanup to this invocation's scratch store, including cancellation.
        // Keep unknown entries and redirected directories intact.
        auto owned = [](const fs::path& dir) {
            auto attrs = GetFileAttributesW(dir.c_str());
            return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) &&
                   !(attrs & FILE_ATTRIBUTE_REPARSE_POINT);
        };
        if (owned(root) && owned(work)) {
            for (auto name : {"run.lock", "manifest.bin", "data.bin", "journal.bin",
                              "candidate.tmp", "summary.tmp", "items.tmp", "publication.bin"})
                fs::remove(work / name, ec);
            fs::remove(work, ec);
        }
        if (owned(root))
            fs::remove(root, ec);
        if (!result.ok())
            return result.error();
        if (ec)
            return fail("archive.scratch");
        return bytes;
    }
    Status fit(const Volume& v, uint64_t cap) {
        auto size = measure(v);
        if (!size.ok())
            return size.error();
        auto& picked = v.selections[0].items;
        if (size.value() <= cap || picked.size() < 2) {
            sizes.push_back(size.value());
            labels.emplace_back("size");
            plan.volumes.push_back(v);
            if (size.value() > cap)
                out.object["oversize"] = wire::string(std::to_string(size.value()));
            return {};
        }
        auto a = v, b = v;
        auto mid = std::next(picked.begin(), picked.size() / 2);
        a.selections[0].items = {picked.begin(), mid};
        b.selections[0].items = {mid, picked.end()};
        b.selections[0].folders.clear();
        auto st = fit(a, cap);
        if (!st.ok())
            return st;
        return fit(b, cap);
    }
    Status choose(const Json& cfg) {
        auto mode = cfg.string_at("mode");
        bool merge = mode == "merge", select = mode == "select";
        auto from = cfg.string_at("from"), until = cfg.string_at("until");
        if (!merge && !select && mode != "month" && mode != "year" && mode != "range" &&
            mode != "folder" && mode != "size")
            return fail("options");
        if ((mode == "range" && (from.empty() || until.empty())) ||
            (!until.empty() && !from.empty() && from > until))
            return fail("dates");
        for (const auto& value : {from, until}) {
            if (value.empty())
                continue;
            if (value.size() != 10 || value[4] != '-' || value[7] != '-' ||
                value.find_first_not_of("0123456789-") != std::string::npos)
                return fail("dates");
            SYSTEMTIME calendar{};
            calendar.wYear = WORD(std::stoi(value.substr(0, 4)));
            calendar.wMonth = WORD(std::stoi(value.substr(5, 2)));
            calendar.wDay = WORD(std::stoi(value.substr(8, 2)));
            FILETIME time{};
            if (!SystemTimeToFileTime(&calendar, &time) ||
                calendar::iso(calendar) != value)
                return fail("dates");
        }
        auto cap = cfg.uint_at("bytes").value_or(0);
        if (mode == "size" && (!cap || cap > (1ull << 42)))
            return fail("size");
        if (select && (!wire::bool_at(cfg, "complete") || !cfg.at("folders")))
            return fail("search.pending");
        auto sender = widen(cfg.string_at("sender"));
        std::map<std::string, Volume> groups;
        std::map<std::string, std::pair<size_t, uint32_t>> seen;
        std::map<std::string, uint64_t> estimates;
        auto group = [&](const std::string& key) -> Volume& {
            auto& v = groups[key];
            v.selections.resize(plan.sources.size());
            v.combine = merge && wire::bool_at(cfg, "combine");
            v.limit = mode == "size" ? cap : 0;
            return v;
        };
        uint64_t part = 1;
        std::set<uint32_t> chosen;
        if (select)
            for (auto& entry : cfg.at("folders")->array) {
                auto nid = entry.uint_value().value_or(0);
                if (!nid || nid > UINT32_MAX)
                    return fail("folder");
                chosen.insert(uint32_t(nid));
            }
        for (size_t i = 0; i < plan.sources.size(); ++i) {
            auto& src = plan.sources[i];
            std::map<uint32_t, uint32_t> parent;
            std::set<uint32_t> populated;
            for (auto& f : src.folders)
                parent[f.nid] = f.parent;
            for (auto n : chosen)
                if (!parent.contains(n))
                    return fail("folder");
            uint64_t cursor = 0;
            for (size_t j = 0; j < src.items.size(); ++j) {
                if (j % 256 == 0) {
                    auto status = tick("scan", i, j);
                    if (!status.ok())
                        return status;
                }
                auto item = src.items.next(cursor);
                if (!item.ok())
                    return item.error();
                auto& m = item.value();
                auto projected = calendar::day(m.delivery, zone ? &*zone : nullptr);
                if (!projected)
                    return fail("timezone");
                const auto& date = *projected;
                if (date.empty())
                    ++missing;
                if (!m.readable)
                    ++unreadable;
                auto key = mode;
                auto skip = [&](const char* why) {
                    ++excluded;
                    ++reasons[why];
                };
                if (select) {
                    bool in = wire::bool_at(cfg, "all");
                    auto n = m.parent;
                    while (!in) {
                        if (chosen.contains(n)) {
                            in = true;
                            break;
                        }
                        if (n == ltp::kNidRootFolder || !wire::bool_at(cfg, "children"))
                            break;
                        n = parent.at(n);
                    }
                    if (!in) {
                        skip("folder");
                        continue;
                    }
                    if (m.associated) {
                        skip("fai");
                        continue;
                    }
                    // Unreadable items inside the scope must not disappear as filter misses.
                    if (!m.readable)
                        return fail("selection.unreadable", m.nid);
                    if ((!from.empty() || !until.empty()) && date.empty()) {
                        skip("undated");
                        continue;
                    }
                    if ((!from.empty() && date < from) || (!until.empty() && date > until)) {
                        skip("range");
                        continue;
                    }
                    if (!contains(m.sender, sender)) {
                        skip("sender");
                        continue;
                    }
                } else if (mode == "year" || mode == "month")
                    key = date.empty() ? "undated" : date.substr(0, mode == "year" ? 4 : 7);
                else if (mode == "range")
                    key = date.empty()   ? "3undated"
                          : date < from  ? "0before"
                          : date > until ? "2after"
                                         : "1range";
                else if (mode == "folder")
                    key = std::to_string(m.parent);
                else if (mode == "size") {
                    key = std::to_string(1000000000 + part);
                    if (estimates[key] && estimates[key] + m.bytes + 65536 > cap)
                        key = std::to_string(1000000000 + (++part));
                }
                auto& pick = group(key).selections[i];
                ++selected;
                associated += m.associated;
                if (merge && wire::bool_at(cfg, "dedup") && !m.fingerprint.empty()) {
                    auto [it, inserted] = seen.emplace(m.fingerprint, std::pair{i, m.nid});
                    if (!inserted) {
                        pick.duplicates[m.nid] = it->second;
                        ++duplicates;
                        continue;
                    }
                }
                pick.items.insert(m.nid);
                estimates[key] += m.bytes + 4096;
                populated.insert(m.parent);
            }
            if (!select) {
                if (groups.empty())
                    group(mode == "range" ? "3undated" : mode);
                for (auto& f : src.folders)
                    if (!populated.contains(f.nid))
                        groups.begin()->second.selections[i].folders.insert(f.nid);
            }
        }
        // An unreadable body outside the selected folders/dates/senders must
        // neither block this selection nor be counted as a keyword miss.
        if (select && selected && !cfg.string_at("query").empty()) {
            auto& scope = groups.at(mode).selections.front().items;
            auto searched = access(0, [&](auto& file) { return search(file.path(), cfg, scope); });
            if (!searched.ok()) {
                selected = 0;
                return searched;
            }
            if (matches.size() < selected) {
                if (selected - matches.size() > uncertain)
                    reasons["query"] = selected - matches.size() - uncertain;
                if (uncertain)
                    reasons["uncertain"] = uncertain;
                excluded += selected - matches.size();
                selected = matches.size();
                std::erase_if(scope, [&](uint32_t id) {
                    return !std::binary_search(matches.begin(), matches.end(), id);
                });
                if (scope.size() != selected)
                    return fail("search.pending");
                estimates[mode] = 0;
                uint64_t cursor = 0;
                auto& items = plan.sources.front().items;
                for (size_t i = 0; i < items.size(); ++i) {
                    if (i % 256 == 0) {
                        auto status = tick("scan", 0, i);
                        if (!status.ok())
                            return status;
                    }
                    auto item = items.next(cursor);
                    if (!item.ok())
                        return item.error();
                    if (scope.contains(item.value().nid))
                        estimates[mode] += item.value().bytes + 4096;
                }
            }
            std::vector<uint32_t>().swap(matches);
        }
        if (!selected && select)
            return fail("empty");
        for (auto& [key, v] : groups) {
            if (mode == "size") {
                auto st = fit(v, cap);
                if (!st.ok())
                    return st;
            } else {
                labels.push_back(mode == "range" ? key.substr(1) : key);
                uint64_t overhead = 512ull << 10;
                for (auto& src : plan.sources)
                    overhead += 4096ull * src.folders.size();
                sizes.push_back(estimates[key] + overhead);
                plan.volumes.push_back(std::move(v));
            }
        }
        for (size_t i = 0; i < plan.volumes.size(); ++i)
            plan.volumes[i].number = uint32_t(i + 1);
        return {};
    }

    // The picker needs the same visibility and counts as the mailbox browser.
    // Defer extraction of message bodies and attachments to the actual plan.
    Status list_folders(const std::wstring& path) {
        auto stop = [&] { return !tick("scan", 0, 0).ok(); };
        auto opened = msg::BrowseSession::open(path, stop);
        if (!opened.ok())
            return opened.error();
        auto session = opened.take();
        if (session->is_pst() || session->index_preview())
            return fail("profile");
        if (session->snapshot() != refs.front().snapshot)
            return fail("catalog.changed");
        auto list = wire::array();
        for (auto& f : session->folders()) {
            auto row = wire::object();
            row.object = {{"nid", wire::number(f.nid)},
                          {"parent", wire::number(f.parent)},
                          {"name", wire::string(f.name)},
                          {"normal", wire::number(f.normal)},
                          {"mail_visible", wire::boolean(f.mail_visible)}};
            list.array.push_back(std::move(row));
        }
        auto sources = wire::array(), row = wire::object();
        row.object["hash"] = wire::string(session->snapshot());
        row.object["folders"] = wire::number(list.array.size());
        sources.array.push_back(std::move(row));
        out.object["sources"] = std::move(sources);
        out.object["folders"] = std::move(list);
        if (wire::encode(out).size() > gui::kMaxJsonBytes - 4096) {
            out.object.erase("folders");
            return fail("archive.preview_limit");
        }
        return {};
    }
    Result<int> run(const Json& req) {
        auto auth = tick("start", 0, 0);
        if (!auth.ok())
            return auth.error();
        auto config = req.at("options"), paths = req.at("paths");
        auto action = req.string_at("action");
        if (!config || !paths || paths->array.empty() || paths->array.size() > 64)
            return fail("inputs");
        // Only active controls affect the plan. Folder selections form a set,
        // whereas the ordering of input files determines provenance.
        auto mode = config->string_at("mode");
        if (action == "folders" && mode != "select")
            return fail("profile");
        bool merge = mode == "merge";
        auto cfg = wire::object();
        cfg.object["mode"] = wire::string(mode);
        if (merge) {
            for (auto key : {"combine", "dedup"})
                cfg.object[key] = wire::boolean(wire::bool_at(*config, key));
        }
        if (mode == "size")
            cfg.object["bytes"] = wire::number(config->uint_at("bytes").value_or(0));
        if (mode == "select" || mode == "range") {
            for (auto key : {"from", "until"})
                cfg.object[key] = wire::string(config->string_at(key));
        }
        if (mode == "select") {
            cfg.object["queryScope"] = wire::string("subject-definite-v2");
            for (auto key : {"query", "sender", "snapshot"})
                cfg.object[key] = wire::string(config->string_at(key));
            for (auto key : {"complete", "all", "children", "body"})
                cfg.object[key] = wire::boolean(wire::bool_at(*config, key));
            if (auto folders = config->at("folders")) {
                std::set<uint32_t> ids;
                for (auto& folder : folders->array) {
                    auto id = folder.uint_value().value_or(0);
                    if (!id || id > UINT32_MAX)
                        return fail("folder");
                    ids.insert(uint32_t(id));
                }
                auto list = wire::array();
                if (!wire::bool_at(cfg, "all"))
                    for (auto id : ids)
                        list.array.push_back(wire::number(id));
                cfg.object["folders"] = std::move(list);
            }
        }
        if ((merge && paths->array.size() < 2) || (!merge && paths->array.size() != 1))
            return fail("inputs");
        target = widen(req.string_at("output"));
        if (action != "folders" &&
            (!target.is_absolute() || _wcsicmp(target.extension().c_str(), L".pst") != 0))
            return fail("destination");
        auto scratch = action == "folders" ? fs::temp_directory_path() : target.parent_path();
        if (action != "folders") {
            if (!directory.open(scratch.wstring(), true))
                return fail("destination");
            // This guard belongs to preview/execute only. Preserve the plan
            // digest and the existing on-disk conversion/resume identity.
            if (action == "execute" && req.string_at("destinationId") != directory.id())
                return fail("plan.changed");
            if (action == "preview")
                out.object["destinationId"] = wire::string(directory.id());
            scratch = directory.path();
            if (!lease.acquire(scratch))
                return fail("volume.busy");
        }
        metadata = std::make_shared<Workspace>(scratch.wstring(), 32ull << 20);
        metadata->monitor_pressure = true;
        std::string clock = "UTC"; // Preserve existing non-calendar plan identities.
        if (action != "folders" &&
            (mode == "select" || mode == "year" || mode == "month" || mode == "range")) {
            if (GetDynamicTimeZoneInformation(&zone.emplace()) == TIME_ZONE_ID_INVALID)
                return fail("timezone");
            clock = calendar::identity(*zone);
            auto name = *zone->TimeZoneKeyName ? zone->TimeZoneKeyName : zone->StandardName;
            out.object["timeZone"] = wire::string(narrow(std::u16string(name, name + wcslen(name))));
        }
        plan.options = wire::encode(cfg) + "|" + clock + "|" + req.string_at("output") + "|" +
                       wire::encode(*paths);
        auto sources = wire::array();
        for (auto& path : paths->array) {
            auto i = refs.size();
            current = i;
            auto file =
                catalog.open(widen(path.text), [&](auto n, auto) { return tick("hash", i, n); });
            if (!file.ok())
                return file.error();
            refs.push_back(file.take());
            auto st = access(i, [&](auto& reader) -> Status {
                if (action == "folders")
                    return list_folders(reader.path());
                auto source =
                    archive::inspect(reader, scratch.wstring(),
                                     merge && wire::bool_at(cfg, "dedup"), check, i, metadata);
                if (!source.ok())
                    return source.error();
                if ((source.value().profile == ndb::FileProfile::kOst) !=
                    (cfg.string_at("mode") == "select"))
                    return fail("profile");
                plan.sources.push_back(source.take());
                return {};
            });
            if (!st.ok())
                return st.error();
            if (action == "folders")
                return 0;
            auto& src = plan.sources.back();
            auto row = wire::object();
            row.object = {{"items", wire::number(src.items.size())},
                          {"folders", wire::number(src.folders.size())},
                          {"unsupported", wire::number(src.unsupported)},
                          {"unknown", wire::number(src.unknown)},
                          {"search", wire::number(src.search)},
                          {"hash", wire::string(sha256_hex(src.hash))}};
            sources.array.push_back(row);
            out.object["sources"] = sources;
        }
        if (cfg.string_at("mode") == "select" && cfg.string_at("snapshot") != refs[0].snapshot)
            return fail("catalog.changed");
        auto st = choose(cfg);
        out.object["excluded"] = wire::number(excluded);
        out.object["selected"] = wire::number(selected);
        out.object["undated"] = wire::number(missing);
        out.object["unreadable"] = wire::number(unreadable);
        out.object["duplicates"] = wire::number(duplicates);
        out.object["fai"] = wire::number(associated);
        auto why = wire::object();
        for (auto& [k, n] : reasons)
            why.object[k] = wire::number(n);
        out.object["reasons"] = why;
        if (!st.ok())
            return st.error();
        auto named = name_volumes(cfg);
        if (!named.ok())
            return named.error();
        auto identity = archive::identity(plan);
        if (!identity.ok())
            return identity.error();
        for (size_t i = 0; i < plan.sources.size(); ++i) {
            auto all = plan.sources[i].items.size();
            auto skipped = all;
            for (auto& volume : plan.volumes) {
                auto& s = volume.selections[i];
                skipped -= s.items.size() + s.duplicates.size();
            }
            totals.push_back({all, skipped});
        }
        auto digest = sha256_hex(identity.value());
        out.object["digest"] = wire::string(digest);
        bool resume = wire::bool_at(req, "resume");
        uint64_t space = 0, peak = 0;
        auto list = wire::array();
        bool fresh = false;
        for (size_t i = 0; i < plan.volumes.size(); ++i) {
            const auto& file = destinations[i];
            bool work = fs::exists(file.wstring() + L".work");
            if (resume && i == 0 && !work)
                return fail("resume.missing");
            if (work && (!resume || fresh))
                return fail("collision", i + 1);
            if (!work) {
                fresh = true;
                for (auto suffix : {L"", L".report.json", L".items.jsonl", L".partial"})
                    if (fs::exists(file.wstring() + suffix))
                        return fail("collision", i + 1);
            }
            size_t count = 0;
            for (auto& s : plan.volumes[i].selections)
                count += s.items.size();
            if (!work || !fs::exists(file)) {
                space += sizes[i] + count * 1024 + 65536;
                peak = std::max(peak, 2 * sizes[i] + (16ull << 20));
            }
            auto row = wire::object();
            row.object = {{"label", wire::string(labels[i])},
                          {"name", wire::string(narrow(file.filename().u16string()))},
                          {"count", wire::number(count)},
                          {"size", wire::string(std::to_string(sizes[i]))}};
            list.array.push_back(row);
        }
        if (!directory.current())
            return fail("plan.changed");
        auto free = fs::space(directory.path()).available;
        out.object["volumes"] = std::move(list);
        out.object["space"] = wire::string(std::to_string(space + peak));
        out.object["available"] = wire::string(std::to_string(free));
        if (wire::encode(out).size() > gui::kMaxJsonBytes / 3) {
            out.object.erase("volumes");
            return fail("archive.preview_limit");
        }
        if (out.at("oversize"))
            return fail("archive.limit");
        if (free < space + peak)
            return fail("space");
        if (action == "preview") {
            if (beforeVolume)
                beforeVolume(0);
            return 0;
        }
        if (action != "execute" || req.string_at("digest") != digest)
            return fail("plan.changed");
        if (uncertain && !wire::bool_at(req, "confirmedOnly"))
            return fail("search.pending", uncertain);
        int code = 0;
        for (size_t i = 0; i < plan.volumes.size(); ++i) {
            if (beforeVolume)
                beforeVolume(static_cast<unsigned>(i + 1));
            auto path = destinations[i].wstring();
            auto start = tick("volume", 0, i + 1);
            if (!start.ok())
                return start.error();
            auto permit = tick("start", 0, i);
            if (!permit.ok())
                return permit.error();
            auto result =
                archive::write(plan, i, path, resume && fs::exists(path + L".work"), access, check);
            if (!result.ok())
                return result.error();
            auto report = gui::read_report(path + L".report.json");
            if (!report || report->string_at("source_sha256") != digest ||
                report->uint_at("exit_code") != result.value() ||
                report->string_at("status") != (result.value() ? "incomplete" : "complete") ||
                report->string_at("internal_verification") != "passed" ||
                report->uint_at("terminal") != out.object["volumes"].array[i].uint_at("count"))
                return fail("report");
            code = std::max(code, result.value());
            auto r = wire::object();
            const auto written = report->uint_at("converted_normal").value_or(0) +
                                 report->uint_at("converted_fai").value_or(0);
            auto count = report->uint_at("terminal").value_or(0);
            if (written > count || (!result.value() && written != count))
                return fail("report");
            if (!reconcile_volume(path, plan, i, written, totals))
                return fail("report");
            r.object = {{"written", wire::number(written)},
                        {"failed", wire::number(count - written)},
                        {"run", wire::string(report->string_at("run_id"))},
                        {"size", wire::string(std::to_string(fs::file_size(path)))},
                        {"status", wire::string(report->string_at("status"))}};
            out.object["results"].array.push_back(r);
            out.object["completed"] = wire::number(i + 1);
            out.object["published"] = wire::number(i + 1);
            // Send one reconciled receipt at a time. A lost final reply must
            // never require the host to infer publication from filenames.
            auto checkpoint = wire::object();
            checkpoint.object = {{"event", wire::string("progress")},
                                 {"phase", wire::string("volume")},
                                 {"source", wire::number(current + 1)},
                                 {"value", wire::string(std::to_string(i + 1))},
                                 {"digest", wire::string(digest)},
                                 {"completed", wire::number(i + 1)},
                                 {"receipt", std::move(r)},
                                 {"outcomes", outcomes()}};
            if (!emit(std::move(checkpoint)))
                return fail("canceled");
        }
        for (auto& summary : totals)
            if (summary.remaining())
                return fail("report");
        return code;
    }
};
} // namespace
int archive_worker(ArchiveCheckpoint checkpoint) {
    Job job;
    job.beforeVolume = checkpoint;
    int code = 1;
    try {
        std::string input;
        char buf[4096];
        DWORD n = 0;
        while (input.size() <= wire::kCommandBytes &&
               ReadFile(GetStdHandle(STD_INPUT_HANDLE), buf, sizeof buf, &n, nullptr) && n) {
            input.append(buf, n);
            if (input.find('\n') != input.npos)
                break;
        }
        auto end = input.find('\n');
        if (end != input.npos && end + 1 < input.size()) {
            job.out.object["event"] = wire::string("result");
            job.out.object["error"] = wire::string("canceled");
            job.out.object["exit"] = wire::number(4);
            emit(job.out);
            return 4;
        }
        auto request = gui::parse_json(input);
        if (!request || input.size() > wire::kCommandBytes)
            return 2;
        auto result = job.run(*request);
        if (result.ok())
            code = result.value();
        else {
            auto& e = result.error();
            job.out.object["error"] = wire::string(e.field);
            job.out.object["detail"] = wire::string(std::to_string(e.value));
            if (e.field == "canceled" || e.field == "browse.canceled")
                code = 4;
        }
    } catch (...) {
        job.out.object["error"] = wire::string("archive.io");
    }
    job.out.object["source"] = wire::number(job.current + 1);
    job.summarize();
    job.out.object["event"] = wire::string("result");
    job.out.object["exit"] = wire::number(code);
    if (!emit(job.out))
        return 1;
    return code;
}
} // namespace openmailstudio::cli
