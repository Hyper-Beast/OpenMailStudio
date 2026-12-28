#pragma once

#include "openmailstudio/msg/message_export.h"
#include "openmailstudio/util/byte_budget.h"

namespace openmailstudio::msg {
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
} // namespace openmailstudio::msg
