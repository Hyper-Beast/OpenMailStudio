#include "browse_impl.h"

namespace openmailstudio::msg {
Result<MailSearchProgress>
BrowseSession::search_begin(uint64_t token, const std::string& text, uint32_t folder,
                            bool include_body, bool subfolders, const SearchCriteria& criteria,
                            const std::function<bool(uint32_t)>& eligible) {
    auto stable = check_source();
    if (!stable.ok())
        return stable.error();
    if (!token || token <= impl_->search.progress.token)
        return failure("search.stale");
    Impl::Search search;
    if (!text.empty() || criteria.empty()) {
        auto query = MailQuery::parse(text);
        if (!query.ok())
            return query.error();
        search.query = query.take();
    }
    search.criteria = criteria;
    for (size_t i = 0; i < criteria.fields.size(); ++i)
        if (!criteria.fields[i].empty()) {
            auto q = MailQuery::parse(criteria.fields[i]);
            if (!q.ok())
                return q.error();
            search.fields[i] = q.take();
        }
    if (criteria.subject_or_body) {
        if (!search.fields[Subject].size() || search.fields[Body].size())
            return failure("search.fields");
        search.fields[Body] = search.fields[Subject];
    }
    if (folder && std::none_of(impl_->folders.begin(), impl_->folders.end(),
                               [&](const auto& value) { return value.nid == folder; }))
        return failure("browse.missing_folder");
    search.folder = folder;
    if (folder) {
        search.scope.insert(folder);
        if (subfolders) {
            std::multimap<uint32_t, uint32_t> children;
            for (const auto& f : impl_->folders)
                children.emplace(f.parent, f.nid);
            std::vector<uint32_t> todo{folder};
            while (!todo.empty()) {
                auto [it, end] = children.equal_range(todo.back());
                todo.pop_back();
                for (; it != end; ++it)
                    if (search.scope.insert(it->second).second)
                        todo.push_back(it->second);
            }
        }
    }
    search.include_body = include_body;
    search.progress.token = token;
    // Snapshot only eligible IDs once. Rebuilding and sorting the entire NBT for
    // each 50 ms search step costs quadratic work in a mailbox with many items.
    for (const auto& [scope, ids] : impl_->items) {
        if (scope.second || !search.contains(scope.first))
            continue;
        for (auto nid : ids)
            if (impl_->visible(nid) && (!eligible || eligible(nid)))
                search.candidates.push_back(nid);
    }
    std::sort(search.candidates.begin(), search.candidates.end());
    search.progress.total = search.candidates.size();
    search.progress.finished = search.progress.total == 0;
    impl_->search = std::move(search);
    return impl_->search.progress;
}
Result<MailSearchProgress> BrowseSession::search_step(uint64_t token, BrowseCancel cancel) {
    auto stable = check_source();
    if (!stable.ok())
        return stable.error();
    auto& s = impl_->search;
    if (!token || token != s.progress.token)
        return failure("search.stale");
    struct ScanScope {
        bool& flag;
        explicit ScanScope(bool& f) : flag(f) { flag = true; }
        ~ScanScope() { flag = false; }
    } scanning(impl_->scanning);
    auto start = std::chrono::steady_clock::now();
    size_t batch = 0;
    struct Row {
        size_t index;
        uint32_t nid;
        Impl::Hits hits;
        bool eligible = true, complete = true;
        size_t bytes = 0;
        const BodyText* cached = nullptr;
        std::optional<Result<BodyText>> ready;
        std::future<search_decode::Decoded> job;
        Impl::Findings findings;
        Row(size_t i, uint32_t n, const Impl::Search& s) : index(i), nid(n), hits{s, {}, {}} {}
    };
    std::deque<Row> pending;
    auto abort = std::make_shared<std::atomic_bool>(false);
    struct Drain {
        std::deque<Row>& rows;
        std::atomic_bool& abort;
        ~Drain() {
            abort.store(true, std::memory_order_relaxed);
            for (auto& r : rows)
                if (r.job.valid())
                    r.job.wait();
        }
    } drain{pending, *abort};
    size_t look = s.cursor, queued = 0;
    auto finish = [&](Row& row) -> Status {
        Impl::FindingScope diagnostics(*impl_, row.findings);
        auto& hits = row.hits;
        std::optional<std::pair<size_t, size_t>> excerpt;
        bool possible = false;
        if (row.job.valid()) {
            // Never call the search owner's cancellation callback from another thread.
            while (row.job.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready)
                if (canceled(cancel))
                    return failure("browse.canceled");
            auto decoded = row.job.get();
            impl_->metrics.search_decode_us += decoded.us;
            row.ready = std::move(decoded.body);
        }
        if (canceled(cancel))
            return failure("browse.canceled");
        if (row.ready && !row.ready->ok()) {
            row.complete = false;
            impl_->search_finding("search.body." + row.ready->error().field);
            if (row.ready->error().field == "body.codepage_strict")
                impl_->search_finding("search.codepage." +
                                      std::to_string(row.ready->error().value));
        } else if (row.cached || row.ready) {
            BodyText scratch;
            if (row.ready)
                scratch = row.ready->take();
            const auto& projection =
                row.cached && !row.ready ? *row.cached : impl_->keep_text(row.nid, scratch);
            row.complete &= projection.complete;
            if (projection.encapsulated_html)
                impl_->search_finding(projection.complete ? "search.rtf_html.complete"
                                                          : "search.rtf_html.partial");
            if (!projection.complete) {
                impl_->search_finding("search.body.incomplete");
                for (unsigned n = 0; n < static_cast<unsigned>(BodyGap::count); ++n)
                    if (projection.gaps & (1u << n))
                        impl_->search_finding(std::string("search.partial.") + body_gap_names[n]);
            }
            if (s.include_body && !hits.general_match())
                excerpt = s.query.field(projection.text, hits.general);
            if (!hits.match(Body)) {
                auto hit = s.fields[Body].field(projection.text, hits.terms[Body]);
                if (!excerpt)
                    excerpt = hit;
            }
            if (!s.criteria.definite_only && !projection.possible.empty() &&
                ((s.include_body && !hits.general_match()) || !hits.match(Body))) {
                std::optional<std::pair<size_t, size_t>> uncertain;
                if (s.include_body && !hits.general_match())
                    uncertain = s.query.field(projection.possible, hits.general);
                if (!hits.match(Body)) {
                    auto other = s.fields[Body].field(projection.possible, hits.terms[Body]);
                    if (!uncertain)
                        uncertain = other;
                }
                if (uncertain) {
                    excerpt = uncertain;
                    possible = true;
                }
            }
        }
        if (canceled(cancel))
            return failure("browse.canceled");
        if (row.eligible && hits.general_match() && hits.match(Body)) {
            s.results.push_back(row.nid);
            // A literal match in the visible text is conclusive even if another
            // part of the body could not be projected. Uncertain misses stay counted.
            if (s.criteria.definite_only)
                row.complete = true;
            else if (excerpt)
                s.excerpts.emplace(
                    row.nid, Impl::Search::HitOffset{excerpt->first, excerpt->second, possible});
        }
        for (const auto& [code, n] : row.findings) {
            auto& dest = impl_->metrics.search_findings;
            if (dest.size() < 64 || dest.count(code))
                dest[code] += n;
        }
        if (!row.complete)
            ++s.progress.incomplete;
        ++s.progress.scanned;
        s.cursor = row.index + 1;
        ++batch;
        return {};
    };
    for (;;) {
        if (canceled(cancel))
            return failure("browse.canceled");
        const bool stopping =
            look == s.candidates.size() || batch + pending.size() >= 2048 ||
            ((batch || !pending.empty()) &&
             std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(50));
        if (!pending.empty() &&
            (stopping || pending.size() >= (std::max)(4u, impl_->decode_threads) ||
             queued >= viewer_limits::search_inflight || !pending.front().job.valid() ||
             pending.front().job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
            auto status = finish(pending.front());
            if (!status.ok())
                return status.error();
            queued -= pending.front().bytes;
            pending.pop_front();
            if (!s.progress.matches && !s.results.empty())
                break;
            continue;
        }
        if (stopping) {
            if (pending.empty())
                s.cursor = look;
            break;
        }
        const auto index = look++;
        const auto nid = s.candidates[index];
        Impl::SearchPc pin{nid};
        struct PinScope {
            Impl& impl;
            PinScope(Impl& i, Impl::SearchPc& pin, bool reuse) : impl(i) {
                impl.active_pc = reuse ? &pin : nullptr;
            }
            ~PinScope() { impl.active_pc = nullptr; }
        } pin_scope(*impl_, pin, s.include_body || s.fields[Body].size() || s.criteria.metadata());
        const auto& c = s.criteria;
        auto& work = pending.emplace_back(index, nid, s);
        Impl::FindingScope diagnostics(*impl_, work.findings);
        auto& hits = work.hits;
        auto& complete = work.complete;
        auto& eligible = work.eligible;
        if (c.metadata()) {
            ListKey key;
            SearchProperties extra;
            auto row = impl_->read_item(nid, false, cancel, &key, 0,
                                        c.sent.active() || c.expires.active() ||
                                                c.modified.active() || c.sensitivity
                                            ? &extra
                                            : nullptr);
            if (!row.ok() || row.value().state != "ok") {
                eligible = complete = false;
                impl_->search_finding("search.metadata");
            } else {
                eligible = (!c.read || c.read == key.read) &&
                           (!c.flagged || *c.flagged == (key.flag == 2)) &&
                           (!c.importance || *c.importance == key.importance) &&
                           (!c.sensitivity || *c.sensitivity == extra.sensitivity) &&
                           c.size.accepts(key.size) && c.date.accepts(date_ms(key.date)) &&
                           c.sent.accepts(date_ms(extra.sent)) &&
                           c.modified.accepts(date_ms(extra.modified)) &&
                           c.expires.accepts(date_ms(extra.expires));
                if (eligible && c.attachment) {
                    auto status = impl_->resolve_attachment(key, cancel);
                    if (!status.ok())
                        return status.error();
                    if (!key.attachment.has_value())
                        complete = false;
                    eligible = c.attachment == key.attachment;
                }
            }
        }
        if (eligible && (s.query.size() || !hits.match(Subject) || !hits.match(From) ||
                         !hits.match(To) || !hits.match(Cc) || !hits.match(Bcc))) {
            unsigned requested = 0;
            for (auto f : {Subject, From, To, Cc, Bcc})
                if (s.fields[f].size())
                    requested |= SearchHeaderCache::bit(f);
            const bool ordinary = s.query.size() && !requested;
            const bool single = !s.query.size() && requested && !(requested & (requested - 1));
            SearchHeaderCache::Capture fields;
            Status read;
            if (!impl_->headerCache.probe(nid, hits)) {
                if ((ordinary || single) && impl_->headerCache.accepting())
                    hits.capture = &fields;
                read = impl_->search_headers(nid, hits, complete, cancel);
                if (hits.capture && read.ok() && complete && !canceled(cancel)) {
                    unsigned scope = ordinary ? SearchHeaderCache::all : requested;
                    bool exhausted = ordinary ? !hits.general_match() : false;
                    if (single)
                        for (auto f : {Subject, From, To, Cc, Bcc})
                            if (!hits.match(f))
                                exhausted = true;
                    unsigned covered = exhausted ? scope : 0;
                    if (single && (requested & (SearchHeaderCache::bit(Subject) |
                                                SearchHeaderCache::bit(From))))
                        covered = scope;
                    if (fields.unknown_role)
                        covered &= ~SearchHeaderCache::roles;
                    impl_->headerCache.remember(nid, fields, scope, covered);
                }
                hits.capture = nullptr;
            } else
                ++impl_->metrics.header_cache_hits;
            if (!read.ok()) {
                complete = false;
                impl_->search_finding(read.error().field);
            }
            eligible = (hits.match(Subject) || s.criteria.subject_or_body) && hits.match(From) &&
                       hits.match(To) && hits.match(Cc) && hits.match(Bcc) &&
                       (hits.general_match() || s.include_body);
        }
        if (eligible && !hits.match(AttachmentName)) {
            auto ref = impl_->index.nodes.node(nid);
            BrowseItem names;
            if (!ref.ok() || !impl_->attachment_metadata(ref.value(), names, cancel).ok())
                complete = false;
            for (const auto& a : names.attachments)
                if (!a.hidden) {
                    hits.field(AttachmentName, a.name);
                    complete &= a.state == "ok";
                }
            complete &= names.attachments_state == "ok";
            eligible = hits.match(AttachmentName);
        }
        if (eligible && (!hits.match(Body) || (!hits.general_match() && s.include_body))) {
            if (auto it = impl_->body_cache.find(nid); it != impl_->body_cache.end()) {
                ++impl_->metrics.body_cache_hits;
                work.cached = &it->second;
            } else {
                SearchTimer timer(&impl_->metrics.search_body_us);
                auto packet = impl_->acquire_body(nid, kBodyInputBytes, cancel, true);
                if (!packet.ok())
                    work.ready = Result<BodyText>(packet.error());
                else {
                    auto input = packet.take();
                    if (input.parts.empty() ||
                        (input.parts.size() == 1 && input.parts[0].kind == BodyKind::plain &&
                         input.bytes() < 4096)) {
                        SearchTimer parse(&impl_->metrics.search_decode_us);
                        work.ready = input.decode(true, cancel);
                    } else {
                        // Drain before admission: increasing the single-body ceiling must
                        // not multiply the queued input budget. One acquisition is staged
                        // on this reader thread, separately from the submitted-byte bound.
                        while (pending.size() > 1 &&
                               queued > viewer_limits::search_inflight - input.bytes()) {
                            auto status = finish(pending.front());
                            if (!status.ok())
                                return status.error();
                            queued -= pending.front().bytes;
                            pending.pop_front();
                        }
                        if (!impl_->decoder)
                            impl_->decoder =
                                std::make_unique<search_decode::Pool>(impl_->decode_threads);
                        work.bytes = input.bytes();
                        queued += work.bytes;
                        impl_->metrics.parallel_peak_bytes =
                            std::max<uint64_t>(impl_->metrics.parallel_peak_bytes, queued);
                        ++impl_->metrics.parallel_bodies;
                        work.job = impl_->decoder->submit(std::move(input), abort);
                    }
                }
            }
        }
    }
    s.progress.matches = s.results.size();
    s.progress.finished = s.progress.scanned == s.progress.total;
    return s.progress;
}
Result<std::vector<uint32_t>> BrowseSession::take_selection(uint64_t token) {
    auto& s = impl_->search;
    if (!s.criteria.definite_only || s.progress.token != token || !s.progress.finished ||
        s.progress.scanned != s.progress.total || s.results.size() != s.progress.matches)
        return failure("search.pending");
    auto stable = check_source();
    if (!stable.ok())
        return stable.error();
    return std::move(s.results);
}
Result<BrowsePage> BrowseSession::search_page(uint64_t token, uint64_t offset, size_t count,
                                              BrowseCancel cancel, std::optional<ListView> view,
                                              std::optional<size_t> through, uint32_t anchor) {
    auto stable = check_source();
    if (!stable.ok())
        return stable.error();
    const auto& s = impl_->search;
    if (!token || token != s.progress.token)
        return failure("search.stale");
    auto limit = through.value_or(s.results.size());
    if (!count || count > kBrowsePageSize || limit > s.results.size() || offset > limit)
        return failure("search.page_range");
    BrowsePage page;
    if (view) {
        if (!view->valid())
            return failure("browse.list_view");
        auto ordered = impl_->ordered_page(std::span(s.results).first(limit), s.folder, false,
                                           token, offset, count, cancel, *view, anchor);
        if (!ordered.ok())
            return ordered.error();
        page = ordered.take();
    } else {
        page.total = limit;
        page.offset = offset;
        for (size_t i = static_cast<size_t>(offset); i < limit && page.items.size() < count; ++i) {
            auto item = impl_->summary(s.results[i], cancel);
            if (!item.ok())
                return item.error();
            page.items.push_back(item.take());
        }
    }
    for (auto& item : page.items) {
        auto hit = s.excerpts.find(item.nid);
        if (hit == s.excerpts.end()) {
            // The worker may have matched an SMTP address, Cc, Bcc or a filename that
            // is absent from the three summary lines. Fetch context for the visible page only.
            auto shown = [&](SearchField f, const std::string& t) {
                std::vector<bool> a, b;
                return s.query.field(t, a).has_value() || s.fields[f].field(t, b).has_value();
            };
            if (shown(Subject, item.subject) || shown(From, item.sender) ||
                shown(To, item.recipients))
                continue;
            if (s.fields[AttachmentName].size()) {
                auto ref = impl_->index.nodes.node(item.nid);
                BrowseItem files;
                if (ref.ok() && impl_->attachment_metadata(ref.value(), files, cancel).ok())
                    for (const auto& f : files.attachments)
                        if (!f.hidden) {
                            std::vector<bool> terms;
                            if (auto m = s.fields[AttachmentName].field(f.name, terms)) {
                                item.match_excerpt =
                                    snippet(f.name, m->first, m->second, AttachmentName);
                                break;
                            }
                        }
            }
            if (!item.match_excerpt &&
                (s.query.size() || s.fields[Subject].size() || s.fields[From].size() ||
                 s.fields[To].size() || s.fields[Cc].size() || s.fields[Bcc].size())) {
                Impl::Hits headers{s, {}, {}};
                headers.page_excerpt = &item.match_excerpt;
                bool complete = true;
                Impl::Findings local;
                Impl::FindingScope scope(*impl_, local);
                if (!impl_->headerCache.probe(item.nid, headers) && !item.match_excerpt)
                    (void)impl_->search_headers(item.nid, headers, complete, cancel);
            }
            if (canceled(cancel))
                return failure("browse.canceled");
            continue;
        }
        BodyText scratch;
        auto body = impl_->search_text(item.nid, cancel, scratch);
        if (!body.ok())
            return body.error();
        const auto [pos, len, possible] = hit->second;
        const auto& t = possible ? body.value()->possible : body.value()->text;
        if (pos > t.size() || len > t.size() - pos)
            return failure("search.excerpt_range");
        item.match_excerpt = snippet(t, pos, len, Body, possible);
    }
    return page;
}
} // namespace openmailstudio::msg
