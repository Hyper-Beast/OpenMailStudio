#pragma once
#include <memory>

#include "rebuild_pst.h"

namespace openmailstudio::cli {
// Preparing never publishes. UI commits only while session/selection/request still match.
class PreparedMessageExport {
  public:
    ~PreparedMessageExport();
    static util::Result<std::unique_ptr<PreparedMessageExport>>
    prepare(msg::BrowseSession& source, uint32_t nid, const std::wstring& destination,
            const std::string& format, msg::ExportCancel cancel = {},
            const RebuildProgress& progress = {}, bool allow_space_estimate = false);
    util::Status commit(msg::BrowseSession& source, msg::ExportCancel cancel = {});
    uint64_t size() const;
    const std::string& format() const;
    const std::vector<std::string>& notices() const;

  private:
    struct Impl;
    explicit PreparedMessageExport(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
int run_message_export(int argc, wchar_t** argv);
} // namespace openmailstudio::cli
