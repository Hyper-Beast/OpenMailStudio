#include "browse_protocol.h"

#include <algorithm>

#include "browse_validation.h"

namespace openmailstudio::gui::browse {
using namespace validation;
namespace {
bool item(const Json& j, bool full) {
    for (auto k : {"calendar_roster", "locale_encoding"})
        if (j.at(k) && !is_bool(j, k))
            return false;
    if (j.at("security") && j.string_at("security") != "unverified" &&
        j.string_at("security") != "encrypted" && j.string_at("security") != "protected")
        return false;
    if (auto members = j.at("group_members")) {
        if (!full || j.string_at("item_kind") != "group" || members->kind != Json::Kind::kArray ||
            members->array.size() > 1024)
            return false;
        for (const auto& m : members->array)
            if (!text(m, "name", 8192) || !text(m, "address", 8192) ||
                !text(m, "address_type", 8192))
                return false;
    }
    if (j.at("item_kind") && (!text(j, "item_kind", 24) || !text(j, "display_name", 1536)))
        return false;
    if (auto f = j.at("fields")) {
        if (!full || f->kind != Json::Kind::kArray || f->array.size() > 160 ||
            !is_bool(j, "structured_partial"))
            return false;
        for (const auto& row : f->array)
            if (!text(row, "key", 40) || !text(row, "value", 16384))
                return false;
        auto o = j.at("occurrences");
        if (!o || o->kind != Json::Kind::kArray || o->array.size() > 64)
            return false;
        for (const auto& row : o->array)
            if (!text(row, "start", 24) || !text(row, "end", 24) || !text(row, "wallStart", 24) ||
                !text(row, "wallEnd", 24) || !text(row, "subject", 16384) ||
                !text(row, "location", 16384))
                return false;
    }
    if (auto e = j.at("match_excerpt");
        e && (full || !text(*e, "before", 76) || !text(*e, "term", 256) ||
              e->string_at("term").empty() || !text(*e, "after", 76) || !text(*e, "field", 12) ||
              !is_bool(*e, "possible")))
        return false;
    if (j.at("read") && !is_bool(j, "read"))
        return false;
    if (j.at("from_me") && (full || !is_bool(j, "from_me")))
        return false;
    const size_t headingLimit = full ? 12 * 1024 : 1536;
    if (j.at("sender_address") && (!full || !text(j, "sender_address", 1536)))
        return false;
    if (!nid(j, "nid") || !nid(j, "folder") || !j.uint_at("date") ||
        !text(j, "subject", headingLimit) || !text(j, "sender", headingLimit) ||
        !text(j, "recipients", 1536) || !text(j, "state", 32) || !is_bool(j, "associated") ||
        !is_bool(j, "attachment") || !is_bool(j, "truncated"))
        return false;
    if (j.string_at("state") != "ok" && j.string_at("state") != "missing" &&
        j.string_at("state") != "corrupt" && j.string_at("state") != "unsupported")
        return false;
    if (full) {
        if (j.at("html_available") && !is_bool(j, "html_available"))
            return false;
        if (j.at("rtf_available") && !is_bool(j, "rtf_available"))
            return false;
        if (j.at("plain_available") && !is_bool(j, "plain_available"))
            return false;
        if (!text(j, "cc", 1536) || !text(j, "attachments_state", 32))
            return false;
        auto metadata_state = j.string_at("attachments_state");
        if (metadata_state != "ok" && metadata_state != "truncated" &&
            metadata_state != "unavailable")
            return false;
        const auto* attachments = j.at("attachments");
        if (!attachments || attachments->kind != Json::Kind::kArray ||
            attachments->array.size() > msg::viewer_limits::attachments)
            return false;
        std::set<uint64_t> ids;
        for (const auto& attachment : attachments->array) {
            if (attachment.at("method") && !nid(attachment, "method"))
                return false;
            if (!nid(attachment, "nid") || !ids.insert(*attachment.uint_at("nid")).second ||
                !text(attachment, "name", 1536) || !attachment.uint_at("size") ||
                *attachment.uint_at("size") > INT32_MAX || !is_bool(attachment, "size_known"))
                return false;
            auto state = attachment.string_at("state");
            for (auto key :
                 {"hidden", "by_value", "name_from_row", "mime_from_row", "metadata_conflict"})
                if (attachment.at(key) && !is_bool(attachment, key))
                    return false;
            if (state != "ok" && state != "truncated" && state != "unavailable")
                return false;
        }
        auto state = j.string_at("body_state");
        if (!text(j, "body", 144 * 1024) ||
            (state != "plain" && state != "empty" && state != "html-only" && state != "rtf-only" &&
             state != "html-text" && state != "rtf-text" && state != "html-text-partial" &&
             state != "rtf-text-partial" && state != "truncated" && state != "absent" &&
             state != "unavailable"))
            return false;
    }
    return true;
}
} // namespace
Json response(const Request& r, uint64_t generation, const std::string& snapshot,
              const std::string& status, Json data) {
    Json j = object();
    j.object = {{"browse", number(1)},
                {"id", number(r.id)},
                {"op", string(r.op)},
                {"generation", number(generation)},
                {"snapshot", string(snapshot)},
                {"status", string(status)},
                {"done", boolean(status != "progress")},
                {"data", std::move(data)}};
    return j;
}
bool valid_response(const Json& j) {
    if (j.kind != Json::Kind::kObject || j.object.size() != 8 || j.uint_at("browse") != 1 ||
        !j.uint_at("id") || !*j.uint_at("id") || !j.uint_at("generation") ||
        !text(j, "snapshot", 64) ||
        (!j.string_at("snapshot").empty() && !digest(j.string_at("snapshot"))) ||
        !text(j, "op", 16) || !is_bool(j, "done"))
        return false;
    const auto* data = j.at("data");
    if (!data || data->kind != Json::Kind::kObject)
        return false;
    auto status = j.string_at("status"), op = j.string_at("op");
    if (!bool_at(j, "done")) {
        if (status != "progress" || !*j.uint_at("generation"))
            return false;
        if ((op == "page" || op == "search_page") && digest(j.string_at("snapshot")))
            return data->object.size() == 1 && data->string_at("phase") == "list";
        if (op == "check_pst" && digest(j.string_at("snapshot"))) {
            auto phase = data->string_at("phase");
            return data->object.size() == 1 &&
                   (phase == "blocks" || phase == "tables" || phase == "references");
        }
        if (op == "export_prepare" && digest(j.string_at("snapshot"))) {
            if (data->string_at("phase") == "write")
                return data->object.size() == 1;
            if (data->string_at("phase") == "finalize")
                return data->object.size() == 1;
            const auto completed = data->uint_at("completed"), total = data->uint_at("total");
            return data->string_at("phase") == "messages" && data->object.size() == 3 &&
                   completed && total && *completed < *total && *total <= UINT32_MAX;
        }
        if (op != "open" || !j.string_at("snapshot").empty())
            return false;
        const bool preview = data->string_at("phase") == "preview_index";
        if (data->string_at("phase") == "recovery_scan" || preview) {
            auto step = data->uint_at("step"), completed = data->uint_at("completed"),
                 total = data->uint_at("total");
            return data->object.size() == 4 && step && *step >= (preview ? 2u : 1u) &&
                   *step <= (preview ? 3u : 5u) && completed && total && *completed <= *total;
        }
        if (data->string_at("phase") == "index")
            return data->object.size() == 1;
        auto bytes = data->uint_at("bytes"), total = data->uint_at("total");
        return data->string_at("phase") == "read" && data->object.size() == 3 && bytes && total &&
               *total && *bytes <= *total;
    }
    if (status == "error" || status == "canceled")
        return text(*data, "code", 128);
    if (status != "ok")
        return false;
    if (op == "center") {
        auto rows = data->at("rows");
        if (!data->uint_at("job").value_or(0) || !data->uint_at("revision").value_or(0) ||
            !text(*data, "action", 24) || !text(*data, "state", 24))
            return false;
        auto action = data->string_at("action");
        if (action == "open" || action == "save_as" || action == "open_chunk") {
            if (!data->uint_at("key").value_or(0) || !text(*data, "name", 16384))
                return false;
            if (action != "open_chunk")
                return true;
            auto total = data->uint_at("total"), offset = data->uint_at("offset");
            if (!total || !offset || *total > kAttachmentLimit || *offset > *total ||
                !text(*data, "hex", 2 * kAttachmentChunk))
                return false;
            auto hex = data->string_at("hex");
            return hex.size() == 2 * std::min<uint64_t>(kAttachmentChunk, *total - *offset) &&
                   hex.find_first_not_of("0123456789abcdef") == hex.npos;
        }
        if (action == "locate")
            return data->uint_at("nid").value_or(0) != 0;
        if (action == "begin" || action == "advance" || action == "stop") {
            // Missing counters cannot be distinguished from zero by display clients.
            for (auto key : {"remaining", "saved", "duplicates", "unsupported",
                             "readErrors", "writeErrors", "checked", "fallback"})
                if (!data->uint_at(key))
                    return false;
            return data->uint_at("batch").value_or(0) != 0 && is_bool(*data, "finished") &&
                   is_bool(*data, "capacity") && is_bool(*data, "csvSaved");
        }
        if (action == "release")
            return !rows;
        auto at = data->uint_at("offset"), next = data->uint_at("next"),
             total = data->uint_at("matches");
        if (!rows || rows->kind != Json::Kind::kArray || rows->array.size() > 64 || !at || !next ||
            !total || *at > *next || *next > *total || *next - *at != rows->array.size())
            return false;
        auto valid_row = [](const Json& row) {
            return row.uint_at("key").value_or(0) && text(row, "name", 16384) &&
                   is_bool(row, "supported") && is_bool(row, "selected") && !row.at("body") &&
                   !row.at("path") && !row.at("recipients") && text(row, "subject", 1536);
        };
        if (auto sample = data->at("sample");
            sample && (!valid_row(*sample) ||
                       (sample->at("subjectName") && !text(*sample, "subjectName", 768))))
            return false;
        for (auto& row : rows->array) {
            if (!valid_row(row))
                return false;
        }
        return true;
    }
    if (op == "check_pst")
        return data->object.size() == 1 && is_bool(*data, "clean") && bool_at(*data, "clean");
    if (op == "hello")
        return data->uint_at("version") == 1 && data->uint_at("page_size") == 64 &&
               data->uint_at("body_bytes") == 96 * 1024 &&
               data->uint_at("resource_bytes") == 4096 && is_bool(*data, "readonly") &&
               bool_at(*data, "readonly") &&
               (!data->at("workspace") || is_bool(*data, "workspace")) &&
               (!data->at("export_eml") || is_bool(*data, "export_eml")) &&
               (!data->at("export_msg") || is_bool(*data, "export_msg"));
    if (op == "configure") {
        auto threads = data->uint_at("decode_threads");
        return threads && *threads && *threads <= 8;
    }
    if (op == "export_prepare" || op == "export_commit" || op == "export_abort") {
        auto token = data->uint_at("token");
        auto bytes = data->uint_at("bytes");
        return token && *token && bytes && *bytes &&
               *bytes <= (data->string_at("format") == "pst" ? util::mailbox_limits::pst_output
                                                             : 2ull << 30) &&
               (data->string_at("format") == "eml" || data->string_at("format") == "msg" ||
                data->string_at("format") == "pst");
    }
    if (op == "open")
        return *j.uint_at("generation") > 0 && digest(j.string_at("snapshot")) &&
               (!data->at("review_count") ||
                (data->at("recovery") && data->uint_at("review_count") &&
                 *data->uint_at("review_count") <= util::mailbox_limits::nodes)) &&
               data->uint_at("folders") &&
               *data->uint_at("folders") <= util::mailbox_limits::folders &&
               (!data->at("source_kind") || data->string_at("source_kind") == "ost" ||
                data->string_at("source_kind") == "pst" ||
                ((data->string_at("source_kind") == "eml" ||
                  data->string_at("source_kind") == "msg") &&
                 data->uint_at("nid") == 1 && data->uint_at("folders") == 0 &&
                 is_bool(*data, "export_eml") && !bool_at(*data, "export_eml"))) &&
               (!data->at("export_msg") ||
                (is_bool(*data, "export_msg") &&
                 (!bool_at(*data, "export_msg") || data->string_at("source_kind") == "pst" ||
                  data->string_at("source_kind") == "ost")));
    if (op == "unload")
        return data->object.empty();
    if (op == "close" || op == "cancel" || op == "stats")
        return true;
    if (op == "item" || op == "agenda_item")
        return item(*data, true);
    if (op == "recipients") {
        const auto total = data->uint_at("total"), offset = data->uint_at("offset");
        const auto* rows = data->at("rows");
        if (!nid(*data, "nid") || !total || *total > 262144 || !offset || *offset > *total ||
            !is_bool(*data, "partial") || !rows || rows->kind != Json::Kind::kArray ||
            rows->array.size() > 64 || rows->array.size() > *total - *offset ||
            (rows->array.empty() && *offset != *total))
            return false;
        size_t bytes = 0;
        for (const auto& row : rows->array) {
            const auto role = row.string_at("role");
            if (row.at("organizer") && !is_bool(row, "organizer"))
                return false;
            if ((role != "to" && role != "cc" && role != "bcc" && role != "other") ||
                !text(row, "name", 128 * 1024) || !text(row, "address", 128 * 1024))
                return false;
            auto length = row.at("name")->text.size() + row.at("address")->text.size();
            if (!length || (bytes += length) > 128 * 1024)
                return false;
        }
        return true;
    }
    if (op == "render") {
        if (data->at("simplified") && !is_bool(*data, "simplified"))
            return false;
        if (data->at("external_images") && !is_bool(*data, "external_images"))
            return false;
        if (data->at("html_encoding_fallback") && !is_bool(*data, "html_encoding_fallback"))
            return false;
        auto token = data->uint_at("token"), bytes = data->uint_at("bytes");
        auto kind = data->string_at("kind");
        return token && *token && nid(*data, "nid") && bytes &&
               *bytes <= msg::viewer_limits::body_input && (kind == "html" || kind == "rtf") &&
               text(*data, "url", 256) &&
               data->string_at("url") == "https://mail.invalid/" + std::to_string(*token) + "/body";
    }
    if (op == "render_close")
        return data->uint_at("token") && *data->uint_at("token");
    if (op == "search" || op == "search_step") {
        auto token = data->uint_at("token"), total = data->uint_at("total"),
             scanned = data->uint_at("scanned"), matches = data->uint_at("matches"),
             incomplete = data->uint_at("incomplete");
        return token && *token && total && *total <= util::mailbox_limits::nodes && scanned &&
               *scanned <= *total && matches && *matches <= *scanned && incomplete &&
               *incomplete <= *scanned && is_bool(*data, "finished") &&
               bool_at(*data, "finished") == (*scanned == *total);
    }
    if (op == "resource" || op == "render_resource" || op == "attachment_chunk") {
        if (!data->uint_at("offset") || !is_bool(*data, "more") ||
            !text(*data, "hex",
                  op == "attachment_chunk"  ? 2 * kAttachmentChunk
                  : op == "render_resource" ? 2 * kRenderChunk
                                            : 8192))
            return false;
        if (op == "attachment_chunk") {
            auto total = data->uint_at("total"), offset = data->uint_at("offset");
            if (!nid(*data, "nid") || !nid(*data, "attachment") || !total ||
                *total > kAttachmentLimit || *offset > *total)
                return false;
            auto n = std::min<uint64_t>(kAttachmentChunk, *total - *offset);
            if (data->string_at("hex").size() != 2 * n ||
                bool_at(*data, "more") != (*offset + n < *total))
                return false;
        }
        if (op == "resource" && (!nid(*data, "nid") || !data->uint_at("property")))
            return false;
        if (op == "render_resource") {
            auto token = data->uint_at("token"), total = data->uint_at("total"),
                 offset = data->uint_at("offset");
            auto mime = data->string_at("mime");
            auto size = data->string_at("hex").size() / 2;
            if (!token || !*token || !text(*data, "url", 256) || !total ||
                *total > msg::viewer_limits::body_input || *offset > *total ||
                size > *total - *offset || bool_at(*data, "more") != (*offset + size < *total) ||
                (mime != "text/html" && mime != "application/rtf" && mime != "image/png" &&
                 mime != "image/jpeg" && mime != "image/gif" && mime != "image/bmp"))
                return false;
            if (mime.rfind("image/", 0) == 0 && *total > msg::viewer_limits::image_file)
                return false;
        }
        const auto hex = data->string_at("hex");
        return hex.size() % 2 == 0 && std::all_of(hex.begin(), hex.end(), [](char c) {
                   return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
               });
    }
    if (op == "page" || op == "folders" || op == "search_page" || op == "review_page") {
        const auto* rows = data->at(op == "folders" ? "folders" : "items");
        auto total = data->uint_at("total"), offset = data->uint_at("offset");
        if (total && *total > (op == "folders" ? util::mailbox_limits::folders
                                               : util::mailbox_limits::nodes))
            return false;
        if (!rows || rows->kind != Json::Kind::kArray || rows->array.size() > 64 || !total ||
            !offset || *offset > *total || rows->array.size() > *total - *offset ||
            (rows->array.empty() && *offset != *total))
            return false;
        if (op == "page" && (!nid(*data, "folder") || !is_bool(*data, "associated")))
            return false;
        if (op == "search_page" && (!data->uint_at("token") || !*data->uint_at("token")))
            return false;
        std::set<uint64_t> ids;
        for (const auto& row : rows->array) {
            if (!nid(row, "nid") || !ids.insert(*row.uint_at("nid")).second)
                return false;
            if (op == "review_page") {
                const auto reason = row.string_at("reason");
                if (row.object.size() != 3 || !text(row, "subject", 259) ||
                    std::find(kReviewReasons.begin(), kReviewReasons.end(), reason) ==
                        kReviewReasons.end())
                    return false;
            } else if (op == "page") {
                if (!item(row, false) || row.uint_at("folder") != data->uint_at("folder") ||
                    bool_at(row, "associated") != bool_at(*data, "associated"))
                    return false;
            } else if (op == "search_page") {
                if (!item(row, false) || bool_at(row, "associated"))
                    return false;
            } else if ((row.at("module") &&
                        (!text(row, "module", 8) ||
                         (!row.string_at("module").empty() && row.string_at("module") != "people" &&
                          row.string_at("module") != "calendar"))) ||
                       (row.at("mail_visible") && !is_bool(row, "mail_visible")) ||
                       (row.at("inbox") && !is_bool(row, "inbox")) || !nid(row, "parent") ||
                       !text(row, "name", 1536) || !text(row, "state", 32) ||
                       !row.uint_at("normal") || !row.uint_at("associated"))
                return false;
        }
        return true;
    }
    return false;
}
bool Client::expect(const Request& r) {
    if (broken || r.id <= last_id_ || pending_.size() >= kPending ||
        !decode_request(encode(request(r))))
        return false;
    pending_[r.id] = r;
    last_id_ = r.id;
    return true;
}
std::optional<Json> Client::consume(std::string_view line) {
    auto reply = parse_json(line);
    if (broken || !reply || !valid_response(*reply)) {
        broken = true;
        return {};
    }
    auto id = *reply->uint_at("id");
    auto found = pending_.find(id);
    if (found == pending_.end() || reply->string_at("op") != found->second.op) {
        broken = true;
        return {};
    }
    const auto& r = found->second;
    const auto* data = reply->at("data");
    bool valid = true;
    if (r.generation)
        valid = reply->uint_at("generation") == r.generation &&
                reply->string_at("snapshot") == r.snapshot;
    if (reply->string_at("status") == "progress" && r.op == "export_prepare")
        valid &= (data->string_at("phase") == "write") == (r.format != "pst");
    if (reply->string_at("status") == "progress" && r.op == "open") {
        valid &= (data->string_at("phase") == "recovery_scan") == r.recover;
        if (data->string_at("phase") == "preview_index")
            valid &= r.auto_preview;
    }
    if (reply->string_at("status") == "ok") {
        if (r.op == "open") {
            const auto* scan = data->at("recovery");
            valid &= r.recover == (scan != nullptr);
            if (scan) {
                const auto kind = data->string_at("source_kind");
                valid &= (kind == "pst" || kind == "ost") &&
                         scan->string_at("mode") == r.recovery_mode &&
                         scan->uint_at("confirmed") && scan->uint_at("unreadable");
                if (!r.recovery_mode.empty()) {
                    const auto partial = scan->uint_at("partial");
                    valid &= partial && *partial <= scan->uint_at("confirmed").value_or(0) &&
                             (r.keep_partial || !*partial);
                }
            }
        }
        if (r.op == "open" && data->at("preview")) {
            const auto& preview = *data->at("preview");
            const auto count = preview.uint_at("found");
            valid &= r.auto_preview && !data->at("recovery") &&
                     data->string_at("source_kind") == "pst" && count && *count &&
                     *count <= util::mailbox_limits::nodes && text(preview, "field", 128) &&
                     preview.uint_at("offset") && preview.uint_at("relocated") &&
                     preview.uint_at("missing") && preview.uint_at("ambiguous");
        }
        if (r.op == "hello")
            ready = true;
        if (r.op == "center") {
            valid &= data->string_at("action") == r.args.string_at("action");
            auto action = r.args.string_at("action");
            if (action == "page" || action == "select")
                valid &= data->uint_at("revision") == r.args.uint_at("revision");
            if (action == "open" || action == "save_as" || action == "open_chunk")
                valid &= data->uint_at("key") == r.args.uint_at("key");
            if (action == "open_chunk")
                valid &= data->uint_at("offset") == r.args.uint_at("offset").value_or(0);
            if (action == "advance" || action == "stop")
                valid &= data->uint_at("batch") == r.args.uint_at("batch");
            if (action == "begin")
                valid &= data->uint_at("batch") == r.id;
            valid &=
                data->uint_at("job") ==
                (r.args.string_at("action") == "start" ? r.id : r.args.uint_at("job").value_or(0));
        }
        if (r.op == "configure")
            valid &= data->uint_at("decode_threads") == r.decode_threads;
        if (r.op == "export_prepare")
            valid &= data->uint_at("token") == r.id && data->string_at("format") == r.format;
        if (r.op == "export_commit" || r.op == "export_abort")
            valid &= data->uint_at("token") == r.token;
        if (r.op == "page")
            valid &= data->uint_at("folder") == r.nid && data->uint_at("offset") == r.offset &&
                     bool_at(*data, "associated") == r.associated;
        if (r.op == "folders")
            valid &= data->uint_at("offset") == r.offset;
        if (r.op == "folders" || r.op == "page" || r.op == "search_page" ||
            r.op == "review_page") {
            const auto* rows = data->at(r.op == "folders" ? "folders" : "items");
            valid &= data->uint_at("offset") == r.offset;
            valid &= rows->array.size() ==
                     std::min<uint64_t>(r.count, *data->uint_at("total") - r.offset);
        }
        if (r.op == "item" || r.op == "agenda_item" || r.op == "resource")
            valid &= data->uint_at("nid") == r.nid;
        if (r.op == "recipients")
            valid &= data->uint_at("nid") == r.nid && data->uint_at("offset") == r.offset &&
                     data->at("rows")->array.size() <= r.count;
        if (r.op == "attachment_chunk")
            valid &= data->uint_at("nid") == r.nid && data->uint_at("attachment") == r.attachment &&
                     data->uint_at("offset") == r.offset;
        if (r.op == "resource")
            valid &= data->uint_at("property") == r.property && data->uint_at("offset") == r.offset;
        if (r.op == "search")
            valid &= data->uint_at("token") == r.id;
        if (r.op == "search_step" || r.op == "search_page")
            valid &= data->uint_at("token") == r.token;
        if (r.op == "search_page") {
            auto total = *data->uint_at("total");
            if (r.through)
                valid &= total <= *r.through;
            if (data->at("anchor_index")) {
                auto pos = data->uint_at("anchor_index");
                valid &= r.anchor && pos && *pos < total;
            }
        }
        if (r.op == "render")
            valid &= data->uint_at("token") == r.id && data->uint_at("nid") == r.nid;
        if (r.op == "render_resource")
            valid &= data->uint_at("token") == r.token && data->string_at("url") == r.url &&
                     data->uint_at("offset") == r.offset &&
                     data->string_at("hex").size() / 2 ==
                         std::min<uint64_t>(r.count, *data->uint_at("total") - r.offset);
        if (r.op == "render_close")
            valid &= data->uint_at("token") == r.token;
    }
    if (!valid) {
        broken = true;
        return {};
    }
    if (bool_at(*reply, "done"))
        pending_.erase(found);
    else if (!r.progress) {
        broken = true;
        return {};
    }
    return reply;
}
} // namespace openmailstudio::gui::browse
