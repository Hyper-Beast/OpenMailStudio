#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace openmailstudio::msg {
// Diagnostic encoder for the CP936 paragraph subset. Return no projection if
// the format is unsupported or the encapsulated HTML cannot be recovered exactly.
std::optional<std::vector<uint8_t>> msg_html_rtf936(std::string_view encoded,
                                                    std::string_view decoded);
std::optional<std::vector<uint8_t>> msg_lzfu_compress(std::string_view rtf);
std::optional<std::vector<uint8_t>> msg_plain_rtf(std::span<const uint8_t> utf16le);
inline constexpr size_t kMsgEncapsulationInput = 4 * 1024 * 1024;
inline constexpr size_t kMsgRtfBytes = 16 * 1024 * 1024;
struct MsgHtmlBodies {
    std::vector<uint8_t> plain, rtf;
};
// Additional synchronized body representations. Keep the native HTML stream.
std::optional<MsgHtmlBodies> msg_encapsulate_html(std::span<const uint8_t> html, uint32_t cpid);
struct MsgEditorBody {
    std::string text;
    std::vector<uint8_t> rtf;
};
std::optional<MsgEditorBody> msg_editor_html936(std::string_view ascii, uint32_t source_cpid);
std::optional<std::vector<uint8_t>> msg_meeting_plain(std::span<const uint8_t> packed);
} // namespace openmailstudio::msg
