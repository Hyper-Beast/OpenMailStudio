#include "openmailstudio/msg/standalone_file.h"

#include <algorithm>
#include <array>

#include "openmailstudio/util/sha256.h"
#include "openmailstudio/util/win32_path.h"

#include "inline_images.h"

namespace openmailstudio::msg {
util::Status read_eml(StandaloneFile&, std::shared_ptr<const uint8_t>, size_t, BrowseCancel);
util::Status read_msg(StandaloneFile&, std::shared_ptr<const uint8_t>, size_t, BrowseCancel);
namespace {
auto err(const char* key) {
    return util::make_error(util::ErrorKind::kUnsupported, key, 0);
}
void clip(std::string& s, size_t max, bool& truncated) {
    if (s.size() <= max)
        return;
    while (max && (static_cast<unsigned char>(s[max]) & 192) == 128)
        --max;
    s.resize(max);
    truncated = true;
}
bool renderable_image(const util::SharedBytes& payload) {
    if (!payload || !payload->size() || payload->size() > kInlineImageBytes)
        return false;
    // Match image()'s signature check without loading the entire attachment.
    std::array<uint8_t, 8> prefix{};
    auto n = std::min(prefix.size(), size_t(payload->size()));
    return payload->read_at(0, prefix.data(), n).ok() && !raster_mime({prefix.data(), n}).empty();
}
} // namespace
util::Result<std::unique_ptr<StandaloneFile>> StandaloneFile::open(const std::wstring& path,
                                                                   bool msg, BrowseCancel cancel) {
    auto file = util::FileReader::open_stable(util::win32_path(path));
    if (!file.ok())
        return file.error();
    auto out = std::make_unique<StandaloneFile>();
    out->handle = file.take();
    if (out->handle.size() > viewer_limits::standalone_input)
        return err("file.input_limit");
    const size_t size = size_t(out->handle.size());
    if (!size)
        return err("file.format");
    auto mapped = out->handle.map_readonly();
    if (!mapped.ok())
        return mapped.error();
    auto raw = mapped.take();
    util::Sha256 hash;
    for (size_t i = 0; i < size;) {
        if (cancel && cancel())
            return err("browse.canceled");
        auto n = std::min<size_t>(1024 * 1024, size - i);
        hash.update({raw.get() + i, n});
        i += n;
    }
    out->snapshot = util::sha256_hex(hash.digest());
    out->kind = msg ? "msg" : "eml";
    auto& r = out->record;
    r.nid = root;
    r.body_state = "absent";
    auto st = msg ? read_msg(*out, raw, size, cancel) : read_eml(*out, raw, size, cancel);
    if (!st.ok())
        return st.error();
    // Wait for the selected body and all sibling CIDs, including signed MIME in MSG.
    const auto& parts = out->parts;
    if (r.attachments_state == "ok" && (out->rich.kind == "html" || out->rich.kind == "rtf") &&
        std::any_of(parts.begin(), parts.end(), [](const auto& p) { return p.image; })) {
        auto raster = [&](size_t i, size_t cap) {
            const auto& payload = parts[i].payload;
            std::vector<uint8_t> bytes;
            if (payload->size() && payload->size() <= cap) {
                bytes.resize(size_t(payload->size()));
                if (!payload->read_at(0, bytes.data(), bytes.size()).ok())
                    bytes.clear();
            }
            return bytes;
        };
        auto hidden = inline_image_ids(out->rich, r, parts, cancel, raster);
        if (cancel && cancel())
            return err("browse.canceled");
        if (hidden)
            for (size_t i = 0; i < parts.size(); ++i) {
                auto& a = r.attachments[i];
                if (a.hidden || !hidden->contains(a.nid))
                    continue;
                if (cancel && cancel())
                    return err("browse.canceled");
                a.hidden = renderable_image(parts[i].payload);
            }
    }
    r.attachment = std::any_of(r.attachments.begin(), r.attachments.end(),
                               [](const auto& a) { return !a.hidden; });
    clip(r.subject, kDetailHeaderBytes, r.truncated);
    clip(r.sender, kDetailHeaderBytes, r.truncated);
    clip(r.display_name, 1536, r.truncated);
    clip(r.recipients, 1536, r.truncated);
    clip(r.cc, 1536, r.truncated);
    bool cut = false;
    clip(r.body, kBrowseBodyBytes, cut);
    if (cut)
        r.body_state = "truncated";
    return out;
}
void StandaloneFile::attach(std::string name, util::SharedBytes bytes, std::string cid, bool hidden,
                            uint32_t method, bool image) {
    if (parts.size() >= viewer_limits::attachments) {
        record.attachments_state = "truncated";
        return;
    }
    BrowseAttachment a;
    a.nid = static_cast<uint32_t>(parts.size() + 1);
    a.method = method;
    a.hidden = hidden;
    clip(name, 1536, record.truncated);
    a.name = std::move(name);
    if (bytes) {
        a.size = bytes->size();
        a.size_known = true;
        if (bytes->size() > kBrowseAttachmentBytes ||
            bytes->size() > viewer_limits::standalone_payloads - payload_bytes)
            bytes.reset();
        else
            payload_bytes += bytes->size();
    }
    a.by_value = bool(bytes);
    if (!bytes && (method == 1 || method == 5))
        a.state = "unavailable";
    auto id = content_id(cid);
    image = image && id.ok() && a.by_value && method == 1;
    parts.push_back({id.ok() ? id.take() : "", std::move(bytes), image});
    record.attachments.push_back(std::move(a));
}
void StandaloneFile::recipient(BrowseRecipient p) {
    if (p.name.empty() && p.address.empty()) {
        partial_recipients = true;
        return;
    }
    if (envelope.size() >= 2048) {
        partial_recipients = true;
        return;
    }
    clip(p.name, 8192, partial_recipients);
    clip(p.address, 8192, partial_recipients);
    auto* line = p.role == "to" ? &record.recipients : p.role == "cc" ? &record.cc : nullptr;
    if (line && line->size() < 1536) {
        if (!line->empty())
            *line += "; ";
        *line += p.name.empty() ? p.address : p.name;
    }
    envelope.push_back(std::move(p));
}
util::Result<RecipientPage> StandaloneFile::recipients(size_t off, size_t n, bool guests) const {
    if (guests && !calendar_guests)
        return err("file.no_calendar_roster");
    const auto& rows = guests ? *calendar_guests : envelope;
    if (off > rows.size())
        return err("browse.page_offset");
    RecipientPage p;
    p.total = rows.size();
    p.offset = off;
    p.partial = guests ? record.structured_partial : partial_recipients;
    size_t used = 0;
    for (size_t i = off; i < rows.size() && p.rows.size() < n; ++i) {
        used += rows[i].name.size() + rows[i].address.size();
        if (used > 128 * 1024)
            break;
        p.rows.push_back(rows[i]);
    }
    return p;
}
util::Result<util::SharedBytes> StandaloneFile::attachment(uint32_t id) const {
    if (!id || id > parts.size() || !parts[id - 1].payload)
        return err("browse.attachment_unavailable");
    return parts[id - 1].payload;
}
util::Result<InlineImage> StandaloneFile::image(const std::string& cid) const {
    // A missing/unlisted attachment can carry the same CID. Do not guess when
    // the complete list is unavailable, even if a listed image matches.
    if (record.attachments_state != "ok")
        return err("preview.resource_denied");
    const Part* match = nullptr;
    for (auto& part : parts)
        if (!cid.empty() && part.cid == cid) {
            if (match)
                return err("preview.ambiguous_cid");
            match = &part;
        }
    if (!match || !match->payload || match->payload->size() > kInlineImageBytes)
        return err("preview.resource_denied");
    std::vector<uint8_t> b(size_t(match->payload->size()));
    auto read = match->payload->read_at(0, b.data(), b.size());
    if (!read.ok())
        return read.error();
    auto mime = raster_mime({b.data(), b.size()});
    if (mime.empty())
        return err("preview.resource_denied");
    return InlineImage{mime, std::move(b)};
}
BrowseItem StandaloneFile::item(uint32_t day) const {
    auto r = record;
    if (calendar)
        calendar(r, day);
    return r;
}
} // namespace openmailstudio::msg
