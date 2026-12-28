#pragma once
#include "openmailstudio/msg/message_export.h"
struct IStorage;

namespace openmailstudio::msg {
// Only the two PSETID_Common Unicode values; the CLI checks their source binding first.
using MsgAccountValues = std::array<std::vector<uint8_t>, 2>;
// Developer experiment, not a product export. Caller owns the empty compound storage.
// The partial mode omits only explicit no-value properties, with an entry for every omission.
util::Status write_msg_candidate(const MessageExportView&, IStorage*, bool diagnostic_partial,
                                 std::vector<std::string>& omissions,
                                 std::vector<std::string>* outlook_comparison_journal = nullptr,
                                 bool omit_sent_folder = false,
                                 const MsgAccountValues* bound_account = nullptr);
} // namespace openmailstudio::msg
