#pragma once
#include "openmailstudio/msg/body_text.h"

namespace openmailstudio::msg {
// [MS-OXRTFEX] 2.2.3.1–2. Header detection never inspects body text.
bool is_html_rtf(std::string_view rtf);
size_t fromtext_marker_end(std::string_view rtf);
util::Result<std::string> original_rtf_html(std::string_view rtf, uint32_t cp,
                                            const BodyCancel& cancel,
                                            bool* private_glyphs = nullptr,
                                            bool preserve_symbol_markup = false);
// Complete supported native-RTF text only, retaining every explicit paragraph/line.
// Unknown semantics return unsupported; this is distinct from preview/search extraction.
util::Result<std::string> rtf_plain_alternative(std::string_view rtf, uint32_t cp,
                                                const BodyCancel& cancel);
} // namespace openmailstudio::msg
