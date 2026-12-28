#pragma once
#include "openmailstudio/msg/browse.h"
#include "openmailstudio/util/file_reader.h"

namespace openmailstudio::msg {
// A disk file owns exactly one root item; child ids are local to this snapshot.
class StandaloneFile {
  public:
    static constexpr uint32_t root = 1;
    static util::Result<std::unique_ptr<StandaloneFile>> open(const std::wstring&, bool msg,
                                                              BrowseCancel);
    std::string snapshot, kind, security;
    BrowseItem record;
    std::vector<BrowseRecipient> envelope;
    std::optional<std::vector<BrowseRecipient>> calendar_guests;
    bool locale_encoding = false;
    bool partial_recipients = false;
    bool signed_root = false; // parts[0] is the entire outer multipart/signed MIME entity.
    MailDocument rich;
    struct Part {
        std::string cid;
        util::SharedBytes payload;
        bool image = false;
    };
    std::vector<Part> parts;
    void attach(std::string name, util::SharedBytes bytes, std::string cid = {},
                bool hidden = false, uint32_t method = 1, bool image = false);
    void recipient(BrowseRecipient);
    void partial() { record.state = "corrupt"; }
    util::Result<RecipientPage> recipients(size_t offset, size_t count, bool guests = false) const;
    util::Result<util::SharedBytes> attachment(uint32_t id) const;
    util::Result<InlineImage> image(const std::string&) const;
    BrowseItem item(uint32_t day) const;
    std::function<void(BrowseItem&, uint32_t)> calendar;

  private:
    util::FileReader handle;
    size_t payload_bytes = 0;
};
} // namespace openmailstudio::msg
