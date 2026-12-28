#include "browse_impl.h"

namespace openmailstudio::msg {
// Some cached stores omit PidTagMailboxOwnerEntryId. Sample only visible mail
// metadata, once per access mode. ReceivedBy is the actual delivery identity,
// unlike DisplayTo, display names, the archive path or a localized folder name.
Status BrowseSession::Impl::prepare_list_owner(const BrowseCancel& cancel) {
    if (delivery_owner || recovered || preview || !owner_entry.empty())
        return {};
    constexpr size_t limit = 24;
    std::vector<const std::vector<uint32_t>*> sources;
    for (const auto& f : folders) {
        if (canceled(cancel))
            return failure("browse.canceled");
        if (!f.mail_visible || !f.normal)
            continue;
        const auto loc = items.find({f.nid, false});
        if (loc == items.end())
            continue;
        const auto& ids = loc->second;
        if (!ids.empty() && f.inbox) {
            sources = {&ids};
            break;
        }
        if (!ids.empty() && sources.size() < limit)
            sources.push_back(&ids);
    }
    Correspondent owner;
    size_t smtp_count = 0, ex_count = 0, checked = 0;
    const size_t per_folder = sources.empty() ? 0 : (limit + sources.size() - 1) / sources.size();
    for (size_t i = 0; i < per_folder && checked < limit && !owner.conflict; ++i) {
        for (auto ids : sources) {
            if (i >= ids->size())
                continue;
            if (checked == limit || owner.conflict)
                break;
            ++checked;
            Correspondent delivery;
            // [MS-OXPROPS] PidTagReceivedByEmailAddress and PidTagReceivedBySmtpAddress.
            const auto samples = std::min(ids->size(), per_folder);
            const auto index_in_folder = i * ids->size() / samples;
            auto status = properties(
                ids->at(index_in_folder),
                [](const ltp::PcRecord& r) {
                    return !r.value_absent && (r.prop_id == 0x0076 || r.prop_id == 0x5d07) &&
                           (r.prop_type == 0x001f || r.prop_type == 0x001e);
                },
                [&](const auto& r, ltp::ValueSource& values) -> Status {
                    auto raw = read_value(r, values, 0, kBrowseHeaderBytes, cancel);
                    if (raw.ok() && !raw.value().more) {
                        auto text = text_value(raw.value().bytes, r.prop_type, false);
                        if (text.ok())
                            delivery.add(text.value());
                    }
                    return {};
                },
                cancel);
            if (canceled(cancel))
                return failure("browse.canceled");
            if (!status.ok() || delivery.empty())
                continue;
            owner.conflict |= delivery.conflict;
            if (!delivery.ex.empty()) {
                owner.add(delivery.ex);
                ++ex_count;
            }
            if (!delivery.smtp.empty()) {
                owner.add(delivery.smtp);
                ++smtp_count;
            }
        }
    }
    if (ex_count < 3)
        owner.ex.clear();
    if (smtp_count < 3)
        owner.smtp.clear();
    delivery_owner = owner.conflict ? Correspondent{} : std::move(owner);
    return {};
}

Result<BrowseItem> BrowseSession::Impl::summary(uint32_t nid, BrowseCancel cancel,
                                                ListKey* cached) {
    auto prepared = prepare_list_owner(cancel);
    if (!prepared.ok())
        return prepared.error();
    auto item = read_item(nid, false, cancel);
    if (!item.ok())
        return item.error();
    auto entry = item.take();
    ListKey local;
    if (!cached) {
        local.nid = nid;
        local.attachment_resolved = entry.state != "ok";
        if (!local.attachment_resolved)
            local.attachment = entry.attachment;
    } else {
        entry.date = cached->date;
        entry.is_read = cached->read;
    }
    auto& key = cached ? *cached : local;
    auto checked = resolve_attachment(key, cancel);
    if (!checked.ok())
        return checked.error();
    entry.attachment = key.attachment.value_or(false);
    return entry;
}

Result<BrowsePage> BrowseSession::page(uint32_t folder, uint64_t offset, size_t count,
                                       bool associated, BrowseCancel cancel, ListView view) {
    auto stable = check_source();
    if (!stable.ok())
        return stable.error();
    if (!count || count > kBrowsePageSize)
        return failure("browse.page_size", count);
    if (!view.valid())
        return failure("browse.list_view");
    if (std::none_of(impl_->folders.begin(), impl_->folders.end(),
                     [&](const auto& f) { return f.nid == folder; }))
        return failure("browse.missing_folder", folder);
    const auto& ids = impl_->items[{folder, associated}];
    return impl_->ordered_page(ids, folder, associated, 0, offset, count, std::move(cancel), view);
}
Result<BrowsePage> BrowseSession::Impl::ordered_page(std::span<const uint32_t> ids, uint32_t folder,
                                                     bool associated, uint64_t token,
                                                     uint64_t offset, size_t count,
                                                     BrowseCancel cancel, const ListView& view,
                                                     uint32_t anchor) {
    const auto textTag = text_property(view.by);
    // A complete text cache is useful when toggling sorts. A numeric sort must not
    // extend an incomplete text cache (including one that already hit the limit).
    const bool changeColumn = textTag != list.textTag && (textTag || list.rows.size() < ids.size());
    if (list.token != token || list.folder != folder || list.associated != associated ||
        list.rows.size() > ids.size() || changeColumn) {
        list = {};
        list.folder = folder;
        list.associated = associated;
        list.textTag = textTag;
        list.token = token;
    }
    // A search token only appends hits. Read keys for its new suffix.
    for (auto nid : ids.subspan(list.rows.size())) {
        ListKey row;
        auto read = read_item(nid, false, cancel, &row, list.textTag);
        if (!read.ok())
            return read.error();
        if (list.textTag) {
            if (row.text.capacity() > metrics.sort_key_budget - list.textBytes)
                return failure("browse.list_key_limit");
            list.textBytes += row.text.capacity();
        }
        list.rows.push_back(std::move(row));
    }
    auto number = [&](const ListKey& row) -> std::optional<uint64_t> {
        if (view.by == "size")
            return row.size;
        if (view.by == "attachment")
            return row.attachment;
        if (view.by == "flag")
            return row.flag;
        if (view.by == "importance")
            return row.importance;
        return row.date ? std::optional<uint64_t>(row.date) : std::nullopt;
    };
    auto before = [&](uint32_t i, uint32_t j) {
        const auto& a = list.rows[i];
        const auto& b = list.rows[j];
        if (textTag) {
            if (a.text.empty() != b.text.empty())
                return !a.text.empty();
            if (a.text != b.text)
                return view.descending ? a.text > b.text : a.text < b.text;
        } else {
            auto x = number(a), y = number(b);
            if (x.has_value() != y.has_value())
                return x.has_value();
            if (x != y)
                return view.descending ? x > y : x < y;
        }
        return a.date != b.date ? a.date > b.date : a.nid < b.nid;
    };
    if (list.view != view || list.orderedRows != ids.size()) {
        if (list.view != view) {
            list.order.clear();
            list.orderedRows = 0;
        }
        const auto split = list.order.size();
        for (size_t i = list.orderedRows; i < ids.size(); ++i) {
            auto& r = list.rows[i];
            if (view.filter == "unread" && r.read != false)
                continue;
            if (view.filter == "flagged" && r.flag != 2)
                continue;
            if (view.by == "attachment") {
                auto status = resolve_attachment(r, cancel);
                if (!status.ok()) {
                    list.order.resize(split);
                    list.view = view;
                    return status.error();
                }
            }
            list.order.push_back(static_cast<uint32_t>(i));
        }
        auto mid = list.order.begin() + split;
        std::sort(mid, list.order.end(), before);
        if (split && mid != list.order.end())
            std::inplace_merge(list.order.begin(), mid, list.order.end(), before);
        list.orderedRows = ids.size();
        list.view = view;
    }
    BrowsePage page;
    page.total = list.order.size();
    page.offset = offset;
    if (anchor && token) {
        // Search IDs are discovered in NBT order. Find the selected mail's new
        // rank without loading its body or walking every result on each update.
        auto it = std::lower_bound(ids.begin(), ids.end(), anchor);
        if (it != ids.end() && *it == anchor) {
            auto key = static_cast<uint32_t>(it - ids.begin());
            auto pos = std::lower_bound(list.order.begin(), list.order.end(), key, before);
            if (pos != list.order.end() && *pos == key)
                page.anchor_index = pos - list.order.begin();
        }
    }
    if (offset > page.total)
        return failure("browse.page_offset", offset);
    for (size_t i = static_cast<size_t>(offset); i < page.total && page.items.size() < count; ++i) {
        auto& row = list.rows[list.order[i]];
        auto item = summary(row.nid, cancel, &row);
        if (!item.ok())
            return item.error();
        page.items.push_back(item.take());
    }
    return page;
}
} // namespace openmailstudio::msg
