#pragma once

#include "ost2pst/msg/message_export.h"
#include "ost2pst/util/byte_budget.h"

namespace ost2pst::msg {
inline constexpr unsigned kExportEmbeddedDepth = 4;
inline uint64_t object_payload_size(const SubsetAttachment& attachment) {
    return attachment.object_source ? attachment.object_source->size()
                                    : attachment.object_data.size();
}

class ExportContentBudget {
  public:
    bool add(uint64_t size) { return budget_.reserve(size, "export.content_limit").ok(); }
    bool add_message(const SubsetMessage& message, unsigned depth = 0);
    uint64_t used() const { return budget_.used(); }

  private:
    util::ByteBudget budget_{kExportContentBytes};
};
} // namespace ost2pst::msg
