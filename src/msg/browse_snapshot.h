#pragma once

#include "openmailstudio/msg/browse.h"
#include "openmailstudio/util/file_reader.h"

namespace openmailstudio::msg {
// Hash every byte from the already locked source handle before publishing a session.
util::Result<std::string> browse_snapshot(const util::FileReader& file, const BrowseCancel& cancel,
                                          const BrowseOpenProgress& progress);
}
