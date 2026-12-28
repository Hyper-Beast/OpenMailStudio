#pragma once
#include "openmailstudio/msg/msg_candidate.h"

namespace openmailstudio::cli {
util::Result<msg::MsgAccountValues> read_msg_account(const std::wstring& path,
                                                     const std::string& snapshot, uint32_t nid,
                                                     const msg::MessageExportView& view);
}
