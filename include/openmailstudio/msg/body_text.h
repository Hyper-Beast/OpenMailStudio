#pragma once
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "openmailstudio/msg/viewer_limits.h"
#include "openmailstudio/util/byte_view.h"
#include "openmailstudio/util/status.h"

namespace openmailstudio::msg {
inline constexpr size_t kBodyInputBytes = viewer_limits::body_input;
inline constexpr size_t kBodyTextBytes = viewer_limits::body_text;
using BodyCancel = std::function<bool()>;
enum class BodyKind { plain, html, rtf };
enum class BodyGap : unsigned { input_limit, output_limit, html_markup, html_element, html_conditional,
    inline_css, stylesheet, external_css, html_title, html_entity, rtf_control, rtf_symbol, alternate_body, count };
inline constexpr const char* body_gap_names[]{"input_limit","output_limit","html_markup","html_element",
    "html_conditional","inline_css","stylesheet","external_css","html_title","html_entity","rtf_control","rtf_symbol","alternate_body"};
static_assert(sizeof(body_gap_names)/sizeof(*body_gap_names)==static_cast<unsigned>(BodyGap::count));
struct BodyText {
    std::string text;
    // Search only: text whose visibility depends on HTML/RTF or the client.
    // A NUL is an internal boundary between independent alternatives, never UI text.
    std::string possible;
    std::string kind = "none";
    bool complete = true;
    uint32_t gaps=0;
    bool encapsulated_html=false;
    void partial(BodyGap reason) {complete=false;gaps|=1u<<static_cast<unsigned>(reason);}
};
// No UI, browser, external resources, files or network. Codepage zero accepts ASCII/UTF-8 only.
util::Result<std::string> decode_mail_text(util::ByteView bytes, uint32_t codepage,
                                           bool truncated = false);
util::Result<std::string> decode_utf16_text(util::ByteView bytes, bool truncated = false);
// Decode HTML without stripping markup. Report when an in-band declaration
// was needed to recover bytes with neither a stored codepage nor a BOM.
util::Result<std::string> decode_html_source(util::ByteView bytes, uint32_t codepage = 0,
                                             bool truncated = false, bool* used_meta = nullptr);
util::Result<std::vector<uint8_t>> decompress_rtf(util::ByteView bytes, BodyCancel cancel = {});
util::Result<BodyText> extract_raw_rtf(std::string_view source,uint32_t codepage,BodyCancel cancel={},
                                      bool for_search=false,bool contact_notes=false);
// Bounded, presentation-only HTML from supported decompressed RTF; never used for export.
util::Result<std::string> rtf_font_html(std::string_view rtf, uint32_t codepage=0,
                                        BodyCancel cancel={}, bool* bitmap=nullptr);
util::Result<BodyText> extract_body_text(BodyKind kind, util::ByteView bytes, uint32_t codepage = 0,
                                         bool truncated = false, BodyCancel cancel = {}, bool for_search=false,
                                         bool contact_notes=false);
} // namespace openmailstudio::msg
