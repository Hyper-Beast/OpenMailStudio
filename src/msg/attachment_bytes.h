#pragma once
#include <cstring>

#include "openmailstudio/util/value_spool.h"

namespace openmailstudio::msg {
class AttachmentBytes final : public util::ByteSource {
  public:
    using Read = std::function<util::Status(size_t, uint8_t*, size_t)>;
    AttachmentBytes(size_t size, Read read) : size_(size), read_(std::move(read)) {}
    uint64_t size() const override { return size_; }
    util::Status read_at(uint64_t pos, uint8_t* out, size_t count) const override {
        if (pos > size_ || count > size_ - pos)
            return util::make_error(util::ErrorKind::kTruncated, "browse.attachment_range", pos);
        return count ? read_(size_t(pos), out, count) : util::Status{};
    }

  private:
    size_t size_;
    Read read_;
};
inline util::SharedBytes memory_part(std::shared_ptr<const uint8_t> owner, size_t size) {
    return std::make_shared<AttachmentBytes>(
        size, [owner = std::move(owner)](size_t p, uint8_t* out, size_t n) {
            std::memcpy(out, owner.get() + p, n);
            return util::Status{};
        });
}
inline util::SharedBytes owned_part(std::vector<uint8_t> bytes) {
    auto v = std::make_shared<std::vector<uint8_t>>(std::move(bytes));
    return memory_part({v, v->data()}, v->size());
}
} // namespace openmailstudio::msg
