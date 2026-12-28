#include "browse_impl.h"
#include "attachment_bytes.h"
#include "attachment_rows.h"

namespace openmailstudio::msg {
Result<std::vector<InlineImageRef>> BrowseSession::inline_images(uint32_t nid,
                                                                 BrowseCancel cancel) {
    auto stable = check_item(nid);
    if (!stable.ok())
        return stable.error();
    auto type = ltp::nid_type(nid);
    if (type != ltp::kNidTypeNormalMessage && type != ltp::kNidTypeAssocMessage)
        return failure("browse.not_message", nid);
    auto ref = impl_->index.nodes.node(nid);
    if (!ref.ok())
        return ref.error();
    std::vector<InlineImageRef> images;
    std::map<std::string, size_t> locations;
    if (!ref.value().bid_sub)
        return images;
    ndb::FailureLog failures(8);
    ndb::BlockReadCounters counts;
    Impl::Blocks blocks(*impl_, counts, failures, cancel);
    ltp::SubnodeStats stats;
    auto entries = ltp::walk_subnode_entries(ref.value().bid_sub, blocks, stats, failures);
    if (!entries.ok())
        return entries.error();
    if (stats.stopped_early || !failures.failures().empty())
        return failure("preview.subnodes");
    size_t attachments = 0;
    for (const auto& entry : entries.value()) {
        if (canceled(cancel))
            return failure("browse.canceled");
        if (ltp::nid_type(entry.nid) != 0x05)
            continue;
        if (++attachments > viewer_limits::attachments)
            return failure("preview.image_count", attachments);
        InlineImageRef image;
        image.nid = static_cast<uint32_t>(entry.nid);
        bool has_cid = false;
        auto read = impl_->properties(
            ltp::NodeRef{entry.nid, entry.bid_data, entry.bid_sub, 0},
            [](const ltp::PcRecord& r) {
                // Microsoft canonical PidTagAttachContentId (3712) / AttachMethod (3705).
                // Never select the payload here. AttachMethod 1 = ATTACH_BY_VALUE.
                // Outlook can include an explicitly absent Content-ID on an ordinary
                // attachment. HNID zero has no value and cannot duplicate an image ID.
                return r.prop_id == 0x3705 ||
                       (!r.value_absent && (r.prop_id == 0x3712 || r.prop_id == 0x3713));
            },
            [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
                auto raw = impl_->read_value(r, values, 0, kBrowseHeaderBytes, cancel);
                if (r.prop_id == 0x3713 && !canceled(cancel)) {
                    // Some Outlook RTF conversions use PidTagAttachContentLocation in
                    // cid: URLs. Only admit a literal, message-local identifier.
                    if (raw.ok() && !raw.value().more) {
                        auto location = text_value(raw.value().bytes, r.prop_type, false);
                        if (location.ok() && !location.value().empty() &&
                            location.value().find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHI"
                                                               "JKLMNOPQRSTUVWXYZ0123456789._-@") ==
                                std::string::npos &&
                            location.value().front() != '.')
                            image.location = location.take();
                    }
                    return {};
                }
                if (!raw.ok())
                    return raw.error();
                const auto& bytes = raw.value().bytes;
                if (raw.value().more)
                    return failure("preview.cid_limit");
                if (r.prop_id == 0x3705) {
                    if (r.prop_type != 3 || bytes.size() != 4)
                        return failure("preview.attach_method");
                    image.method = util::ByteView(bytes.data(), 4).u32(0).value();
                } else {
                    if ((r.prop_type == 0x001f || r.prop_type == 0x001e) &&
                        (bytes.empty() ||
                         (bytes.size() == (r.prop_type == 0x001f ? 2u : 1u) &&
                          std::all_of(bytes.begin(), bytes.end(), [](auto c) { return c == 0; }))))
                        return {}; // Empty string or a single string terminator.
                    has_cid = true;
                    size_t unit = r.prop_type == 0x001f ? 2 : 1;
                    for (size_t i = 0; i + unit < bytes.size(); i += unit)
                        if (!bytes[i] && (unit == 1 || !bytes[i + 1]))
                            return failure("preview.cid");
                    auto decoded = text_value(bytes, r.prop_type, false);
                    if (!decoded.ok())
                        return decoded.error();
                    auto canonical = attachment_cid(decoded.take());
                    if (!canonical.ok())
                        return canonical.error();
                    image.cid = canonical.take();
                }
                return {};
            },
            cancel);
        if (!read.ok()) {
            if (canceled(cancel))
                return failure("browse.canceled");
            // An unreadable attachment can hide the same CID as a readable one. Without its
            // metadata we cannot prove uniqueness; never resolve another payload by omission.
            return util::make_error(ErrorKind::kUnsupported, "preview.image_metadata", 0);
        }
        if (!image.location.empty())
            ++locations[image.location];
        if (!has_cid)
            continue;
        if (images.size() == 64)
            return failure("preview.image_count", images.size() + 1);
        if (image.state == "ok" && image.method != 1)
            image.state = "unsupported";
        images.push_back(std::move(image));
    }
    // RFC 2392 permits duplicate IDs in multipart alternatives; choosing one requires MIME
    // structure we do not have here. Refuse ambiguity rather than selecting by filename/order.
    std::map<std::string, size_t> counts_by_cid;
    for (const auto& image : images)
        if (!image.cid.empty())
            ++counts_by_cid[image.cid];
    for (auto& image : images) {
        if (!image.location.empty() && locations[image.location] != 1)
            image.location.clear();
        if (!image.cid.empty() && counts_by_cid[image.cid] != 1)
            image.state = "ambiguous";
    }
    return images;
}
Result<InlineImage> BrowseSession::rtf_bitmap(uint32_t nid, BrowseCancel cancel) {
    auto stable = check_item(nid);
    if (!stable.ok())
        return stable.error();
    auto message = impl_->index.nodes.node(nid);
    if (!message.ok())
        return message.error();
    BrowseItem meta;
    auto status = impl_->attachment_metadata(message.value(), meta, cancel);
    if (!status.ok())
        return status.error();
    if (meta.attachments_state != "ok")
        return failure("preview.image_metadata");
    uint32_t selected = 0;
    for (const auto& a : meta.attachments) {
        if (a.state != "ok" || (a.positioned_object && selected))
            return failure("preview.image_metadata");
        if (a.positioned_object)
            selected = a.nid;
    }
    if (!selected)
        return failure("preview.image_missing");
    ndb::FailureLog failures(8);
    ndb::BlockReadCounters counts;
    Impl::Blocks blocks(*impl_, counts, failures, cancel);
    ltp::SubnodeStats stats;
    auto child = ltp::find_subnode(message.value().bid_sub, selected, blocks, stats, failures);
    if (!child.ok())
        return child.error();
    uint32_t object = 0, size = 0;
    auto descriptor = impl_->properties(
        {selected, child.value().bid_data, child.value().bid_sub, 0},
        [](const auto& r) { return r.prop_id == 0x3701 && r.prop_type == 0x000d; },
        [&](const auto& r, ltp::ValueSource& values) -> Status {
            auto raw = impl_->read_value(r, values, 0, 8, cancel);
            if (!raw.ok() || raw.value().more || raw.value().bytes.size() != 8)
                return failure("preview.image_metadata");
            util::ByteView bytes(raw.value().bytes.data(), 8);
            object = bytes.u32(0).value();
            size = bytes.u32(4).value();
            return {};
        },
        cancel);
    if (!descriptor.ok())
        return descriptor.error();
    // OST object data and PST LTP subnodes use different local NID types.
    if ((ltp::nid_type(object) != 9 && ltp::nid_type(object) != 0x1f) || size < 512 ||
        size > kInlineImageBytes)
        return failure("preview.image_format");
    auto data = ltp::find_subnode(child.value().bid_sub, object, blocks, stats, failures);
    if (!data.ok() || data.value().bid_sub)
        return failure("preview.image_metadata");

    // Open structured storage as bytes only. Never activate the object, follow
    // links or ask an installed OLE server to render an untrusted payload.
    using Microsoft::WRL::ComPtr;
    ComPtr<ILockBytes> memory;
    ULARGE_INTEGER length{};
    length.QuadPart = size;
    if (FAILED(CreateILockBytesOnHGlobal(nullptr, TRUE, &memory)) ||
        FAILED(memory->SetSize(length)))
        return failure("preview.image_limit");
    ++impl_->metrics.attachment_payload_reads;
    ltp::DataTreeCounters trees;
    ULARGE_INTEGER cursor{};
    auto copied = ltp::stream_data_tree(
        blocks, data.value().bid_data, impl_->index.profile, trees, failures,
        [&](util::ByteView part) -> Status {
            if (canceled(cancel))
                return failure("browse.canceled");
            ULONG written = 0;
            if (part.size() > size - cursor.QuadPart ||
                FAILED(memory->WriteAt(cursor, part.data(), static_cast<ULONG>(part.size()),
                                       &written)) ||
                written != part.size())
                return failure("preview.image_limit");
            cursor.QuadPart += written;
            return {};
        });
    if (!copied.ok())
        return copied.error();
    if (cursor.QuadPart != size)
        return failure("preview.image_metadata");
    ComPtr<IStorage> storage;
    ComPtr<IStream> contents;
    constexpr auto mode = STGM_READ | STGM_SHARE_EXCLUSIVE;
    STATSTG info{};
    if (FAILED(StgOpenStorageOnILockBytes(memory.Get(), nullptr, mode, nullptr, 0, &storage)) ||
        FAILED(storage->OpenStream(L"CONTENTS", nullptr, mode, 0, &contents)) ||
        FAILED(contents->Stat(&info, STATFLAG_NONAME)) || info.cbSize.QuadPart < 54 ||
        info.cbSize.QuadPart > size)
        return failure("preview.image_format");
    std::array<uint8_t, 54> header{};
    ULONG got = 0;
    if (FAILED(contents->Read(header.data(), 54, &got)) || got != 54)
        return failure("preview.image_format");
    // Accept only a BMP file with a BITMAPINFOHEADER and packed RGB rows.
    util::ByteView bmp(header.data(), header.size());
    const auto width = bmp.u32(18).value(), height = bmp.u32(22).value();
    const auto depth = bmp.u16(28).value();
    if (bmp.u16(0).value() != 0x4d42 || bmp.u32(2).value() != info.cbSize.LowPart ||
        bmp.u32(10).value() != 54 || bmp.u32(14).value() != 40 || !width || !height ||
        width > 16384 || height > 16384 || bmp.u16(26).value() != 1 ||
        (depth != 24 && depth != 32) || bmp.u32(30).value() ||
        54 + ((uint64_t(width) * depth + 31) / 32) * 4 * height != info.cbSize.QuadPart)
        return failure("preview.image_format");
    InlineImage image{"image/bmp", {}};
    image.bytes.resize(info.cbSize.LowPart);
    std::copy(header.begin(), header.end(), image.bytes.begin());
    for (size_t i = header.size(); i < image.bytes.size();) {
        if (canceled(cancel))
            return failure("browse.canceled");
        const auto count = static_cast<ULONG>(std::min<size_t>(65536, image.bytes.size() - i));
        if (FAILED(contents->Read(image.bytes.data() + i, count, &got)) || got != count)
            return failure("preview.image_format");
        i += count;
    }
    return image;
}
Result<InlineImage> BrowseSession::inline_image(uint32_t nid, const std::string& cid,
                                                size_t input_limit, BrowseCancel cancel) {
    if (!input_limit || input_limit > kInlineImageBytes)
        return failure("preview.image_limit", input_limit);
    auto canonical = content_id(cid);
    if (!canonical.ok())
        return canonical.error();
    auto refs = inline_images(nid, cancel);
    if (!refs.ok())
        return refs.error();
    auto image = std::find_if(refs.value().begin(), refs.value().end(),
                              [&](const auto& entry) { return entry.cid == canonical.value(); });
    const bool by_location = image == refs.value().end();
    if (by_location)
        image = std::find_if(refs.value().begin(), refs.value().end(), [&](const auto& entry) {
            return entry.location == canonical.value();
        });
    // Some RTF writers reuse one CID for multiple distinct image locations.
    // inline_images already removes every non-unique location. A direct
    // match on a duplicated CID still fails, even if it is also a location.
    if (image == refs.value().end() || image->method != 1 ||
        (image->state != "ok" && !(by_location && image->state == "ambiguous")))
        return util::make_error(ErrorKind::kUnsupported, "preview.image_unavailable", 0);
    auto message = impl_->index.nodes.node(nid);
    if (!message.ok())
        return message.error();
    ndb::FailureLog failures(8);
    ndb::BlockReadCounters counts;
    Impl::Blocks blocks(*impl_, counts, failures, cancel);
    ltp::SubnodeStats stats;
    auto attachment =
        ltp::find_subnode(message.value().bid_sub, image->nid, blocks, stats, failures);
    if (!attachment.ok())
        return attachment.error();
    InlineImage result;
    bool present = false;
    auto read = impl_->properties(
        ltp::NodeRef{attachment.value().nid, attachment.value().bid_data,
                     attachment.value().bid_sub, 0},
        [](const ltp::PcRecord& r) { return r.prop_id == 0x3701; },
        [&](const ltp::PcRecord& r, ltp::ValueSource& values) -> Status {
            // Only the selected message's unique by-value CID may resolve binary data.
            if (r.prop_type != 0x0102)
                return failure("preview.image_type");
            ++impl_->metrics.attachment_payload_reads;
            auto raw = impl_->read_value(r, values, 0, input_limit, cancel);
            if (!raw.ok())
                return raw.error();
            if (raw.value().more)
                return failure("preview.image_limit", input_limit);
            auto value = raw.take();
            result.mime = raster_mime(util::ByteView(value.bytes.data(), value.bytes.size()));
            if (result.mime.empty())
                return util::make_error(ErrorKind::kUnsupported, "preview.image_format", 0);
            result.bytes = std::move(value.bytes);
            present = true;
            return {};
        },
        cancel);
    if (!read.ok())
        return read.error();
    if (!present)
        return failure("preview.image_missing");
    return result;
}
} // namespace openmailstudio::msg
