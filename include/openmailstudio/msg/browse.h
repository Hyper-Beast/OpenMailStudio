#pragma once
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "openmailstudio/ltp/recovery.h"
#include "openmailstudio/msg/body_text.h"
#include "openmailstudio/msg/list_view.h"
#include "openmailstudio/msg/mail_document.h"
#include "openmailstudio/msg/mail_search.h"
#include "openmailstudio/msg/message_export.h"
#include "openmailstudio/util/status.h"
#include "openmailstudio/writer/content.h"

namespace openmailstudio::msg {
// Engineering ceilings, not format limits. See DEVELOPMENT's browse contract.
inline constexpr size_t kBrowsePageSize = 64;
inline constexpr size_t kBrowseHeaderBytes = 1024;
inline constexpr size_t kDetailHeaderBytes = 8192;
inline constexpr size_t kBrowseBodyBytes = 96 * 1024;
inline constexpr size_t kBrowseResourceBytes = 4096;
inline constexpr size_t kBrowseAttachmentBytes = viewer_limits::attachment_file;
inline constexpr uint64_t kBrowseIndexBudget = viewer_limits::index;
inline constexpr uint64_t kBrowseNodeBudget = viewer_limits::node;
using BrowseCancel = std::function<bool()>;
// Completed bytes of the snapshot pass; (0, 0) starts the unmeasured index pass.
using BrowseOpenProgress = std::function<void(uint64_t, uint64_t)>;

struct BrowseFolder {
    uint32_t nid = 0, parent = 0;
    uint64_t normal = 0, associated = 0;
    std::string name, state = "ok";
    bool mail_visible = false, inbox = false, ipm_root = false;
    std::string module;       // Declared container class; never an item type.
    bool wastebasket = false; // Verified store EntryID, independent of the localized name.
    // Only a complete Unicode 0x3613 from a verified recovery PC, never the UI module label.
    std::vector<uint8_t> recovery_class;
};
struct BrowseAttachment {
    uint32_t nid = 0;
    uint32_t method = 0; // PidTagAttachMethod; 0 also represents unavailable metadata.
    uint64_t size = 0;   // Declared PidTagAttachSize; never inferred from payload bytes.
    bool size_known = false, hidden = false, by_value = false;
    std::string name, state = "ok";
    bool name_from_row = false, mime_from_row = false, metadata_conflict = false;
    bool possible_inline = false;
    bool positioned_object = false;
};
struct CenterEntry {
    uint32_t folder = 0, message = 0;
    uint64_t date = 0;
    BrowseAttachment file;
    std::string sender, address, subject;
    uint32_t address_slot = 0;
    bool supported() const {
        return !file.hidden && !file.possible_inline && (file.by_value || file.method == 5) &&
               file.state != "unavailable" &&
               (!file.size_known || file.size <= kBrowseAttachmentBytes);
    }
};
struct CenterPage {
    size_t scanned = 0, unreadable = 0, eligible = 0;
    bool done = false;
    std::vector<CenterEntry> files;
    std::shared_ptr<const std::vector<std::string>> resolved_addresses;
};
struct BrowseItem {
    struct Excerpt {
        std::string before, term, after;
        bool possible = false;
        SearchField field = Body;
    };
    std::optional<Excerpt> match_excerpt;
    uint32_t nid = 0, folder = 0;
    uint64_t date = 0; // FILETIME, delivery time then submit time; ties use source NID
    bool associated = false, attachment = false, truncated = false;
    bool html_available = false; // Selected-item PC metadata; does not read the HTML value.
    bool rtf_available = false, plain_available = false;
    std::optional<bool> is_read;
    bool from_me = false; // List presentation only. Never swap the stored sender and recipients.
    std::string subject, sender, recipients, cc, body, body_state = "unavailable", state = "ok";
    std::string sender_address; // Selected message only; SMTP identity supplied by the source.
    uint32_t address_slot = 0; // Only used during a center scan.
    std::string attachments_state = "ok";
    std::vector<BrowseAttachment> attachments;
    std::string item_kind, display_name;
    std::vector<std::pair<std::string, std::string>> fields;
    struct Occurrence {
        std::string start, end, wall_start, wall_end, subject, location;
    };
    std::vector<Occurrence> occurrences;
    struct GroupMember {
        std::string name, address_type, address;
    };
    // Absent roster, stored empty roster, and unreadable individual slots are distinct.
    std::optional<std::vector<GroupMember>> group_members;
    bool structured_partial = false;
};
struct BrowsePage {
    uint64_t total = 0, offset = 0;
    std::vector<BrowseItem> items;
    std::optional<size_t> anchor_index;
};
struct BrowseRecipient {
    std::string role, name, address;
    bool organizer = false;
};
struct RecipientPage {
    uint64_t total = 0, offset = 0;
    bool partial = false;
    std::vector<BrowseRecipient> rows;
};
struct BrowseResource {
    std::vector<uint8_t> bytes;
    uint64_t offset = 0;
    bool more = false;
    uint16_t property_type = 0;
};
struct BrowseMetrics {
    uint64_t sort_key_budget = viewer_limits::sort_key_budget(viewer_limits::worker_commit);
    uint64_t recipient_table_reads = 0, header_cache_hits = 0;
    uint64_t parallel_bodies = 0, parallel_peak_bytes = 0;
    uint64_t block_cache_hits = 0, pc_reuses = 0, body_cache_hits = 0, body_cache_bytes = 0;
    uint64_t search_headers_us = 0, search_body_us = 0, search_decode_us = 0;
    uint64_t index_builds = 0, index_bytes = 0, pc_reads = 0, value_reads = 0, body_reads = 0,
             block_reads = 0, attachment_payload_reads = 0;
    // Aggregate parser/limit codes only, never NIDs, queries or mail values.
    std::map<std::string, uint64_t> search_findings;
};

struct BrowseIndexPreview {
    uint64_t found = 0;
    ltp::RecoveryEvidence index;
    std::string field;
    uint64_t offset = 0;
};
// One immutable open_stable handle and one BBT/NBT. No writer, scratch file or extracted-mail
// cache.
class BrowseSession {
  public:
    ~BrowseSession();
    static util::Result<std::unique_ptr<BrowseSession>>
    open(const std::wstring& path, BrowseCancel cancel = {}, BrowseOpenProgress progress = {},
         bool auto_preview = false, const ltp::RecoveryProgress& preview_progress = {});
    static util::Result<std::unique_ptr<BrowseSession>>
    recover(const std::wstring& path, BrowseCancel cancel = {}, BrowseOpenProgress progress = {},
            const ltp::RecoveryProgress& recovery_progress = {}, ltp::RecoveryOptions options = {});
    const ltp::RecoveryEvidence* recovery() const;
    util::Result<std::string> recovery_subject(size_t position, BrowseCancel);
    const BrowseIndexPreview* index_preview() const;
    // Whole-PST rebuild only: the immutable per-folder IDs accepted by the full scan.
    util::Result<std::span<const uint32_t>> recovery_items(uint32_t folder) const;
    util::Result<MessageExportView> recovered_item(uint32_t nid, util::ValueSpool&, BrowseCancel,
                                                   writer::RecoveredAttachments* originals = nullptr);
    util::Result<std::vector<writer::NamedProperty>> recovery_names() const;
    const std::string& snapshot() const;
    bool is_pst() const;
    bool can_export_msg() const;
    const std::vector<BrowseFolder>& folders() const;
    const BrowseMetrics& metrics() const;
    void decode_threads(unsigned count);
    // Applied process limit, not the requested limit when Windows defers a reduction.
    void worker_memory_budget(uint64_t bytes);
    // After cancellation or center_release, restart with reset=true.
    util::Result<CenterPage> center_step(bool reset, BrowseCancel cancel);
    util::Result<CenterEntry> reader_embedded(uint32_t message, uint32_t part, BrowseCancel cancel);
    util::Result<CenterEntry> center_entry(uint32_t folder, uint32_t message, uint32_t part,
                                           BrowseCancel cancel);
    void center_release();
    util::Result<util::SharedBytes> center_content(const CenterEntry& entry, BrowseCancel cancel);
    util::Result<MessageExportView> center_embedded(const CenterEntry& entry,
                                                    util::ValueSpool& spool, BrowseCancel cancel);
    util::Status check_source() const;
    util::Status check_pst(BrowseCancel cancel,
                           const std::function<void(const char*)>& progress) const;
    util::Result<MessageExportView> export_view(uint32_t nid, util::ValueSpool& spool,
                                                BrowseCancel cancel = {});
    // MSG keeps source identities; it never needs EML's optional cross-item SMTP discovery.
    util::Result<MessageExportView> raw_export_view(uint32_t nid, util::ValueSpool& spool,
                                                    BrowseCancel cancel = {});
    util::Result<BrowsePage> page(uint32_t folder, uint64_t offset, size_t count,
                                  bool associated = false, BrowseCancel cancel = {},
                                  ListView view = {});
    util::Result<BrowseItem> item(uint32_t nid, BrowseCancel cancel = {}, uint32_t window_day = 0,
                                  bool agenda_only = false);
    util::Result<RecipientPage> recipients(uint32_t nid, uint64_t offset, size_t count,
                                           BrowseCancel cancel = {});
    util::Result<util::SharedBytes> attachment_file(uint32_t message, uint32_t attachment,
                                                    BrowseCancel cancel = {});
    // Selected body representation only; never attachment metadata/payloads or GUI dependencies.
    util::Result<BodyText> body(uint32_t nid, size_t input_limit = kBodyInputBytes,
                                BrowseCancel cancel = {});
    // Explicit formatted-preview reads. These APIs never export or change source properties.
    util::Result<MailDocument> document(uint32_t nid, size_t input_limit = kBodyInputBytes,
                                        BrowseCancel cancel = {}, bool allow_plain = false);
    util::Result<std::vector<InlineImageRef>> inline_images(uint32_t nid, BrowseCancel cancel = {});
    util::Result<InlineImage> rtf_bitmap(uint32_t nid, BrowseCancel cancel);
    util::Result<InlineImage> inline_image(uint32_t nid, const std::string& cid,
                                           size_t input_limit = kInlineImageBytes,
                                           BrowseCancel cancel = {});
    // One bounded in-memory search per session. Folder zero means all normal messages.
    // Tokens are monotonic and independent of page/item requests; no query/index persistence.
    util::Result<MailSearchProgress> search_begin(uint64_t token, const std::string& query,
                                                  uint32_t folder, bool include_body,
                                                  bool subfolders = false,
                                                  const SearchCriteria& criteria = {},
                                                  const std::function<bool(uint32_t)>& eligible = {});
    util::Result<MailSearchProgress> search_step(uint64_t token, BrowseCancel cancel = {});
    // Internal selection only. Copy no summaries, snippets or attachment data.
    util::Result<std::vector<uint32_t>> take_selection(uint64_t token);
    util::Result<BrowsePage> search_page(uint64_t token, uint64_t offset, size_t count,
                                         BrowseCancel cancel = {},
                                         std::optional<ListView> view = {},
                                         std::optional<size_t> through = {}, uint32_t anchor = 0);
    // Raw body forms only; arbitrary tags and attachment payloads are deliberately not exposed.
    util::Result<BrowseResource> resource(uint32_t nid, uint16_t property, uint64_t offset,
                                          size_t count, BrowseCancel cancel = {});

  private:
    static util::Result<std::unique_ptr<BrowseSession>> open_impl(const std::wstring&, BrowseCancel,
                                                                  BrowseOpenProgress, bool,
                                                                  const ltp::RecoveryProgress&,
                                                                  bool auto_preview = false,
                                                                  ltp::RecoveryOptions = {});
    util::Status check_item(uint32_t nid) const;
    util::Result<util::SharedBytes> load_attachment(uint32_t nid, uint32_t child,
                                                    BrowseCancel cancel, bool center);
    util::Result<MessageExportView> export_view_impl(uint32_t nid, util::ValueSpool& spool,
                                                     BrowseCancel cancel, bool resolve_addresses);
    struct Impl;
    explicit BrowseSession(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
} // namespace openmailstudio::msg
