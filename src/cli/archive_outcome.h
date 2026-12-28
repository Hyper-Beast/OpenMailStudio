#pragma once
#include <filesystem>
#include <fstream>

#include "openmailstudio/archive.h"

#include "../gui/browse_protocol.h"

namespace openmailstudio::cli {
// Shared by the result reducer and the workspace handoff. Index by the durable
// input ordinal and its hash, never by the display name or the current view.
struct SourceOutcome {
    uint64_t enumerated = 0, excluded = 0, duplicates = 0, written = 0, failed = 0;
    uint64_t remaining() const { return enumerated - excluded - duplicates - written - failed; }
    gui::Json json() const {
        namespace wire = gui::browse;
        auto row = wire::object();
        row.object = {
            {"enumerated", wire::number(enumerated)}, {"excluded", wire::number(excluded)},
            {"duplicates", wire::number(duplicates)}, {"written", wire::number(written)},
            {"failed", wire::number(failed)},         {"remaining", wire::number(remaining())}};
        return row;
    }
};
inline bool reconcile_volume(const std::wstring& path, const archive::Plan& plan, size_t volume,
                             uint64_t expectedWritten, std::vector<SourceOutcome>& totals) {
    std::ifstream input(std::filesystem::path(path + L".items.jsonl"), std::ios::binary);
    std::string line;
    size_t i = 0;
    uint64_t written = 0;
    auto next = totals;
    // Only the projection prefix precedes verbose item diagnostics. Bound each line.
    std::vector<char> buffer(65536);
    while (i < plan.sources.size() && input.getline(buffer.data(), buffer.size())) {
        auto row = gui::parse_json(buffer.data());
        if (!row)
            return false;
        auto kind = row->string_at("kind");
        if (kind != "source") {
            if (kind != "item_map" && kind != "folder_map" && kind != "duplicate")
                return false;
            continue;
        }
        const auto& selection = plan.volumes.at(volume).selections.at(i);
        auto& summary = next.at(i);
        const auto ok = row->uint_at("written"), failed = row->uint_at("failed");
        if (row->uint_at("source") != i || row->uint_at("volume") != volume + 1 ||
            row->string_at("sha256") != util::sha256_hex(plan.sources[i].hash) ||
            row->uint_at("enumerated") != summary.enumerated ||
            row->uint_at("excluded") != summary.excluded ||
            row->uint_at("duplicates") != selection.duplicates.size() || !ok || !failed ||
            *ok > selection.items.size() || *failed != selection.items.size() - *ok ||
            summary.remaining() < selection.items.size() + selection.duplicates.size())
            return false;
        written += *ok;
        summary.written += *ok;
        summary.failed += *failed;
        summary.duplicates += selection.duplicates.size();
        ++i;
    }
    if (i != plan.sources.size() || written != expectedWritten)
        return false;
    totals = std::move(next);
    return true;
}
} // namespace openmailstudio::cli
