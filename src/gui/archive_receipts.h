#pragma once
#include <filesystem>

#include "openmailstudio/util/win32_path.h"

#include "browse_protocol.h"

namespace openmailstudio::gui {
// The worker normally observes the stop byte at its next checkpoint. Allow
// publication to finish its receipt, but bound cancellation after a stalled I/O.
inline constexpr DWORD archiveCancelGraceMs = 5000;

// Each execution starts with a fresh accumulator, including resume. A receipt
// belongs to this worker invocation, even when its PST was published earlier.
struct ArchiveReceipts {
    Json rows = browse::array(), outcomes;

    bool observe(const Json& progress, const Json& preview) {
        auto row = progress.at("receipt");
        if (!row)
            return true;
        auto volumes = preview.at("volumes"), totals = progress.at("outcomes");
        if (!volumes || rows.array.size() >= volumes->array.size() || !totals ||
            totals->kind != Json::Kind::kArray || row->kind != Json::Kind::kObject ||
            progress.uint_at("completed") != rows.array.size() + 1 ||
            progress.string_at("digest") != preview.string_at("digest"))
            return false;
        rows.array.push_back(*row);
        outcomes = *totals;
        return true;
    }

    // Only acknowledged volumes are candidates for recovery. Verification of
    // the plan, files and on-disk reports is still mandatory before returning.
    Json interrupted(const Json& preview) const {
        auto result = browse::object();
        for (auto key : {"digest", "volumes", "selected", "excluded", "duplicates", "unreadable",
                         "uncertain", "reasons"})
            if (auto value = preview.at(key))
                result.object[key] = *value;
        result.object["event"] = browse::string("result");
        result.object["error"] = browse::string("worker_failed");
        result.object["exit"] = browse::number(1);
        result.object["completed"] = result.object["published"] = browse::number(rows.array.size());
        result.object["results"] = rows;
        result.object["outcomes"] = outcomes;
        return result;
    }

    template <class Path>
    bool verify(const Json& preview, const Json& terminal, Path pathAt) const {
        auto expected = preview.at("volumes"), volumes = terminal.at("volumes"),
             results = terminal.at("results");
        auto code = terminal.uint_at("exit"), published = terminal.uint_at("published");
        auto digest = preview.string_at("digest");
        if (!code || !expected || !volumes || *expected != *volumes || digest.empty() ||
            terminal.string_at("digest") != digest || !results || *results != rows ||
            !terminal.at("outcomes") || *terminal.at("outcomes") != outcomes ||
            rows.array.empty() || terminal.uint_at("completed") != rows.array.size() ||
            !published || *published < rows.array.size() || *published > volumes->array.size())
            return false;
        uint64_t worst = 0;
        for (size_t i = 0; i < rows.array.size(); ++i) {
            const auto& row = rows.array[i];
            auto count = volumes->array[i].uint_at("count"), written = row.uint_at("written");
            auto status = row.string_at("status");
            auto path = util::win32_path(pathAt(i));
            std::error_code ec;
            if (!count || !written || *written > *count ||
                row.uint_at("failed") != *count - *written ||
                (status != "complete" && status != "incomplete") ||
                (status == "complete" && *written != *count) ||
                !std::filesystem::is_regular_file(path, ec) ||
                std::to_string(std::filesystem::file_size(path, ec)) != row.string_at("size") || ec)
                return false;
            auto report = read_report(path + L".report.json");
            uint64_t rc = status == "complete" ? 0 : 3;
            if (!report || row.string_at("run").empty() ||
                report->string_at("run_id") != row.string_at("run") ||
                report->string_at("source_sha256") != digest ||
                report->string_at("status") != status || report->uint_at("exit_code") != rc ||
                report->uint_at("terminal") != count ||
                report->uint_at("converted_normal").value_or(0) +
                        report->uint_at("converted_fai").value_or(0) !=
                    *written ||
                report->string_at("internal_verification") != "passed")
                return false;
            worst = std::max(worst, rc);
        }
        return (*code != 0 && *code != 3) ||
               (*code == worst && rows.array.size() == volumes->array.size());
    }
};
} // namespace openmailstudio::gui
