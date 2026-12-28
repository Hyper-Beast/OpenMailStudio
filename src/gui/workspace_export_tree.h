#pragma once
#include <memory>

#include "openmailstudio/util/output_directory.h"

#include "workspace_attachment.h"

namespace openmailstudio::gui::ws {
class FolderExportTree {
    util::OutputDirectory root;
    std::vector<std::pair<std::filesystem::path, std::shared_ptr<void>>> branch;
    std::unique_ptr<util::PendingOutput> report;
    std::wstring reportPath;
    bool reportIncomplete = false;

  public:
    bool record_failure(uint32_t nid, std::string subject, std::string code) {
        // An incomplete list must never be advertised as the complete failure report.
        if (reportIncomplete)
            return false;
        reportIncomplete = true;
        if (branch.empty() || !root.current())
            return false;
        bool first = !report;
        if (first) {
            GUID id{};
            wchar_t name[40]{};
            if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, 40))
                return false;
            auto path = std::filesystem::path(root.path()) /
                        (L"OpenMailStudio-export-" + std::wstring(name) + L".txt");
            report = std::make_unique<util::PendingOutput>();
            if (!report->open(root.path())) return false;
            reportPath = path.wstring();
        }
        const auto rel = branch.back().first.lexically_relative(root.path()).u8string();
        auto sanitize = [](std::string s) {
            for (auto& c : s)
                if (static_cast<unsigned char>(c) < 32)
                    c = ' ';
            return s;
        };
        std::string line = first ? "\xef\xbb\xbf"
                                   "Folder\tSubject\tMessage ID\tError\r\n"
                                 : "";
        line += sanitize(std::string(rel.begin(), rel.end())) + '\t' +
                sanitize(std::move(subject)) + '\t' + std::to_string(nid) + '\t' +
                sanitize(std::move(code)) + "\r\n";
        DWORD n = 0;
        if (!WriteFile(report->h, line.data(), static_cast<DWORD>(line.size()), &n, nullptr) ||
            n != line.size())
            return false;
        reportIncomplete = false;
        return true;
    }
    const std::wstring& failure_path() const { return reportPath; }
    const std::wstring& root_path() const { return root.selected(); }
    bool connected() const { return root.current(); }
    bool finish_report() {
        if (reportIncomplete) return false;
        if (!report) return true;
        reportIncomplete = !FlushFileBuffers(report->h) || !root.current() ||
                           report->publish_to(reportPath) != 0;
        report.reset();
        return !reportIncomplete;
    }
    bool begin(const std::wstring& directory) {
        if (!root.open(directory, true))
            return false;
        branch.clear();
        return true;
    }
    bool enter(size_t depth, uint32_t nid, const std::wstring& label) {
        if (root.path().empty() || !nid || depth > branch.size() || !root.current())
            return false;
        branch.resize(depth);
        const auto parent =
            branch.empty() ? std::filesystem::path(root.path()) : branch.back().first;
        const auto leaf = std::filesystem::path(mail_file_suggestion(label)).stem().wstring();
        auto directory = parent / leaf;
        if (directory.native().size() + 240 > 32760) return false;
        if (!CreateDirectoryW(directory.c_str(), nullptr)) {
            if (GetLastError() != ERROR_ALREADY_EXISTS)
                return false;
            const auto base = leaf + L" - " + std::to_wstring(nid);
            for (unsigned i = 1; ; ++i) {
                directory = parent / (i == 1 ? base : base + L" (" + std::to_wstring(i) + L")");
                if (CreateDirectoryW(directory.c_str(), nullptr)) break;
                if (GetLastError() != ERROR_ALREADY_EXISTS || i == 999) return false;
            }
        }
        HANDLE h = CreateFileW(directory.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        std::shared_ptr<void> pin(h, CloseHandle);
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(h, &info) ||
            !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return false;
        branch.emplace_back(std::move(directory), std::move(pin));
        return true;
    }
    std::filesystem::path current() const {
        if (branch.empty())
            return {};
        // Keep the selected drive in the worker request. Its prepare/commit
        // check must also notice a disconnect after the last host-side check.
        return std::filesystem::path(root.selected()) /
               branch.back().first.lexically_relative(root.path());
    }
};
} // namespace openmailstudio::gui::ws
