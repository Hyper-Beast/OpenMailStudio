#include "eml_builder.h"
#include "openmailstudio/util/sha256.h"
#include "source_text.h"
#define NOMINMAX
#include <windows.h>

namespace openmailstudio::msg::eml_detail {
std::string Build::mailbox(const Values& v, uint16_t name, uint16_t smtp, uint16_t kind,
                           uint16_t email, const char* role) {
    auto addr = heading(v, smtp);
    auto type = heading(v, kind), original = heading(v, email), label = heading(v, name);
    if (addr.empty() && lower(type) == "smtp")
        addr = original;
    if (addr.empty()) {
        if (auto resolved = resolution(type, original)) {
            addr = resolved->smtp;
            append_extra(
                "X-OPENMAILSTUDIO-Resolved-Address: " +
                words("{\"role\":" + json_string(role) + ",\"type\":" + json_string(type) +
                      ",\"address\":" + json_string(original) + ",\"smtp\":" + json_string(addr) +
                      ",\"source_nid\":" + std::to_string(resolved->source_nid) +
                      ",\"source_property\":" + std::to_string(resolved->source_property) + "}") +
                "\r\n");
        }
    }
    if (addr.empty() && lower(type) != "smtp") {
        // RFC 6854 2.1/3: offline archival of an unusable address uses an empty
        // group, never a made-up SMTP mailbox. Preserve every available source field.
        notices.insert(type.empty() && original.empty() ? "eml_export.address_missing"
                                                        : "eml_export.address_non_smtp");
        append_extra("X-OPENMAILSTUDIO-Source-Address: " +
                     words("{\"role\":" + json_string(role) + ",\"name\":" + json_string(label) +
                           ",\"type\":" + json_string(type) +
                           ",\"address\":" + json_string(original) + "}") +
                     "\r\n");
        auto group = !label.empty() ? label : !original.empty() ? original : "Address unavailable";
        // RFC 5322 quoted ASCII phrase avoids needless encoded-words in
        // empty groups (some clients display them literally under RFC 6854).
        if (std::all_of(group.begin(), group.end(),
                        [](unsigned char c) { return c >= 32 && c < 127; })) {
            std::string quoted = "\"";
            for (auto c : group) {
                if (c == '\\' || c == '\"')
                    quoted += '\\';
                quoted += c;
            }
            if (quoted.size() < 900)
                return quoted + "\" :;";
        }
        return words(group) + " :;";
    }
    if (!address(addr)) {
        fail("eml_export.smtp_address");
        return {};
    }
    return label.empty() ? addr : words(label) + "\r\n <" + addr + ">";
}

const MessageExportView::ResolvedAddress* Build::resolution(const std::string& type,
                                                            const std::string& original) {
    if (resolved_addresses)
        for (const auto& resolved : *resolved_addresses)
            if (lower(type) == resolved.type && original == resolved.original)
                return &resolved;
    return nullptr;
}

void Build::transport(const Values& v) {
    if (auto field = find(v, 0x007d); field && field->absent)
        return;
    auto source = text(v, 0x007d);
    if (error || source.empty())
        return;
    // RFC 5322 2.2: reject malformed/control/injected headers, unfold valid continuations.
    source = lines(std::move(source));
    size_t pos = 0;
    struct Field {
        std::string name, value, wire;
    };
    std::vector<Field> fields;
    while (pos < source.size()) {
        auto end = source.find("\r\n", pos);
        if (end == source.npos)
            end = source.size();
        auto line = source.substr(pos, end - pos);
        pos = std::min(end + 2, source.size());
        if (line.empty()) {
            if (pos != source.size())
                fail("eml_export.transport_headers");
            break;
        }
        // An orphan non-ASCII source line cannot be a RFC 5322 field. Archive
        // its exact decoded content separately, without interpreting it as a
        // header or attaching it to the preceding field. Keep valid fields.
        if (line.front() != ' ' && line.front() != '\t' && line.find(':') == line.npos &&
            std::any_of(line.begin(), line.end(), [](unsigned char c) { return c >= 128; }) &&
            std::none_of(line.begin(), line.end(),
                         [](unsigned char c) { return c < 32 || c == 127; })) {
            append_extra("X-OPENMAILSTUDIO-Unparsed-Transport-Line: " + words(line) + "\r\n");
            notices.insert("eml_export.transport_line_archived");
            continue;
        }
        if (line.size() > 998 || std::any_of(line.begin(), line.end(), [](unsigned char c) {
                return (c < 32 && c != '\t') || c >= 127;
            })) {
            fail("eml_export.transport_headers");
            return;
        }
        if (line.front() == ' ' || line.front() == '\t') {
            if (fields.empty()) {
                fail("eml_export.transport_headers");
                return;
            }
            fields.back().value += ' ' + trim(line);
            fields.back().wire += "\r\n" + line;
            continue;
        }
        auto colon = line.find(':');
        // RFC 5322 3.6.8 ftext permits every printable ASCII except colon,
        // including dot; field names are not dot-atom mailbox components.
        if (colon == line.npos || !colon ||
            !std::all_of(line.begin(), line.begin() + colon,
                         [](unsigned char c) { return c > 32 && c < 127 && c != ':'; })) {
            fail("eml_export.transport_headers");
            return;
        }
        fields.push_back(
            {lower(line.substr(0, colon)), trim(line.substr(colon + 1)), std::move(line)});
    }
    for (auto& [name, value, wire] : fields) {
        if (name == "content-class") {
            if (raw.count(name))
                fail("eml_export.duplicate_header");
            raw[name] = value;
            raw_wire[name] = wire;
            continue;
        }
        // MIME/signature/authentication claims describe the original wire message, not this
        // one.
        if (name == "mime-version" || name.starts_with("content-") || name == "dkim-signature" ||
            name.starts_with("arc-") || name == "authentication-results")
            continue;
        if (name == "message-id" || name == "in-reply-to" || name == "references" ||
            name == "reply-to") {
            if (raw.count(name))
                fail("eml_export.duplicate_header");
            raw[name] = value;
            raw_wire[name] = wire;
        }
        // Retain bounded ASCII optional/trace fields. Rebuild all address/date/subject fields.
        if (name.starts_with("x-") || name == "received" || name == "return-path") {
            // RFC 5322 2.1.1 / 2.2.3: 998 applies to each physical line, already
            // checked above. Preserve validated folds, including opaque long tokens;
            // an unfolded field is allowed to exceed one physical line's ceiling.
            if (wire.size() + 2 > 1024 * 1024 - extra.size()) {
                fail("eml_export.header_limit");
                return;
            }
            extra += wire + "\r\n";
        }
    }
}

std::string Build::id(const Values& v, uint16_t tag, const char* raw_name, bool single) {
    auto field = find(v, tag);
    auto s = field && !field->absent ? text(v, tag) : std::string{};
    if (s.empty())
        s = raw[raw_name];
    auto original = s;
    if (std::any_of(s.begin(), s.end(),
                    [](unsigned char c) { return (c < 32 && c != '\t') || c == 127; })) {
        fail("eml_export.message_id");
        return {};
    }
    auto mapped = [&](const std::string& source) {
        util::Sha256 digest;
        auto status = digest.update(bytes(source));
        if (!status.ok()) {
            error = status.error();
            return std::string{};
        }
        notices.insert("eml_export.identifier_mapped");
        return "<openmailstudio-" + util::sha256_hex(digest.digest()) + "@id.invalid>";
    };
    // MAPI References can contain comma-separated msg-ids. Keep the source
    // field as provenance and emit RFC 5322's whitespace-separated list.
    std::string canonical;
    bool opaque = false;
    for (size_t pos = 0; pos < s.size();) {
        if (s[pos] == ' ' || s[pos] == '\t' || s[pos] == ',') {
            ++pos;
            continue;
        }
        if (s[pos] != '<') {
            opaque = true;
            break;
        }
        auto end = s.find('>', pos + 1);
        if (end == s.npos) {
            opaque = true;
            break;
        }
        auto token = s.substr(pos, end - pos + 1);
        if (!identifiers(token, true)) {
            token = mapped(token);
        }
        if (!canonical.empty())
            canonical += ' ';
        canonical += token;
        pos = end + 1;
    }
    // When the source has no msg-id framing, preserve it as one opaque
    // identity rather than guessing token boundaries or dropping its value.
    if (!s.empty() && (opaque || canonical.empty() || !identifiers(canonical, single)))
        canonical = mapped(original);
    if (!s.empty() && canonical != s)
        append_extra("X-OPENMAILSTUDIO-Original-" + std::string(raw_name) + ": " + words(original) +
                     "\r\n");
    s = std::move(canonical);
    // Fold between identifiers, never inside one.
    std::string out;
    for (size_t pos = 0; pos < s.size();) {
        auto begin = s.find('<', pos);
        if (begin == s.npos)
            break;
        auto end = s.find('>', begin);
        if (end == s.npos)
            break;
        if (!out.empty())
            out += "\r\n ";
        out += s.substr(begin, end - begin + 1);
        pos = end + 1;
    }
    return out;
}

std::string Build::headers(const SubsetMessage& m) {
    cp = uint32_t(number(m.values, 0x3ffd, 0x0003, 4));
    html_cp = uint32_t(number(m.values, 0x3fde, 0x0003, 4));
    const auto message_class = heading(m.values, 0x001a);
    archive_item = message_class == "IPM.Contact" || message_class == "IPM.DistList" ||
                   message_class == "IPM.Appointment";
    if (!archive_item)
        transport(m.values);
    source_record = lower(message_class) == "ipm.network";
    meeting_request = lower(message_class) == "ipm.schedule.meeting.request";
    meeting_cancel = lower(message_class) == "ipm.schedule.meeting.canceled";
    delivery_report = lower(message_class) == "report.ipm.note.ndr";
    protected_message = lower(raw["content-class"]) == "rpmsg.message";
    if (protected_message) {
        append_extra("Content-Class: " + raw["content-class"] + "\r\n");
        notices.insert("eml_export.protected_content");
    }
    signed_message = lower(message_class) == "ipm.note.smime.multipartsigned";
    // MS-OXOUM 2.2.2.1/2: voice content is held in the audio attachment.
    const bool voicemail = lower(message_class) == "ipm.note.microsoft.voicemail.um.ca";
    const bool message_template = lower(message_class).starts_with("ipm.note.rules.ooftemplate.") ||
                                  lower(message_class).starts_with("ipm.note.rules.replytemplate.");
    if (lower(message_class) != "ipm.note" && !source_record && !meeting_request &&
        !meeting_cancel && !message_template && !signed_message && !voicemail && !delivery_report &&
        !archive_item)
        fail("eml_export.message_class");
    if (signed_message || voicemail || delivery_report)
        append_extra("X-OPENMAILSTUDIO-Message-Class: " + message_class + "\r\n");
    if (message_template) {
        // MS-OXORULE 3.1.4.2.5: reply templates contain message subject/body;
        // saving that content does not reinstall a rule or activate automatic replies.
        notices.insert("eml_export.message_template");
        const bool encode =
            message_class.size() > 52 || std::any_of(message_class.begin(), message_class.end(),
                                                     [](unsigned char c) { return c >= 127; });
        append_extra("X-OPENMAILSTUDIO-Message-Class: " + (encode ? words(message_class) : message_class) +
                     "\r\n");
    }
    if (source_record) {
        notices.insert("eml_export.source_record");
        append_extra("X-OPENMAILSTUDIO-Source-Record: " + message_class + "\r\n");
    }
    std::string out = "Subject: " + words(heading(m.values, 0x0037)) + "\r\n";
    const bool represented =
        find(m.values, 0x0042) || find(m.values, 0x0065) || find(m.values, 0x5d02);
    auto from = archive_item  ? std::string("Outlook archive:;")
                : represented ? mailbox(m.values, 0x0042, 0x5d02, 0x0064, 0x0065, "From")
                              : mailbox(m.values, 0x0c1a, 0x5d01, 0x0c1e, 0x0c1f, "From");
    out += "From: " + from + "\r\n";
    if (!archive_item && represented &&
        (find(m.values, 0x0c1a) || find(m.values, 0x0c1f) || find(m.values, 0x5d01))) {
        auto sender = mailbox(m.values, 0x0c1a, 0x5d01, 0x0c1e, 0x0c1f, "Sender");
        if (sender != from)
            out += "Sender: " + sender + "\r\n";
    }
    // RFC 5322 3.6.1: submit time, not delivery time; never invent a missing date.
    auto sent = number(m.values, 0x0039, 0x0040, 8);
    // A system-record envelope is explicitly an archive, not a sent email. Use its
    // creation timestamp only when no submit time exists; retain both raw values in JSON.
    // PidTagCreationTime canonical property: 0x3007, PtypTime.
    if (!sent && (source_record || archive_item)) {
        sent = number(m.values, 0x3007, 0x0040, 8);
        append_extra("X-OPENMAILSTUDIO-Date-Source: record-creation-time\r\n");
    }
    // RFC 5322 Date has whole seconds. Retain finer source precision separately.
    if (sent % 10000000)
        append_extra("X-OPENMAILSTUDIO-Date-FileTime: " + std::to_string(sent) + "\r\n");
    FILETIME ft{DWORD(sent), DWORD(sent >> 32)};
    SYSTEMTIME date{};
    const auto submit_property = find(m.values, 0x39);
    // RFC 2046 5.2.1 allows an encapsulated message with no Date, provided
    // at least one of From/Subject/Date exists. Never manufacture a send time.
    if (!sent && encapsulated && (!submit_property || submit_property->absent)) {
    } else if (!sent || !FileTimeToSystemTime(&ft, &date) || date.wYear < 1900 || date.wYear > 9999)
        fail("eml_export.date");
    else {
        constexpr const char* days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        constexpr const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                          "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        char buffer[96];
        std::snprintf(buffer, sizeof(buffer), "Date: %s, %02u %s %04u %02u:%02u:%02u +0000\r\n",
                      days[date.wDayOfWeek], date.wDay, months[date.wMonth - 1], date.wYear,
                      date.wHour, date.wMinute, date.wSecond);
        out += buffer;
    }
    if (archive_item) {
        notices.insert("eml_export.outlook_object_tnef");
        append_extra("X-OPENMAILSTUDIO-Message-Class: " + message_class + "\r\n");
    }
    if ((m.recipient_table && !m.recipient_table_read) ||
        (!m.recipient_table && !m.recipients.empty()) || m.recipients.size() > 4096)
        fail("eml_export.recipients");
    if (!m.recipient_table)
        notices.insert("eml_export.recipient_table_absent");
    std::array<std::string, 3> recipients;
    for (const auto& r : m.recipients) {
        if (error)
            break;
        auto role = number(r.values, 0x0c15, 0x0003, 4);
        if ((meeting_request || meeting_cancel) && role == 0)
            continue;
        if (role < 1 || role > 3) {
            fail("eml_export.recipient_role");
            break;
        }
        constexpr const char* roles[] = {"To", "Cc", "Bcc"};
        auto recipient = mailbox(r.values, 0x3001, 0x39fe, 0x3002, 0x3003, roles[role - 1]);
        auto& field = recipients[size_t(role - 1)];
        if (!field.empty())
            field += ",\r\n ";
        field += recipient;
        if (field.size() > 1024 * 1024) {
            fail("eml_export.header_limit");
            break;
        }
    }
    for (size_t i = 0; i < recipients.size(); ++i)
        if (!recipients[i].empty()) {
            constexpr const char* names[] = {"To: ", "Cc: ", "Bcc: "};
            out += std::string(names[i]) + recipients[i] + "\r\n";
        }
    if (archive_item)
        return out + extra + "MIME-Version: 1.0\r\n";
    constexpr std::pair<uint16_t, const char*> id_fields[] = {{uint16_t(0x1035), "Message-ID"},
                                                              {uint16_t(0x1042), "In-Reply-To"},
                                                              {uint16_t(0x1039), "References"}};
    for (auto [tag, name] : id_fields) {
        auto value = id(m.values, tag, lower(name).c_str(), tag == 0x1035);
        if (!value.empty())
            out += std::string(name) + ": " + value + "\r\n";
    }
    // Reply-To entries not representable by this subset must not disappear silently.
    if (!raw["reply-to"].empty()) {
        auto value = raw["reply-to"];
        auto open = value.rfind('<');
        auto phrase = open == value.npos ? std::string{} : trim(value.substr(0, open));
        // RFC 2047 5 forbids encoded words inside quoted strings. Move a
        // solely encoded phrase to its proper context, retaining its bytes.
        if (phrase.starts_with("\"=?") && phrase.ends_with("?=\"") &&
            phrase.substr(1, phrase.size() - 2).find_first_of("\"\\") == std::string::npos) {
            value = phrase.substr(1, phrase.size() - 2) + " " + value.substr(open);
            append_extra("X-OPENMAILSTUDIO-Original-Reply-To: " + words(raw["reply-to"]) + "\r\n");
        }
        if (!reply_mailbox(value) || (value != raw["reply-to"] &&
                                      value.size() + std::string_view("Reply-To: ").size() > 998))
            fail("eml_export.reply_to");
        else
            out += value == raw["reply-to"] ? raw_wire["reply-to"] + "\r\n"
                                            : "Reply-To: " + value + "\r\n";
    } else if (find(m.values, 0x004f) || find(m.values, 0x0050))
        fail("eml_export.reply_to");
    out += extra + "MIME-Version: 1.0\r\n";
    if (out.size() > 1024 * 1024)
        fail("eml_export.header_limit");
    return out;
}
} // namespace openmailstudio::msg::eml_detail
