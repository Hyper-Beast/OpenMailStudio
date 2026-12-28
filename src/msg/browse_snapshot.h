#pragma once

#include "ost2pst/msg/browse.h"
#include "ost2pst/util/file_reader.h"

namespace ost2pst::msg {
// Hash every byte from the already locked source handle before publishing a session.
util::Result<std::string> browse_snapshot(const util::FileReader& file, const BrowseCancel& cancel,
                                          const BrowseOpenProgress& progress);
}
