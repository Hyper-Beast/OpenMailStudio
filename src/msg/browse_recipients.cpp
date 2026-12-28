#include "browse_impl.h"
#include "eml_address_resolution.h"

namespace openmailstudio::msg {
// Select names/addresses from the Recipient Table, never attachment PCs or payloads.
Status BrowseSession::Impl::recipient_fields(uint32_t nid, uint32_t cp, Hits* hits, Roster* detail,
                                             bool& complete, BrowseCancel cancel) {
    if (!hits && !detail)
        return failure("browse.recipient_request");
    if (hits)
        ++metrics.recipient_table_reads;
    auto ref = index.nodes.node(nid);
    if (!ref.ok())
        return ref.error();
    ndb::FailureLog failures(8);
    ndb::BlockReadCounters counts;
    Blocks blocks(*this, counts, failures, cancel);
    ltp::SubnodeStats subnodes;
    // [MS-PST] 2.4.5.3: per-message Recipient Table is subnode 0x692.
    auto recipient = ltp::find_subnode(ref.value().bid_sub, 0x692, blocks, subnodes, failures);
    if (!recipient.ok() && (!ref.value().bid_sub || (recipient.error().field == "SLENTRY.nid" &&
                                                     failures.failures().empty())))
        return {};
    if (!recipient.ok())
        return recipient.error();
    ltp::NodeHeap heap;
    ltp::LtpHeapCounters heaps;
    ltp::DataTreeCounters trees;
    std::map<std::string, uint64_t> errors;
    util::ByteBudget budget(kBrowseNodeBudget);
    const auto& table_ref = recipient.value();
    auto opened = ltp::open_node(blocks, index.profile, table_ref.nid, table_ref.bid_data, heap,
                                 heaps, trees, errors, nullptr, failures, &budget);
    if (opened != ltp::NodeOpen::kOk || !heap.source ||
        heap.header.b_client_sig != ltp::kClientSigTc)
        return failure("search.recipient_table");
    auto table = ltp::read_tc(heap.header, *heap.source);
    if (!table.ok())
        return table.error();
    ltp::BthStats bth;
    std::vector<ltp::TcRowId> rows;
    auto walked = ltp::walk_tc_row_index(
        table.value(), index.profile, *heap.source,
        [&](const ltp::TcRowId& row) {
            if (canceled(cancel) || rows.size() == 262144u) {
                complete = false;
                return false;
            }
            rows.push_back(row);
            return true;
        },
        bth, failures);
    if (!walked.ok())
        return walked;
    complete &= !bth.stopped_early && !bth.skipped_records && !bth.trailing_bytes;
    std::vector<std::vector<uint8_t>> matrix;
    size_t matrix_bytes = 0;
    auto copy_matrix = [&](util::ByteView bytes) -> bool {
        if (bytes.size() > kBrowseNodeBudget - matrix_bytes)
            return false;
        matrix_bytes += bytes.size();
        matrix.emplace_back(bytes.data(), bytes.data() + bytes.size());
        return true;
    };
    auto hnid = table.value().info.hnid_rows;
    if (hnid && ltp::hid_type(hnid) == ltp::kHidTypeHid) {
        auto bytes = heap.source->heap(hnid);
        if (!bytes.ok())
            return bytes.error();
        if (!copy_matrix(bytes.value()))
            return failure("search.recipient_limit");
    } else if (hnid) {
        auto sub = ltp::find_subnode(table_ref.bid_sub, hnid, blocks, subnodes, failures);
        if (!sub.ok())
            return sub.error();
        auto data = ltp::read_data_tree(blocks, sub.value().bid_data, index.profile, trees,
                                        failures, &budget);
        if (!data.ok())
            return data.error();
        for (const auto& fragment : data.value())
            if (!copy_matrix(fragment.block.heap_node()))
                return failure("search.recipient_limit");
    }
    ltp::NodeValueSource values(*heap.source, table_ref.bid_sub, index.profile, blocks, subnodes,
                                trees, failures);
    const auto row_size = ltp::tc_row_size(table.value().info);
    if (!row_size && !rows.empty())
        return failure("search.recipient_matrix");
    const auto capacity = row_size ? ndb::block_max_cb(index.profile) / row_size : 0;
    if (!capacity && !rows.empty())
        return failure("search.recipient_matrix");
    for (size_t i = 0; row_size && i + 1 < matrix.size(); ++i)
        if (matrix[i].size() / row_size != capacity)
            return failure("search.recipient_matrix");
    size_t field_bytes = 0;
    const ltp::TcColumn* role_col = nullptr;
    const ltp::TcColumn* recipient_flags = nullptr;
    std::vector<const ltp::TcColumn*> addresses, fallbacks;
    for (const auto& col : table.value().columns) {
        auto id = col.tag >> 16;
        if (col.tag == 0x0c150003)
            role_col = &col;
        if (col.tag == 0x5ffd0003)
            recipient_flags = &col; // MS-OXOCAL 2.2.4.10.1
        if (id == 0x3001 || id == 0x3003 || id == 0x39fe)
            addresses.push_back(&col);
        if (id == 0x5ff6 || id == 0x300b)
            fallbacks.push_back(&col);
    }
    addresses.insert(addresses.end(), fallbacks.begin(), fallbacks.end());
    for (const auto& row : rows) {
        if (canceled(cancel))
            return failure("browse.canceled");
        size_t part = row.row_index / capacity, position = row.row_index % capacity;
        if (part >= matrix.size() || position >= matrix[part].size() / row_size)
            return failure("search.recipient_row");
        util::ByteView bytes(matrix[part].data() + position * row_size,
                             static_cast<size_t>(row_size));
        if (!bytes.in_range(0, 4) || bytes.u32(0).value() != row.row_id)
            return failure("search.recipient_row_id");
        SearchField role = SearchFieldCount;
        if (detail || hits->capture || !hits->match(To) || !hits->match(Cc) || !hits->match(Bcc)) {
            if (role_col) {
                auto cell = ltp::tc_column_cell(table.value(), *role_col, bytes);
                if (!cell.ok())
                    return cell.error();
                if (cell.value().exists && cell.value().value.size() == 4) {
                    switch (cell.value().value.u32(0).value() & 0x0fffffff) {
                    case 1:
                        role = To;
                        break;
                    case 2:
                        role = Cc;
                        break;
                    case 3:
                        role = Bcc;
                        break;
                    }
                }
            }
        }
        std::string name, smtp, email, alternate, searchKey;
        if (hits && hits->general_match()) {
            if (hits->match(To) && hits->match(Cc) && hits->match(Bcc))
                break;
            if (role == SearchFieldCount) {
                complete = false;
                continue;
            }
            if (hits->match(role))
                continue;
        }
        bool have_name = false, have_smtp = false;
        for (const auto* ptr : addresses) {
            const auto& column = *ptr;
            const auto id = static_cast<uint16_t>(column.tag >> 16);
            // [MS-PST] 2.4.5.3.1 DisplayName/EmailAddress; canonical PidTagSmtpAddress.
            if (!detail && ((id == 0x5ff6 && have_name) || (id == 0x300b && have_smtp)))
                continue;
            auto cell = ltp::tc_column_cell(table.value(), column, bytes);
            if (!cell.ok())
                return cell.error();
            if (!cell.value().exists)
                continue;
            auto type = static_cast<uint16_t>(column.tag);
            const bool binaryKey = id == 0x300b && type == 0x0102;
            if ((!binaryKey && type != 0x001e && type != 0x001f) ||
                cell.value().value.size() != 4) {
                complete = false;
                continue;
            }
            ltp::PcRecord record;
            record.prop_id = id;
            record.prop_type = type;
            record.value_hnid = cell.value().value.u32(0).value();
            record.value_absent = record.value_hnid == 0;
            BrowseResource scratch;
            auto view = header_view(record, values, scratch, cancel);
            if (!view.ok())
                return view.error();
            field_bytes += view.value().size();
            if (field_bytes > kBrowseNodeBudget)
                return failure("search.recipient_limit");
            if (scratch.more && hits)
                search_finding("search.recipient_field_limit");
            complete &= !scratch.more;
            if (binaryKey) {
                std::span<const uint8_t> raw(view.value().data(), view.value().size());
                if (!scratch.more && raw.size() > 5 &&
                    std::equal(raw.begin(), raw.begin() + 5, "SMTP:")) {
                    auto end = std::find(raw.begin() + 5, raw.end(), 0);
                    if (std::all_of(raw.begin() + 5, end,
                                    [](uint8_t c) { return c >= 33 && c <= 126; }))
                        searchKey.assign(raw.begin() + 5, end);
                }
                if (hits && !searchKey.empty())
                    hits->header(role, searchKey);
                continue;
            }
            auto text = type == 0x001f ? decode_utf16_text(view.value(), scratch.more)
                                       : decode_mail_text(view.value(), cp, scratch.more);
            if (!text.ok()) {
                if (hits)
                    search_finding("search.recipient." + text.error().field);
                complete = false;
                continue;
            }
            if (!scratch.more && !text.value().empty()) {
                have_name |= id == 0x3001;
                have_smtp |= id == 0x39fe;
            }
            if (hits)
                hits->header(role, detail ? text.value() : text.take());
            if (detail && !scratch.more) {
                if (id == 0x3001)
                    name = text.take();
                else if (id == 0x5ff6)
                    alternate = text.take();
                else if (id == 0x39fe)
                    smtp = text.take();
                else if (id == 0x3003)
                    email = text.take();
            }
        }
        bool organizer = false;
        if (detail && recipient_flags) {
            auto v = ltp::tc_column_cell(table.value(), *recipient_flags, bytes);
            if (!v.ok())
                return v.error();
            if (v.value().exists && v.value().value.size() == 4)
                organizer = (v.value().value.u32(0).value() & 2) != 0;
        }
        if (detail && !detail->add({role == To    ? "to"
                                    : role == Cc  ? "cc"
                                    : role == Bcc ? "bcc"
                                                  : "other",
                                    name.empty() ? std::move(alternate) : std::move(name),
                                    !smtp.empty()        ? std::move(smtp)
                                    : !searchKey.empty() ? std::move(searchKey)
                                                         : std::move(email),
                                    organizer}))
            break;
    }
    if (!failures.failures().empty())
        return failure("search.recipient_read");
    return {};
}

Status BrowseSession::Impl::load_roster(uint32_t nid, BrowseCancel cancel) {
    Roster next;
    uint32_t cp = 0;
    auto codepage = properties(
        nid, [](const auto& r) { return r.prop_id == 0x3ffd; },
        [&](const auto& r, ltp::ValueSource& values) -> Status {
            auto v = read_value(r, values, 0, 4, cancel);
            if (v.ok() && r.prop_type == 3 && v.value().bytes.size() == 4)
                cp = util::ByteView(v.value().bytes.data(), 4).u32(0).value();
            return {};
        },
        cancel);
    if (!codepage.ok())
        return codepage;
    bool complete = true;
    auto table = recipient_fields(nid, cp, nullptr, &next, complete, cancel);
    next.partial |= !complete || !table.ok();
    if (canceled(cancel))
        return failure("browse.canceled");
    // DisplayTo/Cc/Bcc are name lists, not a parallel array of addresses. Never zip the
    // two by position or merge table rows by name; two companies may have the same name.
    std::set<std::string> roles;
    for (const auto& row : next.rows)
        roles.insert(row.role);
    auto displayRole = [](uint16_t tag) -> std::string {
        return tag == 0x0e04 ? "to" : tag == 0x0e03 ? "cc" : tag == 0x0e02 ? "bcc" : "";
    };
    const bool incompleteTable = next.partial;
    auto display = properties(
        nid,
        [&](const auto& r) {
            auto role = displayRole(r.prop_id);
            return !role.empty() && (incompleteTable || !roles.count(role));
        },
        [&](const auto& r, ltp::ValueSource& values) -> Status {
            auto v = read_value(r, values, 0, kBrowseNodeBudget, cancel);
            if (!v.ok()) {
                next.partial = true;
                return {};
            }
            const auto& raw = v.value().bytes;
            util::ByteView b(raw.data(), raw.size());
            auto decoded = r.prop_type == 0x001f ? decode_utf16_text(b, v.value().more)
                           : r.prop_type == 0x001e
                               ? decode_mail_text(b, cp, v.value().more)
                               : Result<std::string>(failure("browse.recipient_type"));
            if (!decoded.ok()) {
                next.partial = true;
                return {};
            }
            const auto role = displayRole(r.prop_id);
            std::map<std::string, size_t> existing;
            if (incompleteTable)
                for (const auto& row : next.rows)
                    if (row.role == role)
                        ++existing[row.name.empty() ? row.address : row.name];
            const auto& names = decoded.value();
            size_t begin = 0;
            bool quoted = false;
            for (size_t i = 0; i <= names.size(); ++i) {
                if (i < names.size() && names[i] == '"')
                    quoted = !quoted;
                if (i < names.size() && (quoted || names[i] != ';'))
                    continue;
                if (canceled(cancel))
                    return failure("browse.canceled");
                if (i == names.size() && v.value().more)
                    break; // never fabricate an incomplete last name.
                auto part = std::string_view(names).substr(begin, i - begin);
                auto first = part.find_first_not_of(" \r\n\t"),
                     last = part.find_last_not_of(" \r\n\t");
                if (first != part.npos) {
                    std::string name(part.substr(first, last - first + 1));
                    auto seen = existing.find(name);
                    if (seen != existing.end() && seen->second)
                        --seen->second;
                    else if (!next.add({role, std::move(name), {}}))
                        break;
                }
                begin = i + 1;
            }
            next.partial |= v.value().more;
            return {};
        },
        cancel);
    if (canceled(cancel))
        return failure("browse.canceled");
    next.partial |= !display.ok();
    auto order = [](const auto& r) {
        return r.role == "to" ? 0 : r.role == "cc" ? 1 : r.role == "bcc" ? 2 : 3;
    };
    std::stable_sort(next.rows.begin(), next.rows.end(),
                     [&](const auto& a, const auto& b) { return order(a) < order(b); });
    next.nid = nid;
    roster = std::move(next);
    return {};
}

Status BrowseSession::Impl::search_headers(uint32_t nid, Hits& hits, bool& complete,
                                           BrowseCancel cancel) {
    SearchTimer timer(&metrics.search_headers_us);
    uint32_t cp = 0;
    auto field_for = [](uint16_t tag) {
        switch (tag) {
        case 0x0037:
            return Subject;
        case 0x0c1a:
        case 0x0c1f:
        case 0x5d01:
        case 0x0042:
        case 0x0065:
        case 0x5d02:
            return From;
        case 0x0e04:
            return To;
        case 0x0e03:
            return Cc;
        case 0x0e02:
            return Bcc;
        default:
            return SearchFieldCount;
        }
    };
    std::array<ltp::PcRecord, 10> selected;
    size_t count = 0;
    size_t keys_seen = 0;
    auto wants_key = [&](uint16_t tag) {
        if ((++keys_seen & 127) == 0 && canceled(cancel))
            return true;
        auto f = field_for(tag);
        return tag == 0x3ffd ||
               (f != SearchFieldCount && (hits.s.query.size() || hits.s.fields[f].size()));
    };
    auto headers = properties(
        nid, [&](const auto& r) { return wants_key(r.prop_id); },
        [&](const auto& r, ltp::ValueSource&) -> Status {
            if (r.prop_id == 0x3ffd) {
                if (r.prop_type == 3)
                    cp = r.value_hnid;
                else
                    complete = false;
            } else if (count < selected.size())
                selected[count++] = r;
            else
                return failure("search.header_duplicate");
            return {};
        },
        cancel,
        [&](ltp::ValueSource& values) -> Status {
            for (size_t i = 0; i < count; ++i) {
                const auto& r = selected[i];
                auto f = field_for(r.prop_id);
                const bool collect_scalar =
                    hits.capture && !hits.s.query.size() && (f == Subject || f == From);
                if (!collect_scalar && hits.general_match() && hits.match(f))
                    continue;
                if (r.prop_type != 0x001f && r.prop_type != 0x001e) {
                    // Only string HNIDs can be resolved after the PC walk. An
                    // inline value's ByteView belongs to the BTH callback.
                    search_finding("search.header.search.header_type");
                    complete = false;
                    continue;
                }
                BrowseResource scratch;
                auto value = header_view(r, values, scratch, cancel);
                if (!value.ok())
                    return value.error();
                if (scratch.more)
                    search_finding("search.header_field_limit");
                complete &= !scratch.more;
                auto text = r.prop_type == 0x001f
                                ? decode_utf16_text(value.value(), scratch.more)
                                : decode_mail_text(value.value(), cp, scratch.more);
                if (!text.ok()) {
                    search_finding("search.header." + text.error().field);
                    complete = false;
                    continue;
                }
                hits.header(f, text.take());
            }
            return {};
        },
        wants_key);
    if (!headers.ok() || !hits.match(Subject) || !hits.match(From) ||
        (hits.general_match() && hits.match(To) && hits.match(Cc) && hits.match(Bcc)))
        return headers;
    return recipient_fields(nid, cp, &hits, nullptr, complete, cancel);
}
} // namespace openmailstudio::msg
