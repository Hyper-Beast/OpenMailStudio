#pragma once
#include <chrono>
#include <future>

#include "openmailstudio/msg/browse.h"

namespace openmailstudio::msg {
// The engine has synchronous passes without progress callbacks. Keep the
// worker responsive to its host and join before releasing the pinned file.
template <class Pass> auto pst_pass(const BrowseCancel& checkpoint, Pass pass) -> decltype(pass()) {
    auto stopped = [] {
        return util::make_error(util::ErrorKind::kUnsupported, "browse.canceled", 0);
    };
    if (checkpoint && checkpoint())
        return stopped();
    auto pending = std::async(std::launch::async, std::move(pass));
    bool canceled = false;
    while (pending.wait_for(std::chrono::seconds(1)) != std::future_status::ready)
        if (checkpoint && checkpoint())
            canceled = true;
    auto result = pending.get();
    if (canceled || (checkpoint && checkpoint()))
        return stopped();
    return result;
}
util::Status check_existing_pst(const util::FileReader&, const BrowseCancel&,
                                const std::function<void(const char*)>& progress);
util::Status verify_recovered_item(const ltp::LtpReadReport&, ltp::BlockSource&, uint32_t nid,
                                   const std::shared_ptr<util::Workspace>&,
                                   const std::map<std::string, uint64_t>& expected);
} // namespace openmailstudio::msg
