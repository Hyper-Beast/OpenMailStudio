#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "openmailstudio/msg/body_text.h"
#include "openmailstudio/util/byte_view.h"
#include "openmailstudio/util/status.h"

namespace openmailstudio::msg {
inline constexpr size_t kInlineImageBytes = viewer_limits::image_file;
struct MailDocument {
    std::string kind; // html/plain are UTF-8; rtf is the original decompressed RTF.
    std::vector<uint8_t> bytes;
    uint32_t codepage = 0;
    bool html_encoding_fallback = false;
};
// Convert a complete selected form for the isolated renderer. Set simplified
// when only the export-verified text alternative can be recovered from RTF.
util::Result<std::string> reader_markup(const MailDocument&, bool& simplified, BodyCancel cancel = {},
                                        bool* bitmap = nullptr);
struct InlineImageRef {
    uint32_t nid = 0, method = 0;
    std::string cid, state = "ok", location;
};
struct InlineImage {
    std::string mime;
    std::vector<uint8_t> bytes;
};
struct PreparedHtml {
    std::string html;
    bool external_images=false;
    // Exact display URI -> canonical message-local Content-ID. Not an export representation.
    std::map<std::string, std::string> images;
    // Embedded raster bytes use the same per-document URL space, never CID lookup.
    std::map<std::string, InlineImage> embedded;
};
// Rewrite img/src CID and raster data URLs. Optionally mark bare HTTP(S) text. The caller
// supplies a new numeric generation for every displayed document and denies all other resources.
util::Result<PreparedHtml> prepare_preview_html(const std::string& html, uint64_t generation,
                                                BodyCancel cancel = {}, bool mark_links = false);
// RFC 2392: CID identity is case-sensitive, percent escapes belong to a cid URL, not
// the stored Content-ID. No filesystem path, filename or cross-message fallback.
util::Result<std::string> content_id(const std::string& value, bool url = false);
// Raster allowlist only; validation of the encoded image belongs to the isolated renderer.
std::string raster_mime(util::ByteView bytes);
} // namespace openmailstudio::msg
