#pragma once

#include "openmailstudio/msg/browse.h"
#include "openmailstudio/writer/recovered_attachments.h"

namespace openmailstudio::msg {
util::Status preserve_embedded(const ltp::LtpReadReport&, ltp::BlockSource&, ndb::FailureLog&,
                               const SubsetMessage&, writer::RecoveredAttachments&,
                               const BrowseCancel&, bool preserve_parent);
} // namespace openmailstudio::msg
