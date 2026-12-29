#pragma once
#include <array>
#include <set>

#include "openmailstudio/msg/list_view.h"
#include "openmailstudio/msg/mail_search.h"
#include "openmailstudio/msg/viewer_limits.h"

#include "protocol.h"
#include "source_router.h"

namespace openmailstudio::gui::browse {
inline constexpr size_t kCommandBytes = 192 * 1024;
inline constexpr size_t kPending = 8;
inline constexpr size_t kRenderChunk = 64 * 1024;
inline constexpr size_t kAttachmentChunk = 32768,
                        kAttachmentLimit = msg::viewer_limits::attachment_file;
Json object();
Json array();
Json number(uint64_t value);
Json string(std::string value);
// Same order as ltp::RecoveryEvidence::Reason.
inline constexpr std::array kReviewReasons = {"bit", "link", "index", "body", "unreadable", "write"};
Json boolean(bool value);
std::string encode(const Json& value);
bool is_bool(const Json& value, std::string_view key);
bool bool_at(const Json& value, std::string_view key);
// "unknown" counts selected files with no known size, not gaps in the scan.
inline bool incomplete_center_scan(const Json& scan) {
    return scan.string_at("state") == "partial" || scan.uint_at("bad").value_or(0) != 0;
}
std::optional<msg::ListView> list_view(const Json& value);
std::optional<msg::SearchCriteria> search_criteria(const Json& value);
struct Request {
    Json args;
    uint64_t id = 0, generation = 0, nid = 0, offset = 0, count = 64, property = 0, target = 0,
             token = 0, attachment = 0;
    std::string op, snapshot, path, query, url, format;
    bool associated = false, include_body = false, mark_links = false, progress = false;
    bool rtf_fonts = false;
    bool allow_plain = false;
    bool recover = false;
    std::string recovery_mode;
    bool keep_partial = false;
    bool workspace = false;
    bool allow_space_estimate = false;
    bool auto_preview = false;
    bool calendar_guests = false;
    bool keep_transfer = false; // Another reader is saving a method-1 attachment.
    uint32_t window_day = 0;    // Source-wall day since 1601, for the selected series.
    msg::ListView view;
    msg::SearchCriteria criteria;
    bool subfolders = false, ordered_search = false;
    std::optional<size_t> through;
    uint32_t anchor = 0;
    unsigned decode_threads = 2;
};
std::optional<Request> decode_request(std::string_view line);
Json request(const Request& value);
Json response(const Request& request, uint64_t generation, const std::string& snapshot,
              const std::string& status, Json data);
bool valid_response(const Json& value);
// Replies are always matched to their request; view ownership is checked separately by the UI.
class Client {
  public:
    bool ready = false, broken = false;
    bool expect(const Request& request);
    std::optional<Json> consume(std::string_view line);
    size_t pending() const { return pending_.size(); }

  private:
    uint64_t last_id_ = 0;
    std::map<uint64_t, Request> pending_;
};
} // namespace openmailstudio::gui::browse
