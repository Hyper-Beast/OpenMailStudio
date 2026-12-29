#include "browse_impl.h"
#include "item_name_map.h"
#include "group_members.h"
#include "structured_item.h"

namespace openmailstudio::msg {
Status BrowseSession::Impl::structured_detail(BrowseItem& item, uint32_t cp, uint32_t day,
                                              BrowseCancel cancel) {
    if (item.item_kind == "meetingOther")
        return {};
    ndb::BlockReadCounters counts;
    ndb::FailureLog failures(1);
    Blocks blocks(*this, counts, failures, cancel);
    auto ready = load_item_name_map(index, blocks);
    if (!ready.ok())
        item.structured_partial = true;
    std::map<uint16_t, const char*> wanted;
    bool contact = item.item_kind == "contact";
    const bool group = item.item_kind == "group";
    auto fields = group     ? std::span<const structured::Field>(structured::group_fields)
                  : contact ? std::span<const structured::Field>(structured::contacts)
                            : std::span<const structured::Field>(structured::events);
    for (const auto& f : fields) {
        if (f.set == structured::tag) {
            wanted[f.id] = f.key;
            continue;
        }
        if (!ready.ok())
            continue;
        uint16_t id = 0;
        for (const auto& n : index.name_id_map.entries)
            if (!n.name_is_string && n.guid_resolved && n.numeric_name == f.id &&
                structured::property_set(n.guid) == f.set) {
                if (id) {
                    id = 0;
                    item.structured_partial = true;
                    break;
                }
                id = n.npid;
            }
        if (id)
            wanted[id] = f.key;
    }
    structured::Values raw;
    size_t text_bytes = 0;
    auto read = properties(
        item.nid, [&](const auto& r) { return wanted.contains(r.prop_id); },
        [&](const auto& r, ltp::ValueSource& vs) -> Status {
            if (r.value_absent)
                return {};
            auto k = wanted.at(r.prop_id);
            if (!structured::accepts(k, r.prop_type)) {
                item.structured_partial = true;
                return {};
            }
            bool binary = !contact && r.prop_type == 0x0102;
            auto v = read_value(r, vs, 0, group ? 64 * 1024 : binary ? 1024 * 1024 : 8192, cancel);
            if (!v.ok()) {
                if (canceled(cancel))
                    return v.error();
                item.structured_partial = true;
                return {};
            }
            if (v.value().more) {
                item.structured_partial = true;
                return {};
            }
            auto data = v.take();
            if (r.prop_type == 0x001f || r.prop_type == 0x001e || r.prop_type == 0x101f ||
                r.prop_type == 0x101e) {
                auto add = [&](const std::vector<uint8_t>& b, uint16_t type) {
                    auto s = decode_source_string(b, r.prop_id, type, cp, 16384);
                    if (s.ok() && text_bytes + s.value().size() < 48 * 1024 &&
                        item.fields.size() < 128) {
                        text_bytes += s.value().size();
                        item.fields.emplace_back(k, s.take());
                    } else
                        item.structured_partial = true;
                };
                if (!(r.prop_type & 0x1000))
                    add(data.bytes, r.prop_type);
                else {
                    // MS-PST 2.3.3.4.2: count followed by byte offsets into this record.
                    util::ByteView b(data.bytes.data(), data.bytes.size());
                    auto n = b.u32(0);
                    if (!n.ok() || n.value() > 64 || b.size() < 4 + 4 * n.value()) {
                        item.structured_partial = true;
                        return {};
                    }
                    for (unsigned i = 0; i < n.value(); ++i) {
                        auto from = b.u32(4 + i * 4).value(),
                             to = i + 1 < n.value() ? b.u32(8 + i * 4).value() : uint32_t(b.size());
                        if (from < 4 + 4 * n.value() || (i == 0 && from != 4 + 4 * n.value()) ||
                            from > to || to > b.size()) {
                            item.structured_partial = true;
                            break;
                        }
                        add({data.bytes.begin() + from, data.bytes.begin() + to},
                            uint16_t(r.prop_type & 0xfff));
                    }
                }
            } else if (!contact)
                raw.emplace(k, structured::Value{r.prop_type, std::move(data.bytes)});
            else
                item.structured_partial = true;
            return {};
        },
        cancel);
    if (!read.ok())
        return read;
    if (group)
        structured::group_roster(item, raw, cp);
    else if (!contact)
        structured::calendar(item, raw, day);
    return {};
}

Result<BrowseItem> BrowseSession::Impl::read_item(uint32_t nid, bool body, BrowseCancel cancel,
                                                  ListKey* key, uint16_t textTag,
                                                  SearchProperties* extra, uint32_t window_day,
                                                  bool agenda_only, bool center,
                                                  CenterAddresses::Fields* identities) {
    auto ref = index.nodes.node(nid);
    if (!ref.ok())
        return failure("browse.missing", nid);
    BrowseItem item;
    item.nid = nid;
    item.folder = ref.value().nid_parent;
    // Keep the original NBT for extraction. The worker lists recovered items
    // under their preview group, which must match the requested page folder.
    if (recovered) {
        if (auto it = recovery_group.find(nid); it != recovery_group.end())
            item.folder = it->second;
    }
    item.associated = ltp::nid_type(nid) == ltp::kNidTypeAssocMessage;
    bool html = false, rtf = false;
    uint32_t message_cp = 0;
    struct Header {
        uint16_t id, type;
        BrowseResource raw;
    };
    std::vector<Header> headers;
    std::string sender_smtp, sender_type, sender_email;
    const bool list_item = !body && !key && !center && !item.associated;
    Correspondent author;
    bool owner_match = false;
    // MS-OXPROPS: PidTagSenderSmtpAddress, PidTagSenderAddressType and
    // PidTagSenderEmailAddress. SentRepresenting* can identify a different person.
    auto sender_field = [](uint16_t id) { return id == 0x5d01 || id == 0x0c1e || id == 0x0c1f; };
    uint64_t submit = 0, delivery = 0;
    std::optional<uint32_t> flags;
    auto read = properties(
        nid,
        [&](const ltp::PcRecord& r) {
            // Canonical IDs/types: Microsoft Outlook MAPI canonical-property reference,
            // PidTagSubject/SenderName/MessageDeliveryTime/ClientSubmitTime/HasAttachments/DisplayTo.
            // Body forms reuse subset.cpp's MS-PST 3.13 evidence. No attachment payload tag
            // (0x3701).
            if (list_item) {
                // [MS-OXCMSG] 2.2.1.6 mfFromMe is affirmative evidence only.
                if (r.prop_id == 0x0e07 && r.prop_type == 3)
                    flags = r.value_hnid;
                if (r.prop_id == 0x0c19)
                    return !owner_entry.empty() && r.prop_type == 0x0102 && !r.value_absent;
                if (r.prop_id == 0x0c1f || r.prop_id == 0x5d01)
                    return delivery_owner && !delivery_owner->empty() && !r.value_absent &&
                           (r.prop_type == 0x001f || r.prop_type == 0x001e);
            }
            if (r.prop_id == 0x1013)
                html = true;
            if (r.prop_id == 0x1009)
                rtf = true;
            if (body && r.prop_id == 0x1000)
                item.plain_available =
                    !r.value_absent && (r.prop_type == 0x001e || r.prop_type == 0x001f);
            if ((!key || textTag) && r.prop_id == 0x3ffd && r.prop_type == 3)
                message_cp = r.value_hnid;
            if (extra && (r.prop_id == 0x3008 || r.prop_id == 0x0015 || r.prop_id == 0x0036))
                return true;
            if ((body || center) && !key && sender_field(r.prop_id))
                return !r.value_absent && (r.prop_type == 0x001e || r.prop_type == 0x001f);
            if (identities && !r.value_absent && r.prop_type == 0x001f &&
                std::find(CenterAddresses::tags.begin(), CenterAddresses::tags.end(), r.prop_id) !=
                    CenterAddresses::tags.end())
                return true;
            if (center)
                return r.prop_id == 0x001a || r.prop_id == 0x0037 || r.prop_id == 0x0c1a ||
                       r.prop_id == 0x0e06 || r.prop_id == 0x0039 || r.prop_id == 0x0e1b;
            if (key && (r.prop_id == 0x0e07 || r.prop_id == 0x0e69 || r.prop_id == 0x0e1b ||
                        r.prop_id == 0x0e08 || r.prop_id == 0x1090 || r.prop_id == 0x0017 ||
                        (textTag && r.prop_id == textTag)))
                return true;
            return r.prop_id == 0x0E06 || r.prop_id == 0x0039 ||
                   (!key && (r.prop_id == 0x001a || r.prop_id == 0x3001 || r.prop_id == 0x0037 ||
                             r.prop_id == 0x0C1A || r.prop_id == 0x0E1B || r.prop_id == 0x0E04 ||
                             (body && r.prop_id == 0x0E03)));
        },
        [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
            const bool heading = r.prop_id == 0x0037 || r.prop_id == 0x0c1a;
            auto bytes = read_value(
                r, values, 0, body && heading ? kDetailHeaderBytes : kBrowseHeaderBytes, cancel);
            if (list_item && (r.prop_id == 0x0c19 || r.prop_id == 0x0c1f || r.prop_id == 0x5d01)) {
                if (canceled(cancel))
                    return failure("browse.canceled");
                if (bytes.ok() && !bytes.value().more) {
                    if (r.prop_id == 0x0c19)
                        owner_match = bytes.value().bytes == owner_entry;
                    else {
                        auto value = text_value(bytes.value().bytes, r.prop_type, false);
                        if (value.ok())
                            author.add(value.value());
                    }
                }
                return {};
            }
            if (identities && r.prop_type == 0x001f) {
                const auto& tags = CenterAddresses::tags;
                auto it = std::find(tags.begin(), tags.end(), r.prop_id);
                if (it != tags.end()) {
                    if (canceled(cancel))
                        return failure("browse.canceled");
                    if (bytes.ok() && !bytes.value().more) {
                        auto text = text_value(bytes.value().bytes, r.prop_type, false);
                        if (text.ok())
                            (*identities)[it - tags.begin()] = text.take();
                    }
                    return {};
                }
            }
            if (center && r.prop_id == 0x0037 && !bytes.ok() && !canceled(cancel))
                return {};
            if (sender_field(r.prop_id) && (body || center) && !key &&
                ((!bytes.ok() && !canceled(cancel)) || (bytes.ok() && bytes.value().more)))
                return {}; // An optional identity must be complete to be displayed.
            if (!bytes.ok())
                return bytes.error();
            if (!body || heading)
                item.truncated |= bytes.value().more;
            const auto& value = bytes.value().bytes;
            util::ByteView view(value.data(), value.size());
            if (extra && (r.prop_id == 0x3008 || r.prop_id == 0x0015 || r.prop_id == 0x0036)) {
                if (r.prop_id == 0x0036 && r.prop_type == 3 && value.size() == 4)
                    extra->sensitivity = view.u32(0).value();
                else if (r.prop_type == 0x0040 && value.size() == 8 && r.prop_id != 0x0036)
                    (r.prop_id == 0x3008 ? extra->modified : extra->expires) = view.u64(0).value();
                else
                    return failure("search.property_type");
                return {};
            }
            if (key && r.prop_id != 0x0039 && r.prop_id != 0x0e06) {
                if (r.prop_id == textTag) {
                    headers.push_back({r.prop_id, r.prop_type, bytes.take()});
                } else if (r.prop_type == 0x000b && !value.empty()) {
                    if (r.prop_id == 0x0e69)
                        key->read = value[0] != 0;
                    if (r.prop_id == 0x0e1b)
                        key->attachment = value[0] != 0;
                } else if (r.prop_type == 3 && value.size() == 4) {
                    auto n = view.u32(0).value();
                    if (r.prop_id == 0x0e07)
                        flags = n;
                    if (r.prop_id == 0x0e08)
                        key->size = n;
                    if (r.prop_id == 0x1090)
                        key->flag = n;
                    if (r.prop_id == 0x0017)
                        key->importance = n;
                }
                return {};
            }
            if (r.prop_id == 0x0039 || r.prop_id == 0x0E06) {
                if (r.prop_type != 0x0040 || value.size() != 8)
                    return failure("browse.date", nid);
                (r.prop_id == 0x0E06 ? delivery : submit) = view.u64(0).value();
            } else if (r.prop_id == 0x0E1B) {
                if (r.prop_type != 0x000B || value.empty())
                    return failure("browse.attachment_flag", nid);
                item.attachment = value.front() != 0;
            } else {
                headers.push_back({r.prop_id, r.prop_type, bytes.take()});
            }
            return {};
        },
        cancel);
    const bool valid_pc = read.ok();
    // MessageCodepage follows the string tags in a PC. Decode once after the walk.
    for (const auto& h : headers) {
        const bool heading = h.id == 0x0037 || h.id == 0x0c1a;
        const size_t limit = body && heading ? kDetailHeaderBytes : kBrowseHeaderBytes;
        auto text = h.raw.more ? text_value(h.raw.bytes, h.type, true)
                               : decode_source_string(h.raw.bytes, h.id, h.type, message_cp, limit);
        if (key) {
            // Complete subjects already have their MAPI prefix removed by decode_source_string.
            if (text.ok()) {
                // Class identity and the locale-specific key for sorting by type are distinct.
                if (h.id == 0x001a && !h.raw.more)
                    item.item_kind = structured::kind(text.value());
                key->text = collate(text.value(), h.raw.more && h.id == 0x0037);
            }
            continue;
        }
        if (!text.ok()) {
            if (center && h.id == 0x0037)
                continue;
            if (body && !heading)
                continue; // The roster has its own coverage status.
            if (read.ok())
                read = text.error();
            break;
        }
        auto s = text.take();
        if (sender_field(h.id)) {
            (h.id == 0x5d01   ? sender_smtp
             : h.id == 0x0c1e ? sender_type
                              : sender_email) = std::move(s);
            continue;
        }
        // Protocol field budget is in UTF-8 bytes, independent of input encoding.
        if (size_t end = limit * 3 / 2; s.size() > end) {
            while (end && (static_cast<unsigned char>(s[end]) & 0xc0) == 0x80)
                --end;
            s.resize(end);
            if (heading || !body)
                item.truncated = true;
        }
        if (h.id == 0x001a) {
            if (!h.raw.more)
                item.item_kind = structured::kind(s);
            continue;
        }
        if (h.id == 0x3001) {
            item.display_name = std::move(s);
            continue;
        }
        (h.id == 0x0037   ? item.subject
         : h.id == 0x0c1a ? item.sender
         : h.id == 0x0e04 ? item.recipients
                          : item.cc) = std::move(s);
    }
    if ((body || center) && valid_pc) {
        auto mailbox = CenterAddresses::mailbox;
        if (mailbox(sender_smtp))
            item.sender_address = std::move(sender_smtp);
        else if (eml_address::lower(sender_type) == "smtp" && mailbox(sender_email))
            item.sender_address = std::move(sender_email);
        else if (center && mailbox(sender_email))
            item.sender_address = std::move(sender_email);
        else if (center && mailbox(item.sender))
            item.sender_address = item.sender;
        else if (sender_email.starts_with('/') &&
                 (sender_type.empty() || eml_address::lower(sender_type) == "ex")) {
            if (center)
                item.address_slot = scan.addresses.reference(sender_email);
            else
                item.sender_address = scan.addresses.lookup(sender_email);
        }
    }
    if (list_item && read.ok() && item.item_kind != "appointment" && item.item_kind != "contact" &&
        item.item_kind != "group")
        item.from_me = (flags.value_or(0) & 0x20) || owner_match ||
                       (delivery_owner && delivery_owner->matches(author)) ||
                       (sent_folder && sent_folder == item.folder);
    item.date = delivery ? delivery : submit;
    if (center && read.ok()) {
        auto listed = attachment_metadata(ref.value(), item, cancel, false, message_cp, true);
        if (!listed.ok())
            return listed.error();
    }
    if (extra)
        extra->sent = submit;
    if (key) {
        key->nid = nid;
        key->date = item.date;
        if (flags && !key->read)
            key->read = (*flags & 1) != 0;
        if (flags && !key->attachment)
            key->attachment = (*flags & 0x10) != 0;
    }
    if (!read.ok()) {
        if (read.error().field == "browse.canceled")
            return read.error();
        if (key) {
            key->attachment.reset();
            key->attachment_resolved = true;
        }
        item.state = read.error().field == "browse.missing"         ? "missing"
                     : read.error().kind == ErrorKind::kUnsupported ? "unsupported"
                                                                    : "corrupt";
        item.body.clear();
        item.body_state = "unavailable";
    }
    if (body && valid_pc) {
        if (agenda_only && item.item_kind != "appointment")
            return item;
        if (!item.item_kind.empty()) {
            auto status = structured_detail(item, message_cp, window_day, cancel);
            if (!status.ok()) {
                if (canceled(cancel))
                    return status.error();
                item.structured_partial = true;
            }
        }
        if (agenda_only)
            return item;
        item.html_available = html;
        item.rtf_available = rtf;
        auto content = read_body(nid, kBrowseBodyBytes, cancel, false, item.item_kind == "contact");
        if (content.ok()) {
            auto value = content.take();
            item.body = std::move(value.text);
            // Keep the v1 response bound even when a legacy codepage expands to UTF-8.
            if (item.body.size() > 144 * 1024) {
                size_t end = 144 * 1024;
                while (end && (static_cast<unsigned char>(item.body[end]) & 0xc0) == 0x80)
                    --end;
                item.body.resize(end);
                value.complete = false;
            }
            item.body_state = !value.complete && value.kind == "html"  ? "html-text-partial"
                              : !value.complete && value.kind == "rtf" ? "rtf-text-partial"
                              : !value.complete                        ? "truncated"
                              : item.body.empty()                      ? "empty"
                              : value.kind == "plain"                  ? "plain"
                              : value.kind == "html"                   ? "html-text"
                                                                       : "rtf-text";
        } else {
            if (content.error().field == "body.canceled" ||
                content.error().field == "browse.canceled")
                return content.error();
            item.body_state = content.error().field == "body.not_cached" ? "absent"
                              : html                                     ? "html-only"
                              : rtf                                      ? "rtf-only"
                                                                         : "unavailable";
        }
        auto metadata = attachment_metadata(ref.value(), item, cancel, false, message_cp);
        if (!metadata.ok())
            return metadata.error();
        item.attachment = visible_files(item).value_or(false);
    }
    return item;
}

Result<BrowseItem> BrowseSession::item(uint32_t nid, BrowseCancel cancel, uint32_t window_day,
                                       bool agenda_only) {
    auto stable = check_item(nid);
    if (!stable.ok())
        return stable.error();
    const auto type = ltp::nid_type(nid);
    if (type != ltp::kNidTypeNormalMessage && type != ltp::kNidTypeAssocMessage)
        return failure("browse.not_message", nid);
    if (!agenda_only && impl_->roster.nid != nid)
        impl_->roster = {};
    return impl_->read_item(nid, true, std::move(cancel), nullptr, 0, nullptr, window_day,
                            agenda_only);
}
Result<RecipientPage> BrowseSession::recipients(uint32_t nid, uint64_t offset, size_t count,
                                                BrowseCancel cancel) {
    auto stable = check_item(nid);
    if (!stable.ok())
        return stable.error();
    if (!count || count > kBrowsePageSize ||
        (ltp::nid_type(nid) != ltp::kNidTypeNormalMessage &&
         ltp::nid_type(nid) != ltp::kNidTypeAssocMessage))
        return failure("browse.recipient_page");
    if (impl_->roster.nid != nid) {
        auto status = impl_->load_roster(nid, cancel);
        if (!status.ok())
            return status.error();
    }
    const auto& roster = impl_->roster;
    if (offset > roster.rows.size())
        return failure("browse.page_offset");
    RecipientPage result{roster.rows.size(), offset, roster.partial, {}};
    size_t bytes = 0;
    for (size_t i = static_cast<size_t>(offset);
         i < roster.rows.size() && result.rows.size() < count; ++i) {
        const auto& row = roster.rows[i];
        const auto n = row.name.size() + row.address.size();
        // Worst-case JSON escaping is 6:1. Keep each reply within the existing 1 MiB frame.
        if (bytes + n > 128 * 1024)
            break;
        bytes += n;
        result.rows.push_back(row);
    }
    return result;
}
Result<BrowseResource> BrowseSession::resource(uint32_t nid, uint16_t property, uint64_t offset,
                                               size_t count, BrowseCancel cancel) {
    auto stable = check_item(nid);
    if (!stable.ok())
        return stable.error();
    if (!count || count > kBrowseResourceBytes || offset > kBodyInputBytes ||
        (property != 0x1000 && property != 0x1013 && property != 0x1009 && property != 0x007d))
        return util::make_error(ErrorKind::kUnsupported, "browse.resource_range", 0, count);
    const auto type = ltp::nid_type(nid);
    if (type != ltp::kNidTypeNormalMessage && type != ltp::kNidTypeAssocMessage)
        return failure("browse.not_message", nid);
    Result<BrowseResource> resource = failure("browse.missing_resource", property);
    auto status = impl_->properties(
        nid, [&](const ltp::PcRecord& r) { return r.prop_id == property; },
        [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
            ++impl_->metrics.body_reads;
            resource = impl_->read_value(r, values, offset, count, cancel);
            return resource.ok() ? Status{} : Status(resource.error());
        },
        cancel);
    if (!status.ok())
        return status.error();
    return resource;
}
} // namespace openmailstudio::msg
