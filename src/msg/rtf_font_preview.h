#pragma once
#include <algorithm>
#include <map>

#include "openmailstudio/msg/body_text.h"

namespace openmailstudio::msg {
// A display-only sink for the existing bounded RTF tokenizer. Never feed RTF, field
// instructions, objects, or arbitrary RTF-derived markup to a browser or RichEdit.
struct RtfType {
    int font = -1, halfPoints = 0;
    bool bold = false, italic = false, underline = false;
    bool operator==(const RtfType&) const = default;
};
struct RtfFontTable {
    struct Font {
        std::string name;
        uint32_t cp = 0;
        bool explicit_cp = false;
        bool invalid_name = false;
    };
    std::map<int, Font> fonts;
    int defaultFont = 0;
};
class RtfFontPreview : public RtfFontTable {
  public:
    bool full = false;
    bool allow_bitmap = false, bitmap = false;
    bool placeholder() {
        if (!allow_bitmap || bitmap || html.size() > kBodyInputBytes - 128)
            return false;
        if (hasSpan)
            html += "</span>";
        hasSpan = false;
        html += "<img src=\"cid:rtf-ole\" style=\"max-width:100%;height:auto\">";
        bitmap = true;
        return true;
    }
    std::string html = "<!doctype html><meta charset=utf-8><body "
                       "style=\"white-space:pre-wrap;overflow-wrap:anywhere\">";
    void append(RtfType type, std::string_view text) {
        if (text.empty() || full)
            return;
        if (type.font < 0)
            type.font = defaultFont;
        if (!hasSpan || !(type == last)) {
            if (hasSpan)
                html += "</span>";
            html += "<span style=\"";
            const auto f = fonts.find(type.font);
            if (f != fonts.end() && !f->second.name.empty())
                html += "font-family:'" + f->second.name + "';";
            if (type.halfPoints)
                html += "font-size:" + std::to_string(type.halfPoints / 2) +
                        ((type.halfPoints % 2) ? ".5" : "") + "pt;";
            if (type.bold)
                html += "font-weight:bold;";
            if (type.italic)
                html += "font-style:italic;";
            if (type.underline)
                html += "text-decoration:underline;";
            html += "\">";
            last = type;
            hasSpan = true;
        }
        for (char c : text) {
            if (html.size() > kBodyInputBytes - 32) {
                full = true;
                return;
            }
            if (c == '<')
                html += "&lt;";
            else if (c == '>')
                html += "&gt;";
            else if (c == '&')
                html += "&amp;";
            else
                html += c;
        }
    }
    void name(int id, std::string_view decoded) {
        // Font family values are quoted CSS embedded in an HTML attribute. Accept ordinary
        // UTF-8 names only, never CSS operators, escapes, quotes or entities.
        if (id < 0 || fonts.at(id).invalid_name)
            return;
        auto& family = fonts.at(id).name;
        for (unsigned char c : decoded) {
            if (c == ';')
                break;
            if (family.size() >= 192) {
                full = true;
                break;
            }
            if (c >= 128 || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == ' ' || c == '_' || c == '-')
                family += static_cast<char>(c);
        }
    }
    std::string finish() {
        if (hasSpan)
            html += "</span>";
        html += "</body>";
        return std::move(html);
    }

  private:
    bool hasSpan = false;
    RtfType last{};
};
} // namespace openmailstudio::msg
