#include "browse_reply.h"
#define NOMINMAX
#include <windows.h>

namespace openmailstudio::cli {
namespace wire = gui::browse;
using gui::Json;
using wire::boolean;
using wire::number;
using wire::string;
Json item_json(const msg::BrowseItem& item, bool body) {
    Json j = wire::object();
    j.object = {{"nid", number(item.nid)},
                {"folder", number(item.folder)},
                {"date", number(item.date)},
                {"associated", boolean(item.associated)},
                {"attachment", boolean(item.attachment)},
                {"truncated", boolean(item.truncated)},
                {"subject", string(item.subject)},
                {"sender", string(item.sender)},
                {"recipients", string(item.recipients)},
                {"state", string(item.state)}};
    if (item.is_read)
        j.object["read"] = boolean(*item.is_read);
    if (!body && item.from_me)
        j.object["from_me"] = boolean(true);
    if (!item.item_kind.empty()) {
        j.object["item_kind"] = string(item.item_kind);
        j.object["display_name"] = string(item.display_name);
        if (body) {
            auto fields = wire::array(), occ = wire::array();
            for (auto& [k, v] : item.fields) {
                auto row = wire::object();
                row.object = {{"key", string(k)}, {"value", string(v)}};
                fields.array.push_back(std::move(row));
            }
            for (auto& o : item.occurrences) {
                auto row = wire::object();
                row.object = {
                    {"start", string(o.start)},          {"end", string(o.end)},
                    {"wallStart", string(o.wall_start)}, {"wallEnd", string(o.wall_end)},
                    {"subject", string(o.subject)},      {"location", string(o.location)}};
                occ.array.push_back(std::move(row));
            }
            j.object["fields"] = std::move(fields);
            j.object["occurrences"] = std::move(occ);
            j.object["structured_partial"] = boolean(item.structured_partial);
            if (item.group_members) {
                auto rows = wire::array();
                for (const auto& m : *item.group_members) {
                    auto row = wire::object();
                    row.object = {{"name", string(m.name)},
                                  {"address", string(m.address)},
                                  {"address_type", string(m.address_type)}};
                    rows.array.push_back(std::move(row));
                }
                j.object["group_members"] = std::move(rows);
            }
        }
    }
    if (item.match_excerpt) {
        auto match = wire::object();
        constexpr const char* fields[] = {"subject", "from",     "to",   "cc",
                                          "bcc",     "filename", "body", "recipient"};
        match.object = {{"field", string(fields[item.match_excerpt->field])},
                        {"before", string(item.match_excerpt->before)},
                        {"term", string(item.match_excerpt->term)},
                        {"after", string(item.match_excerpt->after)},
                        {"possible", boolean(item.match_excerpt->possible)}};
        j.object["match_excerpt"] = std::move(match);
    }
    if (body) {
        if (!item.sender_address.empty())
            j.object["sender_address"] = string(item.sender_address);
        j.object["cc"] = string(item.cc);
        j.object["attachments_state"] = string(item.attachments_state);
        auto attachments = wire::array();
        size_t quoted_names = 0;
        constexpr size_t name_budget = 256 * 1024;
        for (const auto& a : item.attachments)
            quoted_names += gui::json_quote(a.name).size();
        for (const auto& attachment : item.attachments) {
            auto row = wire::object();
            row.object = {{"nid", number(attachment.nid)},
                          {"name", string(attachment.name)},
                          {"size", number(attachment.size)},
                          {"size_known", boolean(attachment.size_known)},
                          {"hidden", boolean(attachment.hidden)},
                          {"by_value", boolean(attachment.by_value)},
                          {"method", number(attachment.method)},
                          {"state", string(attachment.state)}};
            if (attachment.name_from_row)
                row.object["name_from_row"] = boolean(true);
            if (attachment.mime_from_row)
                row.object["mime_from_row"] = boolean(true);
            if (attachment.metadata_conflict)
                row.object["metadata_conflict"] = boolean(true);
            if (quoted_names > name_budget) {
                auto& name = row.object["name"].text;
                const size_t share = name_budget / item.attachments.size();
                bool clipped = false;
                while (gui::json_quote(name).size() > share) {
                    size_t cut = (name.size() * 3) / 4;
                    while (cut && (uint8_t(name[cut]) & 0xc0) == 0x80)
                        --cut;
                    name.resize(cut);
                    clipped = true;
                }
                if (clipped) {
                    if (attachment.state == "ok")
                        row.object["state"] = string("truncated");
                    j.object["truncated"] = boolean(true);
                }
            }
            attachments.array.push_back(std::move(row));
        }
        j.object["attachments"] = std::move(attachments);
        j.object["body"] = string(item.body);
        j.object["body_state"] = string(item.body_state);
        j.object["html_available"] = boolean(item.html_available);
        j.object["rtf_available"] = boolean(item.rtf_available);
        j.object["plain_available"] = boolean(item.plain_available);
    }
    return j;
}
Json search_json(const msg::MailSearchProgress& progress) {
    auto data = wire::object();
    data.object = {
        {"token", number(progress.token)},           {"total", number(progress.total)},
        {"scanned", number(progress.scanned)},       {"matches", number(progress.matches)},
        {"incomplete", number(progress.incomplete)}, {"finished", boolean(progress.finished)}};
    return data;
}
void BrowseReply::error(std::string code) {
    status = code == "browse.canceled" ? "canceled" : "error";
    data = wire::object();
    data.object["code"] = string(std::move(code));
}
void BrowseReply::report(const util::DataError& e) {
    const bool disk_full = e.kind == util::ErrorKind::kIo &&
                           (e.value == ERROR_DISK_FULL || e.value == ERROR_HANDLE_DISK_FULL) &&
                           (e.field.starts_with("FileWriter.") || e.field.starts_with("export.") ||
                            e.field.starts_with("spool."));
    error(disk_full ? "output.disk_full" : e.field);
    data.object["kind"] = string(util::error_kind_name(e.kind));
    data.object["offset"] = number(e.offset);
    if (e.field == "recovery.low_space") {
        data.object["estimated"] = number(e.offset);
        data.object["available"] = number(e.value);
    }
}
} // namespace openmailstudio::cli
