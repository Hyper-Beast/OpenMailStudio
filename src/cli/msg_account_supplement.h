#pragma once
#include "ost2pst/msg/msg_candidate.h"

namespace ost2pst::cli {
util::Result<msg::MsgAccountValues> read_msg_account(const std::wstring& path,
                                                     const std::string& snapshot, uint32_t nid,
                                                     const msg::MessageExportView& view);
}
