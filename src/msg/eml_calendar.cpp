#include "eml_builder.h"
#include "openmailstudio/util/sha256.h"
#include "source_text.h"
#define NOMINMAX
#include <windows.h>

// This helper uses Windows timezone types and must follow windows.h.
#include "eml_calendar_recipients.h"
#include "eml_calendar_recurrence.h"
#include "eml_calendar_zone.h"

namespace openmailstudio::msg::eml_detail {
std::string calendar_text(std::string_view s, bool parameter = false) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        auto c = s[i];
        if (c == '\r' || c == '\n') {
            if (c == '\r' && i + 1 < s.size() && s[i + 1] == '\n')
                ++i;
            out += parameter ? "^n" : "\\n";
        } else if (parameter && c == '^')
            out += "^^";
        else if (parameter && c == '"')
            out += "^'";
        else {
            if (!parameter && (c == '\\' || c == ';' || c == ','))
                out += '\\';
            out += c;
        }
    }
    return out;
}
std::string calendar_line(std::string_view s) {
    std::string out;
    size_t start = 0;
    while (start < s.size()) {
        auto end = std::min(start + (start ? 74 : 75), s.size());
        while (end < s.size() && (static_cast<unsigned char>(s[end]) & 0xc0) == 0x80)
            --end;
        if (start)
            out += ' ';
        out.append(s.substr(start, end - start));
        out += "\r\n";
        start = end;
    }
    return out;
}
std::string mailto(const std::string& s) {
    std::string out = "mailto:";
    constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned char c : s) {
        if (std::isalnum(c) || std::string_view("-._~@").find(c) != std::string_view::npos)
            out += char(c);
        else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}
// Named identities are GUID + LID, never a store-specific assigned property ID.
// Canonical-property pages and MS-OXCICAL references: docs/message-export.md.
const SubsetValue* Build::named(const Values& values, uint32_t lid, unsigned property_set) {
    const std::vector<uint8_t> guid =
        property_set == 1 ? std::vector<uint8_t>{0x90, 0xda, 0xd8, 0x6e, 0x0b, 0x45, 0x1b, 0x10,
                                                 0x98, 0xda, 0,    0xaa, 0,    0x3f, 0x13, 5}
                          : std::vector<uint8_t>{uint8_t(property_set == 2 ? 8 : 2),
                                                 0x20,
                                                 6,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0xc0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0,
                                                 0x46};
    const SubsetValue* found = nullptr;
    for (const auto& v : values)
        if (v.named && v.name_resolved && !v.name_is_string && v.guid_resolved &&
            v.numeric_name == lid && v.guid == guid) {
            if (found)
                fail("eml_export.calendar_named_duplicate");
            found = &v;
        }
    return found;
}

uint64_t Build::calendar_number(const Values& values, uint32_t lid, uint16_t type, size_t size,
                                unsigned property_set) {
    auto v = named(values, lid, property_set);
    return v ? number(Values{*v}, v->prop_id, type, size) : 0;
}

std::string Build::calendar_date(uint64_t time) {
    FILETIME ft{DWORD(time), DWORD(time >> 32)};
    SYSTEMTIME date{};
    if (!time || !FileTimeToSystemTime(&ft, &date) || date.wYear > 9999) {
        fail("eml_export.calendar_date");
        return {};
    }
    char out[24];
    std::snprintf(out, sizeof(out), "%04u%02u%02uT%02u%02u%02uZ", date.wYear, date.wMonth,
                  date.wDay, date.wHour, date.wMinute, date.wSecond);
    return out;
}

