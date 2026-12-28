#pragma once
#include "openmailstudio/msg/message_export.h"

namespace openmailstudio::msg {
inline constexpr std::array<uint8_t, 16> kMsgPsetCommon{8,    0x20, 6, 0, 0, 0, 0, 0,
                                                        0xc0, 0,    0, 0, 0, 0, 0, 0x46};
std::array<uint16_t, 2> msg_account_name_ids(const ltp::LtpReadReport& index);
inline constexpr char16_t kMsgCorrelatorName[] = u"InTransitMessageCorrelator";
uint16_t msg_correlator_name_id(const ltp::LtpReadReport& index);
// Read the two synchronization properties of this NID from its own parent contents row.
// Retain provenance separately from the message PC; used by the developer MSG reader only.
util::Result<std::vector<SubsetValue>> msg_contents_revision(const ltp::LtpReadReport& index,
                                                             ltp::BlockSource& blocks,
                                                             const SubsetMessage& message,
                                                             const ExportCancel& cancel);
} // namespace openmailstudio::msg
