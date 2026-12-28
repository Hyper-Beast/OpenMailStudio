#pragma once
#include "openmailstudio/util/status.h"
#include <span>

namespace openmailstudio::msg {
// Complete source values, before MIME encoding, line normalization or display sanitization.
util::Result<std::string> decode_source_bytes(std::span<const uint8_t> bytes, uint32_t cp);
util::Result<std::string> decode_source_string(std::span<const uint8_t> bytes, uint16_t id,
                                               uint16_t type, uint32_t message_cp, size_t cap);
// PidTagHtml (binary): a BOM overrides InternetCodepage / MessageCodepage.
void consume_html_bom(std::span<const uint8_t>& bytes, uint32_t& cp);
}