Part Build::calendar(const SubsetMessage& m) {
    Part p;
    const std::string method = meeting_cancel ? "CANCEL" : "REQUEST";
    p.mime = "text/calendar; charset=utf-8; method=" + method + "; component=VEVENT";
    if (calendar_number(m.values, 0x8215, 0xb, 4) || calendar_number(m.values, 0x8257, 0xb, 4)) {
        fail("eml_export.calendar_recurrence");
        return p;
    }
    std::optional<eml_calendar::Weekly> weekly;
    std::vector<uint8_t> recurrence_bytes, definition_bytes;
    auto recurrence_value = named(m.values, 0x8216);
    const bool series = calendar_number(m.values, 0x8223, 0xb, 4) != 0;
    if (series || (recurrence_value && !recurrence_value->absent)) {
        if (!series || !recurrence_value || recurrence_value->absent ||
            recurrence_value->prop_type != 0x102) {
            fail("eml_export.calendar_recurrence");
            return p;
        }
        recurrence_bytes = load(*recurrence_value, 1024 * 1024);
        auto parsed = eml_calendar::weekly({recurrence_bytes.data(), recurrence_bytes.size()});
        if (!parsed.ok()) {
            error = parsed.error();
            return p;
        }
        weekly = parsed.take();
    }
    auto flags = calendar_number(m.values, 0x8217, 3, 4);
    if (!(flags & 1) || (!meeting_cancel && (flags & 4))) {
        fail("eml_export.calendar_state");
        return p;
    }
    auto goid = named(m.values, 3, true);
    if (!goid || goid->prop_type != 0x102) {
        fail("eml_export.calendar_uid");
        return p;
    }
    auto data = load(*goid, kExportHeaderBytes);
    const std::vector<uint8_t> prefix = {4,    0,    0,    0,    0x82, 0,    0xe0, 0,
                                         0x74, 0xc5, 0xb7, 0x10, 0x1a, 0x82, 0xe0, 8};
    if (data.size() < 40 || !std::equal(prefix.begin(), prefix.end(), data.begin())) {
        fail("eml_export.calendar_uid");
        return p;
    }
    uint32_t size = 0;
    for (size_t i = 0; i < 4; ++i)
        size |= uint32_t(data[36 + i]) << (i * 8);
    if (size != data.size() - 40) {
        fail("eml_export.calendar_uid");
        return p;
    }
    std::string uid;
    const bool instance = data[16] || data[17] || data[18] || data[19];
    const std::string third_party("vCal-Uid\1\0\0\0", 12);
    if (size >= 12 && std::memcmp(data.data() + 40, third_party.data(), 12) == 0)
        uid = decode({data.begin() + 52, data.end()}, 65001);
    else {
        constexpr char hex[] = "0123456789ABCDEF";
        for (size_t i = 0; i < data.size(); ++i) {
            const auto c = i >= 16 && i < 20 ? uint8_t(0) : data[i];
            uid += hex[c >> 4];
            uid += hex[c & 15];
        }
    }
    if (uid.empty() || !clean(uid)) {
        fail("eml_export.calendar_uid");
        return p;
    }
    p.text = "BEGIN:VCALENDAR\r\nPRODID:-//OPENMAILSTUDIO//EML "
             "Export//EN\r\nVERSION:2.0\r\nMETHOD:" +
             method + "\r\n";
    auto line = [&](std::string name, std::string value) {
        p.text += calendar_line(name + ":" + value);
    };
    auto start = calendar_number(m.values, 0x820d, 0x40, 8),
         end = calendar_number(m.values, 0x820e, 0x40, 8);
    auto stamp = calendar_number(m.values, 0x1a, 0x40, 8, true);
    if (end <= start)
        fail("eml_export.calendar_date");
    std::optional<eml_calendar::Zone> timezone;
    SYSTEMTIME recurrence{};
    auto replacement = named(m.values, 0x8228);
    if (series || instance || (replacement && !replacement->absent)) {
        if (series && (instance || (replacement && !replacement->absent))) {
            fail("eml_export.calendar_recurrence");
            return p;
        }
        auto source_zone = named(m.values, 0x8233);
        if (!source_zone || source_zone->absent || source_zone->prop_type != 0x102) {
            fail("eml_export.calendar_timezone");
            return p;
        }
        auto zone_data = load(*source_zone, 48);
        auto parsed = eml_calendar::zone({zone_data.data(), zone_data.size()});
        if (!parsed.ok()) {
            error = parsed.error();
            return p;
        }
        timezone = parsed.take();
        if (auto definition = named(m.values, 0x8260); definition && !definition->absent) {
            if (definition->prop_type != 0x102) {
                fail("eml_export.calendar_timezone");
                return p;
            }
            definition_bytes = load(*definition, 128 * 1024);
            auto checked = eml_calendar::definition(
                *timezone, {definition_bytes.data(), definition_bytes.size()});
            if (!checked.ok()) {
                error = checked.error();
                return p;
            }
            if (!checked.value())
                notices.insert("eml_export.calendar_timezone_metadata");
        }
        if (series) {
            auto local = eml_calendar::local(*timezone, start);
            if (!local.ok()) {
                error = local.error();
                return p;
            }
            recurrence = local.take();
        } else if (replacement && !replacement->absent) {
            auto local = eml_calendar::local(*timezone, calendar_number(m.values, 0x8228, 0x40, 8));
            if (!local.ok()) {
                error = local.error();
                return p;
            }
            recurrence = local.take();
        } else {
            auto time = named(m.values, 0xe, true);
            if (!time || time->absent) {
                fail("eml_export.calendar_recurrence_id");
                return p;
            }
            auto packed = calendar_number(m.values, 0xe, 3, 4, true);
            if (packed >> 17) {
                fail("eml_export.calendar_recurrence_id");
                return p;
            }
            recurrence.wYear = WORD(unsigned(data[16]) << 8 | data[17]);
            recurrence.wMonth = data[18];
            recurrence.wDay = data[19];
            recurrence.wHour = WORD((packed >> 12) & 31);
            recurrence.wMinute = WORD((packed >> 6) & 63);
            recurrence.wSecond = WORD(packed & 63);
        }
        FILETIME checked{};
        if (!SystemTimeToFileTime(&recurrence, &checked)) {
            fail("eml_export.calendar_recurrence_id");
            return p;
        }
        auto observances = eml_calendar::observances(*timezone, recurrence.wYear);
        if (!observances.ok()) {
            error = observances.error();
            return p;
        }
        for (const auto& property : observances.value())
            p.text += calendar_line(property);
    }
    const auto event_begin = p.text.size();
    p.text += "BEGIN:VEVENT\r\n";
    line("UID", calendar_text(uid));
    if (timezone && !series) {
        line("RECURRENCE-ID;TZID=\"" + timezone->id + "\"", eml_calendar::date(recurrence));
    }
    for (auto [name, time] : {std::pair{"DTSTART", start}, {"DTEND", end}, {"DTSTAMP", stamp}}) {
        if (timezone && std::string_view(name) != "DTSTAMP") {
            auto local = eml_calendar::local(*timezone, time);
            if (!local.ok()) {
                error = local.error();
                return p;
            }
            line(std::string(name) + ";TZID=\"" + timezone->id + "\"",
                 eml_calendar::date(local.value()));
        } else
            line(name, calendar_date(time));
        if (time % 10000000)
            line("X-OPENMAILSTUDIO-" + std::string(name) + "-FILETIME", std::to_string(time));
    }
    line("SEQUENCE", std::to_string(calendar_number(m.values, 0x8201, 3, 4)));
    if (!definition_bytes.empty())
        line("X-OPENMAILSTUDIO-TIMEZONE-DEFINITION-BASE64",
             b64({definition_bytes.data(), definition_bytes.size()}));
    if (weekly) {
        const auto& w = *weekly;
        auto expected_start = eml_calendar::minute_date(uint64_t(w.start) + w.start_offset),
             expected_end = eml_calendar::minute_date(uint64_t(w.start) + w.end_offset);
        auto actual_end = eml_calendar::local(*timezone, end);
        if (start % 600000000ull || end % 600000000ull || !expected_start.ok() ||
            !expected_end.ok() || !actual_end.ok() ||
            eml_calendar::date(expected_start.value()) != eml_calendar::date(recurrence) ||
            eml_calendar::date(expected_end.value()) != eml_calendar::date(actual_end.value())) {
            fail("eml_export.calendar_recurrence");
            return p;
        }
        constexpr const char* days[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
        std::string rule = "FREQ=WEEKLY;INTERVAL=" + std::to_string(w.period) + ";BYDAY=";
        for (unsigned i = 0; i < 7; ++i)
            if (w.mask & (1u << i)) {
                if (rule.back() != '=')
                    rule += ',';
                rule += days[i];
            }
        if (w.period > 1)
            rule += ";WKST=" + std::string(days[w.dow]);
        if (w.end_type == 0x2022)
            rule += ";COUNT=" + std::to_string(w.count);
        if (w.end_type == 0x2021) {
            auto until = eml_calendar::minute_date(uint64_t(w.end) + w.start_offset);
            if (!until.ok()) {
                error = until.error();
                return p;
            }
            auto utc = eml_calendar::utc(*timezone, until.value());
            if (!utc.ok()) {
                error = utc.error();
                return p;
            }
            rule += ";UNTIL=" + calendar_date(utc.value());
        }
        line("RRULE", rule);
        for (auto deleted : w.deleted) {
            if (std::any_of(w.exceptions.begin(), w.exceptions.end(),
                            [&](const auto& e) { return e.original / 1440 == deleted / 1440; }))
                continue;
            auto date = eml_calendar::minute_date(uint64_t(deleted) + w.start_offset);
            if (!date.ok()) {
                error = date.error();
                return p;
            }
            line("EXDATE;TZID=\"" + timezone->id + "\"", eml_calendar::date(date.value()));
        }
        line("X-OPENMAILSTUDIO-APPOINTMENT-RECUR-BASE64",
             b64({recurrence_bytes.data(), recurrence_bytes.size()}));
    }
    if (meeting_cancel)
        line("STATUS", "CANCELLED");
    if (auto sensitivity = find(m.values, 0x36); sensitivity && !sensitivity->absent) {
        auto level = number(m.values, 0x36, 3, 4);
        if (level > 3)
            fail("eml_export.calendar_sensitivity");
        else {
            constexpr const char* levels[] = {"PUBLIC", "X-PERSONAL", "PRIVATE", "CONFIDENTIAL"};
            line("CLASS", levels[level]);
        }
    }
    if (auto importance = find(m.values, 0x17); importance && !importance->absent) {
        auto level = number(m.values, 0x17, 3, 4);
        if (level > 2)
            fail("eml_export.calendar_importance");
        else
            line("PRIORITY", level == 2 ? "1" : level == 1 ? "5" : "9");
    }
    if (auto busy = named(m.values, 0x8205); busy && !busy->absent) {
        auto level = calendar_number(m.values, 0x8205, 3, 4);
        if (level > 4)
            fail("eml_export.calendar_busy");
        else {
            line("TRANSP", level == 0 || level == 4 ? "TRANSPARENT" : "OPAQUE");
            constexpr const char* names[] = {"FREE", "TENTATIVE", "BUSY", "OOF"};
            if (level < 4)
                line("X-MICROSOFT-CDO-BUSYSTATUS", names[level]);
            else
                line("X-OPENMAILSTUDIO-BUSYSTATUS-NUMBER", "4");
        }
    }
    if (auto intended = named(m.values, 0x8224); intended && !intended->absent) {
        auto level = calendar_number(m.values, 0x8224, 3, 4);
        if (level > 3)
            fail("eml_export.calendar_busy");
        else {
            constexpr const char* names[] = {"FREE", "TENTATIVE", "BUSY", "OOF"};
            line("X-MICROSOFT-CDO-INTENDEDSTATUS", names[level]);
        }
    }
    line("SUMMARY", calendar_text(heading(m.values, 0x37)));
    auto event_text = [&](const char* key, const std::string& value) {
        if (std::any_of(value.begin(), value.end(), [](unsigned char c) {
                return (c < 32 && c != '\t' && c != '\n' && c != '\r') || c == 127;
            })) {
            fail("eml_export.calendar_text");
            return;
        }
        line(key, calendar_text(value));
    };
    if (auto location = named(m.values, 0x8208); location && !location->absent)
        event_text("LOCATION", text(Values{*location}, location->prop_id));
    if (auto description = find(m.values, 0x1000); description && !description->absent)
        event_text("DESCRIPTION", text(m.values, 0x1000, kExportTextBytes));
    std::vector<Values> unsendable;
    if (auto roster = named(m.values, 0x825d); roster && !roster->absent) {
        if (roster->prop_type != 0x102) {
            fail("eml_export.calendar_recipient_stream");
            return p;
        }
        auto bytes = load(*roster, 1024 * 1024);
        if (error)
            return p;
        auto decoded = eml_calendar::recipients({bytes.data(), bytes.size()});
        if (!decoded.ok()) {
            error = decoded.error();
            return p;
        }
        unsendable = decoded.take();
        line("X-OPENMAILSTUDIO-UNSENDABLE-RECIPIENTS-BASE64", b64({bytes.data(), bytes.size()}));
    }
    auto calendar_address = [&](const Values& v, uint16_t smtp, uint16_t type, uint16_t email) {
        auto result = heading(v, smtp);
        if (result.empty() && lower(heading(v, type)) == "smtp")
            result = heading(v, email);
        if (result.empty())
            if (auto resolved = resolution(heading(v, type), heading(v, email)))
                result = resolved->smtp;
        return result;
    };
    // The saved calendar roster has attendance metadata unavailable in the
    // delivery table. Merge by resolved SMTP identity, leaving mail headers
    // untouched. Retain removed rows in the identity set so they stay removed.
    std::vector<const Values*> calendar_rows;
    std::set<std::string> roster_addresses;
    for (const auto& row : unsendable) {
        auto role = find(row, 0xc15);
        if (!role || role->absent || number(row, 0xc15, 3, 4) > 3) {
            fail("eml_export.calendar_recipient_role");
            return p;
        }
        auto identity = calendar_address(row, 0x39fe, 0x3002, 0x3003);
        if (!identity.empty())
            roster_addresses.insert(lower(identity));
        calendar_rows.push_back(&row);
    }
    for (const auto& row : m.recipients) {
        if (!unsendable.empty()) {
            auto identity = calendar_address(row.values, 0x39fe, 0x3002, 0x3003);
            if (!identity.empty() && roster_addresses.count(lower(identity)))
                continue;
        }
        calendar_rows.push_back(&row.values);
    }
    auto user = [&](const Values& v, uint16_t name, uint16_t smtp, uint16_t type, uint16_t email,
                    const std::string& key) {
        auto address_value = calendar_address(v, smtp, type, email);
        if (!address(address_value)) {
            fail("eml_export.calendar_address");
            return;
        }
        auto label = heading(v, name);
        line(key + (label.empty() ? "" : ";CN=\"" + calendar_text(label, true) + "\""),
             mailto(address_value));
    };
    const Values* organizer = nullptr;
    for (const auto* row : calendar_rows) {
        auto f = number(*row, 0x5ffd, 3, 4), role = number(*row, 0xc15, 3, 4);
        if (!(f & 0x20) && ((f & 2) || role == 0)) {
            if (organizer)
                fail("eml_export.calendar_organizer");
            organizer = row;
        }
    }
    if (organizer)
        user(*organizer, 0x3001, 0x39fe, 0x3002, 0x3003, "ORGANIZER");
    else {
        // MS-OXOCAL 4.2.2.3: a request omitting its organizer row uses the
        // SentRepresenting properties to reconstruct that row.
        user(m.values, 0x42, 0x5d02, 0x64, 0x65, "ORGANIZER");
    }
    size_t attendees = 0;
    for (const auto* row : calendar_rows) {
        auto f = number(*row, 0x5ffd, 3, 4), role = number(*row, 0xc15, 3, 4);
        if ((f & 0x22) || !role)
            continue;
        auto tracking = number(*row, 0x5fff, 3, 4);
        auto status = tracking == 2   ? "TENTATIVE"
                      : tracking == 3 ? "ACCEPTED"
                      : tracking == 4 ? "DECLINED"
                                      : "NEEDS-ACTION";
        auto key = "ATTENDEE;ROLE=" +
                   std::string(role == 2   ? "OPT-PARTICIPANT"
                               : role == 3 ? "NON-PARTICIPANT"
                                           : "REQ-PARTICIPANT") +
                   ";PARTSTAT=" + status +
                   ";RSVP=" + (number(m.values, 0x63, 0xb, 4) ? "TRUE" : "FALSE");
        user(*row, 0x3001, 0x39fe, 0x3002, 0x3003, key);
        ++attendees;
    }
    if (!attendees)
        fail("eml_export.calendar_attendees");
    if (calendar_number(m.values, 0x8503, 0xb, 4, 2)) {
        auto delta = named(m.values, 0x8501, 2);
        if (!delta || delta->absent)
            fail("eml_export.calendar_reminder");
        auto minutes = calendar_number(m.values, 0x8501, 3, 4, 2);
        if (minutes == 0x5ae980e1)
            minutes = 15;
        if (minutes > 0x7fffffff)
            fail("eml_export.calendar_reminder");
        p.text += "BEGIN:VALARM\r\nACTION:DISPLAY\r\nDESCRIPTION:Reminder\r\n";
        line("TRIGGER", "-PT" + std::to_string(minutes) + "M");
        p.text += "END:VALARM\r\n";
    }
    p.text += "END:VEVENT\r\n";
    if (weekly) {
        auto original = p.text.substr(event_begin);
        // Edit complete logical content-lines, including any UTF-8 folds.
        auto replace = [](std::string& event, const std::string& key, const std::string& value) {
            for (size_t begin = 0; begin < event.size();) {
                if (event.compare(begin, 14, "BEGIN:VALARM\r\n") == 0) {
                    auto end = event.find("END:VALARM\r\n", begin);
                    if (end == event.npos)
                        break;
                    begin = end + 12;
                    continue;
                }
                auto end = event.find("\r\n", begin);
                if (end == event.npos)
                    break;
                end += 2;
                while (end < event.size() && (event[end] == ' ' || event[end] == '\t')) {
                    end = event.find("\r\n", end);
                    if (end == event.npos)
                        break;
                    end += 2;
                }
                if (event.compare(begin, key.size(), key) == 0 &&
                    (event[begin + key.size()] == ':' || event[begin + key.size()] == ';'))
                    event.erase(begin, end - begin);
                else
                    begin = end;
            }
            if (!value.empty())
                event.insert(event.rfind("END:VEVENT\r\n"), calendar_line(value));
        };
        for (const auto& e : weekly->exceptions) {
            if (p.text.size() > kExportTextBytes ||
                original.size() > kExportTextBytes - p.text.size()) {
                fail("eml_export.text_limit");
                return p;
            }
            auto event = original;
            for (const auto& key : {"RRULE", "EXDATE", "X-OPENMAILSTUDIO-APPOINTMENT-RECUR-BASE64",
                                    "X-OPENMAILSTUDIO-TIMEZONE-DEFINITION-BASE64",
                                    "X-OPENMAILSTUDIO-DTSTART-FILETIME", "X-OPENMAILSTUDIO-DTEND-FILETIME"})
                replace(event, key, {});
            for (auto [key, time] :
                 {std::pair{"DTSTART", e.start}, {"DTEND", e.end}, {"RECURRENCE-ID", e.original}}) {
                auto date = eml_calendar::minute_date(time);
                if (!date.ok()) {
                    error = date.error();
                    return p;
                }
                // Ensure the source local time is real and unambiguous.
                auto checked = eml_calendar::utc(*timezone, date.value());
                if (!checked.ok()) {
                    error = checked.error();
                    return p;
                }
                replace(event, key,
                        std::string(key) + ";TZID=\"" + timezone->id +
                            "\":" + eml_calendar::date(date.value()));
            }
            auto exception_text = [&](const char* key, const std::vector<uint8_t>& raw) {
                auto text = decode(raw, 1200);
                if (std::any_of(text.begin(), text.end(), [](unsigned char c) {
                        return (c < 32 && c != '\t' && c != '\n' && c != '\r') || c == 127;
                    })) {
                    fail("eml_export.calendar_text");
                    return;
                }
                replace(event, key, std::string(key) + ":" + calendar_text(text));
            };
            if (e.flags & 1)
                exception_text("SUMMARY", e.subject);
            if (e.flags & 16)
                exception_text("LOCATION", e.location);
            if (e.busy) {
                auto busy = *e.busy;
                replace(event, "TRANSP",
                        std::string("TRANSP:") +
                            (busy == 0 || busy == 4 ? "TRANSPARENT" : "OPAQUE"));
                replace(event, "X-OPENMAILSTUDIO-BUSYSTATUS-NUMBER",
                        busy == 4 ? "X-OPENMAILSTUDIO-BUSYSTATUS-NUMBER:4" : "");
                constexpr const char* names[] = {"FREE", "TENTATIVE", "BUSY", "OOF"};
                replace(event, "X-MICROSOFT-CDO-BUSYSTATUS",
                        busy < 4 ? "X-MICROSOFT-CDO-BUSYSTATUS:" + std::string(names[busy]) : "");
            }
            if (e.meeting) {
                if (!(*e.meeting & 1) || (*e.meeting & ~7u)) {
                    fail("eml_export.calendar_state");
                    return p;
                }
                replace(event, "STATUS", *e.meeting & 4 ? "STATUS:CANCELLED" : "");
            }
            if (e.color)
                replace(event, "X-OPENMAILSTUDIO-APPOINTMENT-COLOR",
                        "X-OPENMAILSTUDIO-APPOINTMENT-COLOR:" + std::to_string(*e.color));
            if (e.reminder_set || e.reminder_delta) {
                auto begin = event.find("BEGIN:VALARM\r\n");
                if (begin != event.npos)
                    event.erase(begin, event.find("END:VALARM\r\n", begin) + 12 - begin);
                auto set =
                    e.reminder_set.value_or(uint32_t(calendar_number(m.values, 0x8503, 0xb, 4, 2)));
                if (set) {
                    auto minutes = e.reminder_delta.value_or(
                        uint32_t(calendar_number(m.values, 0x8501, 3, 4, 2)));
                    if (minutes == 0x5ae980e1)
                        minutes = 15;
                    if (minutes > 0x7fffffff) {
                        fail("eml_export.calendar_reminder");
                        return p;
                    }
                    event.insert(event.rfind("END:VEVENT\r\n"),
                                 "BEGIN:VALARM\r\nACTION:DISPLAY\r\nDESCRIPTION:"
                                 "Reminder\r\nTRIGGER:-PT" +
                                     std::to_string(minutes) + "M\r\nEND:VALARM\r\n");
                }
            }
            // MS-OXOCAL 2.2.6.10: series requests cannot carry exception
            // embedded messages; their bodies arrive in separate requests.
            // Do not substitute the series description for a changed body.
            if (e.flags & 0x200) {
                replace(event, "DESCRIPTION", {});
                replace(event, "X-OPENMAILSTUDIO-EXCEPTION-BODY-UNAVAILABLE",
                        "X-OPENMAILSTUDIO-EXCEPTION-BODY-UNAVAILABLE:TRUE");
                notices.insert("eml_export.calendar_exception_content_absent");
            }
            if (e.attachment && *e.attachment) {
                replace(event, "X-OPENMAILSTUDIO-EXCEPTION-ATTACHMENTS-UNAVAILABLE",
                        "X-OPENMAILSTUDIO-EXCEPTION-ATTACHMENTS-UNAVAILABLE:TRUE");
                notices.insert("eml_export.calendar_exception_content_absent");
            }
            if (event.size() > kExportTextBytes - p.text.size()) {
                fail("eml_export.text_limit");
                return p;
            }
            p.text += event;
        }
    }
    p.text += "END:VCALENDAR\r\n";
    return p;
}
} // namespace openmailstudio::msg::eml_detail
