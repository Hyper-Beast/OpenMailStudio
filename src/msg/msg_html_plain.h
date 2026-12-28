#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace ost2pst::msg {
// Diagnostic MSG writer only. Undefined projection returns nullopt; the source
// HTML remains intact. Input is strictly decoded UTF-8, not arbitrary markup.
std::optional<std::string> msg_html_plain(std::string_view html, bool allow_final_cid = false);
} // namespace ost2pst::msg
