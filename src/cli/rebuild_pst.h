#pragma once
#include "ost2pst/msg/browse.h"

namespace ost2pst::cli {
// Counts only messages included in this rebuild. At completed == total the new
// PST still needs assembly, flushing and publication.
using RebuildProgress = std::function<void(uint64_t completed, uint64_t total)>;
using OpenCandidate = std::function<util::Result<util::FileReader>()>;
// All three files are exclusive delete-on-close scratch owned by the caller.
util::Status rebuild_pst(msg::BrowseSession&, util::RandomAccessFile& data,
                         util::RandomAccessFile& log, util::RandomAccessFile& image,
                         const std::wstring& scratch, msg::BrowseCancel, const RebuildProgress&,
                         const OpenCandidate&);
} // namespace ost2pst::cli
