#pragma once
#include <deque>
#include <map>
#include "browse_reply.h"
#include "openmailstudio/msg/standalone_file.h"

namespace openmailstudio::cli {
class BrowsePreview {
    struct RenderContext {
        uint32_t nid = 0;
        bool rtf_bitmap = false;
        msg::MailDocument document;
        std::map<std::string, std::string> images;
        std::map<std::string, msg::InlineImage> embedded;
        std::map<std::string, size_t> admitted_images;
        uint64_t image_bytes = 0;
    };
    std::map<uint64_t, RenderContext> renders;
    using ImageKey = std::pair<uint64_t, std::string>;
    std::map<ImageKey, msg::InlineImage> image_cache;
    std::deque<ImageKey> image_order;
    size_t image_cache_bytes = 0;

  public:
    void clear() {
        renders.clear();
        image_cache.clear();
        image_order.clear();
        image_cache_bytes = 0;
    }
    size_t cached_bytes() const { return image_cache_bytes; }
    size_t cached_images() const { return image_cache.size(); }
    bool close(uint64_t token);
    void render(const gui::browse::Request& r, msg::BrowseSession* session,
                msg::StandaloneFile* single, const msg::BrowseCancel& cancel, BrowseReply& reply);
    void resource(const gui::browse::Request& r, msg::BrowseSession* session,
                  msg::StandaloneFile* single, const msg::BrowseCancel& cancel, BrowseReply& reply);
};
} // namespace openmailstudio::cli
