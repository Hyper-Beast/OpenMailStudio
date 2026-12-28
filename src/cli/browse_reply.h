#pragma once
#include <span>
#include "../gui/browse_protocol.h"
#include "openmailstudio/msg/browse.h"

namespace openmailstudio::cli {
struct BrowseReply {
    gui::Json data = gui::browse::object();
    std::string status = "ok";
    void error(std::string code);
    void report(const util::DataError& e);
};
gui::Json item_json(const msg::BrowseItem& item, bool body);
gui::Json search_json(const msg::MailSearchProgress& progress);
inline std::string chunk_hex(std::span<const uint8_t> bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(bytes.size() * 2);
    for (auto b : bytes) {
        hex += digits[b >> 4];
        hex += digits[b & 15];
    }
    return hex;
}
} // namespace openmailstudio::cli
