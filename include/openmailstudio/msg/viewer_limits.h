#pragma once
#include <cstddef>
#include <cstdint>

#include "openmailstudio/util/mailbox_limits.h"

namespace openmailstudio::msg::viewer_limits {
// Fixed policy for the 8 GiB / 4-core, 8-thread viewer target. Never scale from
// the development workstation. These are engineering ceilings, not format limits.
inline constexpr size_t body_input = 16u * 1024 * 1024;
inline constexpr size_t body_text = 4u * 1024 * 1024;
inline constexpr size_t image_file = 16u * 1024 * 1024;
inline constexpr size_t image_cache = 32u * 1024 * 1024;
inline constexpr uint64_t message_images = 64ull * 1024 * 1024;
inline constexpr uint64_t image_pixels = 32'000'000;
inline constexpr uint64_t message_pixels = 64'000'000;
inline constexpr uint64_t shared_pixels = 128'000'000;
inline constexpr uint64_t worker_commit = 768ull * 1024 * 1024;
inline constexpr uint64_t sort_key_budget(uint64_t worker_bytes) {
    constexpr uint64_t ceiling = 128ull * 1024 * 1024;
    return worker_bytes / 8 < ceiling ? worker_bytes / 8 : ceiling;
}
// Disk envelope includes MIME folding / CFB allocation; neither is a RAM allocation.
inline constexpr size_t standalone_input = 224u * 1024 * 1024;
inline constexpr size_t attachment_file = 150u * 1024 * 1024;
inline constexpr size_t standalone_payloads = 150u * 1024 * 1024;
inline constexpr size_t attachments = 250;
inline constexpr size_t embedded_storage = 64u * 1024 * 1024;
inline constexpr uint64_t index = util::mailbox_limits::index_accounting;
inline constexpr uint64_t node = 32ull * 1024 * 1024;
inline constexpr size_t search_inflight = 32u * 1024 * 1024;
} // namespace openmailstudio::msg::viewer_limits
