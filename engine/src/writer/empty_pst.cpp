// The minimum mailbox is the content build with nothing to convert, so the accepted M4 candidate
// and a content-bearing store come out of the same emitter (src/writer/content.cpp).
#include "openmailstudio/writer/empty_pst.h"

#include <utility>

#include "openmailstudio/writer/content.h"

namespace openmailstudio::writer {

util::Result<EmptyPstImage> build_empty_pst() {
    util::Result<StoreOutcome> outcome = build_store(StoreRequest());
    if (!outcome.ok()) {
        return outcome.error();
    }
    return outcome.take().image;
}

} // namespace openmailstudio::writer
