#pragma once
#include <algorithm>

#include "openmailstudio/msg/browse.h"

#include "../gui/browse_protocol.h"
#include "browse_reply.h"
#include "center_export.h"
#include "center_filter.h"
#include "center_index.h"

namespace openmailstudio::cli {
class AttachmentCenter {
    uint64_t job = 0, transfer = 0, next = 0;
    msg::CenterPage progress;
    std::string state;
    CenterIndex entries;
    CenterBatch batch;
    CenterFilter filter;
    std::map<uint32_t, uint32_t> parents;
    std::map<uint32_t, std::string> folders;
    std::map<std::string, size_t> counts;
    std::vector<uint32_t> matches;
    std::vector<bool> selected;
    uint32_t first_selected = 0;
    struct Totals {
        uint64_t n = 0, supported = 0, unknown = 0, volume = 0;
    };
    std::optional<Totals> totals;
    uint64_t revision = 0, selection = 0;
    std::string sort;
    bool descending = false;
    void include(uint32_t key, const msg::CenterEntry& e) {
        if (filter.accepts(e, parents, counts))
            matches.push_back(key);
    }
    void reorder(size_t sorted = 0) {
        if (sort.empty() || sort == "order") {
            if (descending)
                std::sort(matches.begin(), matches.end(), std::greater<>());
            else if (!std::is_sorted(matches.begin(), matches.end()))
                std::sort(matches.begin(), matches.end());
            return;
        }
        auto compare = [&](uint32_t l, uint32_t r) {
            auto a = entries[l - 1], b = entries[r - 1];
            auto cmp = [&](auto&& x, auto&& y) {
                return x == y ? l < r : descending ? x > y : x < y;
            };
            if (sort == "size")
                return a.file.size_known == b.file.size_known ? cmp(a.file.size, b.file.size)
                                                              : a.file.size_known;
            if (sort == "date")
                return cmp(a.date, b.date);
            if (sort == "folder")
                return cmp(folders.at(a.folder), folders.at(b.folder));
            if (sort == "sender")
                return cmp(a.address, b.address);
            if (sort == "subject")
                return cmp(a.subject, b.subject);
            if (sort == "type")
                return cmp(CenterFilter::extension(a.file.name),
                           CenterFilter::extension(b.file.name));
            return cmp(CenterFilter::lower(a.file.name), CenterFilter::lower(b.file.name));
        };
        auto middle = matches.begin() + sorted;
        if (middle == matches.end())
            return;
        std::sort(middle, matches.end(), compare);
        if (sorted)
            std::inplace_merge(matches.begin(), middle, matches.end(), compare);
    }
    gui::Json row(uint32_t key) const {
        using namespace gui::browse;
        auto e = entries[key - 1];
        auto& a = e.file;
        auto j = object();
        const auto outcome = key <= batch.outcomes.size() ? batch.outcomes[key - 1] : CenterBatch::unprocessed;
        const auto issue = a.size_known && a.size > msg::kBrowseAttachmentBytes ? "oversize"
                           : a.state == "unavailable"                           ? "unavailable"
                           : !e.supported()                                     ? "unsupported"
                           : outcome == CenterBatch::readError                   ? "readErrors"
                           : outcome == CenterBatch::writeError                  ? "writeErrors"
                                                                                : "";
        j.object = {{"key", number(key)},
                    {"name", string(a.name)},
                    {"address", string(e.address)},
                    {"subject", string(e.subject)},
                    {"issue", string(issue)},
                    {"folder", string(folders.at(e.folder))},
                    {"type", string(CenterFilter::extension(a.name))},
                    {"size", number(a.size)},
                    {"known", boolean(a.size_known)},
                    {"date", string(std::to_string(e.date))},
                    {"supported", boolean(e.supported())},
                    {"oversize", boolean(a.size_known && a.size > msg::kBrowseAttachmentBytes)},
                    {"selected", boolean(selected[key - 1])},
                    {"state", string(a.state)},
                    {"conflict", boolean(a.metadata_conflict)},
                    {"fallback", boolean(a.name_from_row || a.mime_from_row)}};
        if (key <= batch.duplicate_of.size() && batch.duplicate_of[key - 1]) {
            auto kept = batch.duplicate_of[key - 1];
            auto original = entries[kept - 1];
            j.object["duplicate"] = string(folders.at(original.folder) + " / " +
                                           original.file.name + " #" + std::to_string(kept));
        }
        return j;
    }
    util::SharedBytes transfer_bytes;

