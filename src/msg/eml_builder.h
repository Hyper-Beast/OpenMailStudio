#pragma once
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

#include "openmailstudio/msg/body_text.h"
#include "openmailstudio/msg/message_export.h"

#include "export_content_budget.h"
#include "mail_address.h"

namespace openmailstudio::msg::eml_detail {
using util::ByteView;
using util::Status;
using Values = std::vector<SubsetValue>;
// Property IDs/types below: Microsoft MAPI canonical-property pages, exact names/IDs
// and opened references in docs/message-export.md. RFC rules are cited at each encoder.
util::DataError refusal(const char* field);
std::string lower(std::string s);
std::string trim(std::string s);
bool clean(std::string_view s);
using mail_syntax::address;
using mail_syntax::atom;
using mail_syntax::dots;
bool mime_token(std::string_view s);
bool reply_mailbox(std::string_view s);
bool identifiers(std::string s, bool single = false);
std::string b64(ByteView bytes);
ByteView bytes(std::string_view s);
std::string json_string(std::string_view s);
std::string words(const std::string& s);
std::string lines(std::string s);
Status wire_message(const SubsetValue& v, const ExportCancel& cancel,
                    const util::ByteConsumer* output);
struct Part {
    std::string mime, text, name, cid, original_cid, location, original_location, message_headers;
    std::string original_mime;
    std::vector<std::string> aliases;
    const SubsetValue* payload = nullptr;
    const SubsetAttachment* object_payload = nullptr;
    std::vector<Part> children;
    bool related = false;
    bool signed_entity = false;
    uint64_t payload_offset = 0;
};
class Build {
  public:
    std::optional<util::DataError> error;
    uint32_t cp = 0, html_cp = 0;
    std::map<std::string, std::string> raw, raw_wire;
    std::string extra;
    std::set<std::string> notices;
    const std::vector<MessageExportView::ResolvedAddress>* resolved_addresses = nullptr;
    ExportCancel cancel;
    bool archive_item = false, source_record = false, meeting_request = false,
         meeting_cancel = false, encapsulated = false, signed_message = false,
         delivery_report = false, protected_message = false;
    // Header state belongs to this message. All descendants share one payload limit.
    ExportContentBudget& payload_budget;
    explicit Build(ExportContentBudget& budget) : payload_budget(budget) {}
    void fail(const char* code);
    void append_extra(std::string value);
    const SubsetValue* find(const Values& values, uint16_t id);
    std::vector<uint8_t> load(const SubsetValue& v, size_t cap);
    uint64_t number(const Values& values, uint16_t id, uint16_t type, size_t size);
    std::string checked(util::Result<std::string> result);
    std::string decode(const std::vector<uint8_t>& data, uint32_t codepage);
    std::string text(const Values& values, uint16_t id, size_t cap = kExportHeaderBytes);
    std::string heading(const Values& v, uint16_t id);
    std::string attachment_heading(const SubsetAttachment& a, uint16_t id);
    std::string attachment_name(const SubsetAttachment& a);
    std::string mailbox(const Values& v, uint16_t name, uint16_t smtp, uint16_t kind,
                        uint16_t email, const char* role);
    const MessageExportView::ResolvedAddress* resolution(const std::string& type,
                                                         const std::string& original);
    void transport(const Values& v);
    std::string id(const Values& v, uint16_t tag, const char* raw_name, bool single = false);
    std::string headers(const SubsetMessage& m);
    Part body(const SubsetMessage& m);
    const SubsetValue* named(const Values& values, uint32_t lid, unsigned property_set = 0);
    uint64_t calendar_number(const Values& values, uint32_t lid, uint16_t type, size_t size,
                             unsigned property_set = 0);
    std::string calendar_date(uint64_t time);
    Part calendar(const SubsetMessage& m);
    Part message(const SubsetMessage& m, unsigned depth = 0);
};
} // namespace openmailstudio::msg::eml_detail
