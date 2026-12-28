#include "browse_snapshot.h"

#include "ost2pst/util/sha256.h"

namespace ost2pst::msg {
util::Result<std::string> browse_snapshot(const util::FileReader& file, const BrowseCancel& cancel,
                                          const BrowseOpenProgress& progress) {
    auto digest = util::sha256_file(file, [&](uint64_t done, uint64_t total) -> util::Status {
        if (cancel && cancel())
            return util::make_error(util::ErrorKind::kBadField, "browse.canceled", done);
        if (progress)
            progress(done, total);
        return {};
    });
    if (!digest.ok())
        return digest.error();
    return util::sha256_hex(digest.value());
}
} // namespace ost2pst::msg