  public:
    void cancel_reply(BrowseReply& reply) {
        // A batch action may already have published files or acquired a directory.
        // Stop outstanding work and return the final counters, including CSV rollback.
        if (reply.status == "ok" && reply.data.uint_at("batch")) {
            batch.close();
            batch.report(reply.data);
        } else {
            reply.error("browse.canceled");
        }
    }
    void refresh_permissions() { totals.reset(); }
    void reset() { *this = AttachmentCenter{}; }
    uint64_t scanned() const { return progress.scanned; }
    std::string execute(msg::BrowseSession& session, const gui::browse::Request& r, gui::Json& data,
                        msg::BrowseCancel cancel, uint64_t budget) {
        using namespace gui::browse;
        const auto& q = r.args;
        auto action = q.string_at("action");
        if (batch.active() && action != "advance" && action != "stop" && action != "page" &&
            action != "release")
            return "center.busy";
        if (session.recovery() || session.index_preview())
            return "center.unsupported";
        if (action == "start") {
            CenterFilter initial;
            if (auto options = q.at("filter"); options && !initial.configure(*options))
                return "center.filter";
            reset();
            filter = std::move(initial);
            sort = q.string_at("sort");
            descending = bool_at(q, "descending");
            job = r.id;
            revision = selection = job;
            for (auto& f : session.folders()) {
                parents[f.nid] = f.parent;
                folders[f.nid] = f.name;
            }
            entries.open(std::min<uint64_t>(128ull << 20, budget / 8));
            state = "running";
            if (auto target = q.at("workspaceHit")) {
                const auto folder = target->uint_at("folder").value_or(0);
                const auto message = target->uint_at("message").value_or(0);
                const auto part = target->uint_at("part").value_or(0);
                if (!r.workspace || !folder || folder > UINT32_MAX || !message ||
                    message > UINT32_MAX || !part || part > UINT32_MAX ||
                    !folders.contains(static_cast<uint32_t>(folder)))
                    return "center.stale";
                auto entry = session.center_entry(static_cast<uint32_t>(folder),
                                                  static_cast<uint32_t>(message),
                                                  static_cast<uint32_t>(part), cancel);
                if (!entry.ok())
                    return entry.error().field;
                if (!entries.append(entry.value()))
                    return "center.resource_limit";
                selected.push_back(false);
                matches.push_back(1);
                progress.scanned = 1;
                progress.done = true;
                state = "complete";
            }
        } else if (!job || q.uint_at("job") != job)
            return "center.stale";
        auto& d = data.object;
        auto key = q.uint_at("key").value_or(0);
        if (action == "begin") {
            if (q.uint_at("selection") != selection)
                return "center.stale";
            CenterBatch next_batch;
            if (!next_batch.begin(r.id, q, entries, selected))
                return "center.destination";
            if (q.string_at("mode") == "csv") {
                next_batch.outcomes = std::move(batch.outcomes);
                next_batch.duplicate_of = std::move(batch.duplicate_of);
            }
            batch = std::move(next_batch);
            batch.report(data);
        } else if (action == "advance" || action == "stop") {
            if (!batch.step(q, entries, selected, folders, session, cancel))
                return "center.stale";
            batch.report(data);
        } else if (action == "start" || action == "step") {
            if (state == "running") {
                auto page = session.center_step(action == "start", cancel);
                if (!page.ok()) {
                    if (page.error().field == "browse.canceled")
                        state = "canceled";
                    return page.error().field;
                }
                progress = page.take();
                const auto previous_matches = matches.size();
                for (auto& file : progress.files) {
                    if (!entries.append(file)) {
                        state = "capacity";
                        session.center_release();
                        break;
                    }
                    selected.push_back(false);
                    include(uint32_t(entries.size()), file);
                }
                if (progress.resolved_addresses) {
                    // Publish only after all folders have been checked for conflicting identities.
                    entries.resolve(progress);
                    revision = r.id;
                    if (!filter.sender.empty()) {
                        matches.clear();
                        counts.clear();
                        for (uint32_t k = 1; k <= entries.size(); ++k)
                            include(k, entries[k - 1]);
                    }
                    if (!sort.empty())
                        reorder(sort == "sender" || !filter.sender.empty() ? 0 : previous_matches);
                } else if (!progress.files.empty()) {
                    revision = r.id;
                    if (!sort.empty() && previous_matches != matches.size())
                        reorder(previous_matches);
                }
                progress.files.clear();
                if (progress.done && state == "running")
                    state = progress.unreadable ? "partial" : "complete";
            }
        } else if (action == "query" || action == "sort") {
            if (action == "query") {
                CenterFilter next_filter;
                if (!q.at("filter") || !next_filter.configure(*q.at("filter")))
                    return "center.filter";
                filter = std::move(next_filter);
                matches.clear();
                counts.clear();
                for (uint32_t k = 1; k <= entries.size(); ++k)
                    include(k, entries[k - 1]);
                std::fill(selected.begin(), selected.end(), false);
                totals = Totals{};
                selection = r.id;
            }
            sort = q.string_at("sort");
            descending = bool_at(q, "descending");
            reorder();
            revision = r.id;
        } else if (action == "select" || action == "page") {
            if (q.uint_at("revision") != revision)
                return "center.stale";
            if (action == "select") {
                auto mode = q.string_at("mode");
                if (mode == "all" || mode == "none") {
                    const auto through = q.uint_at("through").value_or(entries.size());
                    if (through > entries.size())
                        return "center.stale";
                    for (auto k : matches)
                        selected[k - 1] = mode == "all" && k <= through;
                } else if (mode == "range") {
                    auto anchor = q.uint_at("anchor").value_or(0);
                    auto a = std::find(matches.begin(), matches.end(), anchor);
                    auto b = std::find(matches.begin(), matches.end(), key);
                    if (a == matches.end() || b == matches.end())
                        return "center.key";
                    if (b < a)
                        std::swap(a, b);
                    if (!bool_at(q, "add"))
                        std::fill(selected.begin(), selected.end(), false);
                    for (; a <= b; ++a)
                        selected[*a - 1] = true;
                } else if (key && key <= selected.size() &&
                           std::find(matches.begin(), matches.end(), key) != matches.end()) {
                    if (mode == "only")
                        std::fill(selected.begin(), selected.end(), false);
                    selected[key - 1] = !selected[key - 1];
                } else
                    return "center.key";
                totals.reset();
                selection = r.id;
            }
        } else if (action == "release") {
            session.center_release();
            state = "released";
        } else if (action == "cancel") {
            session.center_release();
            if (state == "running")
                state = "canceled";
        } else if (action == "open_chunk" || action == "open" || action == "save_as" ||
                   action == "locate") {
            if (!key || key > entries.size())
                return "center.key";
            auto file = entries[key - 1];
            if (file.file.method == 5) {
                auto safe = center_io::Path(center_io::leaf(file, "{name}")).u8string();
                file.file.name.assign(safe.begin(), safe.end());
            }
            if (action == "locate") {
                d["nid"] = number(file.message);
                d["folder"] = number(file.folder);
            } else if (action == "open" || action == "save_as") {
                if (!file.supported())
                    return "browse.unavailable";
                d["name"] = string(file.file.name);
                d["key"] = number(key);
            } else {
                if (!file.supported())
                    return "browse.unavailable";
                auto offset = q.uint_at("offset").value_or(0);
                if (!offset) {
                    transfer_bytes.reset();
                    auto loaded = center_io::content(session, file, cancel);
                    if (!loaded.ok())
                        return loaded.error().field;
                    transfer_bytes = loaded.take();
                    transfer = key;
                    next = 0;
                }
                if (!transfer_bytes || key != transfer || offset != next)
                    return "center.stale";
                d["name"] = string(file.file.name);
                d["key"] = number(key);
                auto total = transfer_bytes->size();
                auto size = std::min<uint64_t>(kAttachmentChunk, total - offset);
                std::vector<uint8_t> bytes(size);
                if (size && !transfer_bytes->read_at(offset, bytes.data(), size).ok()) {
                    transfer_bytes.reset();
                    return "center.read";
                }
                d["hex"] = string(chunk_hex(bytes));
                d["total"] = number(total);
                d["offset"] = number(offset);
                next += size;
                if (next == total)
                    transfer_bytes.reset();
            }
        } else
            return "center.action";
        d["action"] = string(action);
        d["revision"] = number(revision);
        d["selection"] = number(selection);
        d["matches"] = number(matches.size());
        if (action == "page" || action == "select" || action == "query" || action == "sort" ||
            action == "step" || action == "start" || action == "cancel") {
            auto histogram = object();
            for (auto& [id, n] : counts)
                histogram.object[id] = number(n);
            d["counts"] = std::move(histogram);
            if (!totals) {
                Totals sum;
                auto& [n, supported, unknown, volume] = sum;
                for (size_t i = 0; i < selected.size(); ++i)
                    if (selected[i]) {
                        auto e = entries[i];
                        if (!n)
                            first_selected = uint32_t(i + 1);
                        ++n;
                        if (e.supported())
                            ++supported;
                        if (!e.file.size_known)
                            ++unknown;
                        else
                            volume += e.file.size;
                    }
                totals = sum;
            }
            const auto& [n, supported, unknown, volume] = *totals;
            d["selected"] = number(n);
            d["single"] = number(n == 1 ? first_selected : 0);
            if (n) {
                d["sample"] = row(first_selected);
                auto entry = entries[first_selected - 1];
                auto name = center_io::Path(center_io::leaf(entry, "{subject}_{name}")).u8string();
                d["sample"].object["subjectName"] = string(std::string(name.begin(), name.end()));
            }
            d["supported"] = number(supported);
            d["unknown"] = number(unknown);
            d["volume"] = number(volume);
            auto rows = array();
            auto offset = std::min<uint64_t>(matches.size(), q.uint_at("offset").value_or(0));
            size_t bytes = 0;
            for (auto i = offset; i < matches.size() && i < offset + 64; ++i) {
                auto item = row(matches[i]);
                if (r.workspace) {
                    const auto& e = entries[matches[i] - 1];
                    item.object["folderId"] = number(e.folder);
                    item.object["messageId"] = number(e.message);
                    item.object["partId"] = number(e.file.nid);
                }
                bytes += encode(item).size();
                if (bytes > 800 * 1024)
                    break;
                rows.array.push_back(std::move(item));
            }
            d["offset"] = number(offset);
            d["next"] = number(offset + rows.array.size());
            d["rows"] = std::move(rows);
        }
        d["job"] = number(job);
        d["state"] = string(state);
        d["eligible"] = number(progress.eligible);
        d["scanned"] = number(progress.scanned);
        d["bad"] = number(progress.unreadable);
        d["found"] = number(entries.size());
        d["resident"] = number(entries.resident());
        d["scratch"] = number(entries.disk());
        if (action == "release")
            reset();
        return {};
    }
};
} // namespace openmailstudio::cli
