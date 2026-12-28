#pragma once

#include <algorithm>
#include <map>
#include <optional>
#include <set>

#include "openmailstudio/msg/browse.h"
#include "openmailstudio/msg/mail_search.h"

namespace openmailstudio::msg {
// A filename is common on inline images. An explicit attachment disposition
// still takes precedence over a reference in the body.
inline bool inline_image_candidate(const std::string& name, const std::string& mime,
                                   const std::string& disposition) {
    if (!disposition.empty() && disposition != "inline" && !disposition.starts_with("inline;"))
        return false;
    if (mime.starts_with("image/"))
        return true;
    const auto dot = name.find_last_of('.');
    static const std::set<std::string> extensions = {".png",  ".jpg", ".jpeg", ".bmp", ".gif",
                                                     ".webp", ".tif", ".tiff", ".ico"};
    return dot != name.npos && extensions.contains(MailQuery::folded(name.substr(dot)));
}

// The parts parallel the complete attachment list, including non-images that
// might make a CID ambiguous. Only stale aliases require reading any payload.
template <class Part, class ReadRaster>
std::optional<std::set<uint32_t>> inline_image_ids(const MailDocument& doc, const BrowseItem& item,
                                                   const std::vector<Part>& parts,
                                                   const BrowseCancel& cancel, ReadRaster read) {
    std::string html(doc.bytes.begin(), doc.bytes.end());
    if (doc.kind == "rtf") {
        auto converted = rtf_font_html(html, doc.codepage, cancel);
        if (!converted.ok())
            return {};
        html = converted.take();
    }
    auto prepared = prepare_preview_html(html, 1, cancel);
    if (!prepared.ok())
        return {};
    std::set<std::string> refs;
    for (const auto& [url, cid] : prepared.value().images)
        refs.insert(cid);
    std::map<std::string, unsigned> counts;
    for (const auto& p : parts)
        if (!p.cid.empty())
            ++counts[p.cid];
    std::vector<size_t> embedded, unreferenced;
    std::set<uint32_t> hidden;
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto& p = parts[i];
        if (!p.image || counts[p.cid] != 1)
            continue;
        if (refs.contains(p.cid)) {
            embedded.push_back(i);
            hidden.insert(item.attachments[i].nid);
        } else if (!item.attachments[i].hidden)
            unreferenced.push_back(i);
    }
    // Some forwarders retain the same inline raster with two sequentially generated
    // CIDs, one no longer used by the HTML. Never suppress by filename, size or CID alone.
    auto family = [](const std::string& id) -> std::string_view {
        const auto at = id.find_last_not_of("0123456789");
        return at != id.npos && at >= 3 && id.size() - 1 - at >= 3
                   ? std::string_view(id).substr(0, at + 1)
                   : std::string_view{};
    };
    std::map<size_t, std::vector<uint8_t>> samples;
    size_t budget = 2 * 1024 * 1024;
    auto raster = [&](size_t i) -> const std::vector<uint8_t>& {
        auto [it, fresh] = samples.try_emplace(i);
        if (!fresh || !budget)
            return it->second;
        const auto cap = std::min<size_t>(budget, 256 * 1024);
        auto& bytes = it->second;
        bytes = read(i, cap);
        budget -= bytes.empty() ? cap : bytes.size();
        if (raster_mime({bytes.data(), bytes.size()}).empty())
            bytes.clear();
        return bytes;
    };
    for (auto i : unreferenced)
        for (auto j : embedded) {
            if (cancel && cancel())
                return {};
            const auto group = family(parts[i].cid);
            if (group.empty() || group != family(parts[j].cid))
                continue;
            const auto& bytes = raster(i);
            if (!bytes.empty() && bytes == raster(j)) {
                hidden.insert(item.attachments[i].nid);
                break;
            }
        }
    return hidden;
}
} // namespace openmailstudio::msg
