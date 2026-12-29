#pragma once

#include <map>
#include <optional>

#include "openmailstudio/writer/store.h"

namespace openmailstudio::writer {

// A complete, checked local tree. NIDs are scoped to this tree. No source
// BIDs, offsets, allocation maps, padding or index blocks enter the writer.
struct RecoveredSubnode {
    uint32_t nid = 0;
    std::vector<StoreBlock> blocks;
    std::vector<RecoveredSubnode> children;
};

// Keyed by the *source* top-level attachment row. Consumed once by build_item_plan.
struct RecoveredAttachments {
    std::map<uint32_t, RecoveredSubnode> objects;
    // Deep recovery only. When the parent and every attachment are safe,
    // the entire local tree moves here, leaving objects empty.
    std::optional<RecoveredSubnode> whole;
};
} // namespace openmailstudio::writer
