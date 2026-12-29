#include "browse_protocol.h"

#include <algorithm>

#include "browse_validation.h"

namespace openmailstudio::gui::browse {
using namespace validation;
Json object() {
    Json j;
    j.kind = Json::Kind::kObject;
    return j;
}
Json array() {
    Json j;
    j.kind = Json::Kind::kArray;
    return j;
}
Json number(uint64_t n) {
    Json j;
    j.kind = Json::Kind::kNumber;
    j.text = std::to_string(n);
    return j;
}
Json string(std::string s) {
    Json j;
    j.kind = Json::Kind::kString;
    j.text = std::move(s);
    return j;
}
Json boolean(bool value) {
    Json j;
    j.kind = Json::Kind::kBoolean;
    j.text = value ? "true" : "false";
    return j;
}
std::string encode(const Json& value) {
    switch (value.kind) {
    case Json::Kind::kNull:
        return "null";
    case Json::Kind::kString:
        return json_quote(value.text);
    case Json::Kind::kNumber:
    case Json::Kind::kBoolean:
        return value.text;
    case Json::Kind::kObject: {
        std::string out = "{";
        for (const auto& [key, item] : value.object) {
            if (out.size() > 1)
                out += ',';
            out += json_quote(key) + ':' + encode(item);
        }
        return out + '}';
    }
    case Json::Kind::kArray: {
        std::string out = "[";
        for (const auto& item : value.array) {
            if (out.size() > 1)
                out += ',';
            out += encode(item);
        }
        return out + ']';
    }
    }
    return {};
}
bool is_bool(const Json& j, std::string_view key) {
    const auto* p = j.at(key);
    return p && p->kind == Json::Kind::kBoolean;
}
bool bool_at(const Json& j, std::string_view key) {
    return is_bool(j, key) && j.at(key)->text == "true";
}
std::optional<msg::ListView> list_view(const Json& j) {
    if (j.kind != Json::Kind::kObject || j.object.size() != 3 || !is_bool(j, "descending"))
        return {};
    msg::ListView v{j.string_at("filter"), j.string_at("by"), bool_at(j, "descending")};
    if (!v.valid())
        return {};
    return v;
}
namespace {
constexpr const char* field_names[] = {"subject", "from", "to", "cc", "bcc", "filename", "body"};
static_assert(std::size(field_names) == msg::SearchFieldCount);
using Criteria = msg::SearchCriteria;
constexpr std::pair<const char*, msg::SearchRange Criteria::*> ranges[] = {
    {"date", &Criteria::date},
    {"sent", &Criteria::sent},
    {"modified", &Criteria::modified},
    {"expires", &Criteria::expires},
    {"size", &Criteria::size}};
Json encode_criteria(const Criteria& c) {
    Json j = object();
    for (size_t i = 0; i < c.fields.size(); ++i)
        if (!c.fields[i].empty())
            j.object[field_names[i]] = string(c.fields[i]);
    if (c.read)
        j.object["read"] = boolean(*c.read);
    if (c.attachment)
        j.object["attachment"] = boolean(*c.attachment);
    if (c.flagged)
        j.object["flagged"] = boolean(*c.flagged);
    if (c.importance)
        j.object["importance"] = number(*c.importance);
    if (c.sensitivity)
        j.object["sensitivity"] = number(*c.sensitivity);
    for (auto [name, member] : ranges) {
        const auto& range = c.*member;
        if (range.after)
            j.object[std::string(name) + "Min"] = number(*range.after);
        if (range.before)
            j.object[std::string(name) + "End"] = number(*range.before);
    }
    return j;
}
} // namespace
std::optional<msg::SearchCriteria> search_criteria(const Json& j) {
    if (j.kind != Json::Kind::kObject)
        return {};
    Criteria c;
    size_t decoded = 0;
    for (size_t i = 0; i < c.fields.size(); ++i)
        if (const auto* p = j.at(field_names[i])) {
            if (p->kind != Json::Kind::kString || p->text.empty() || p->text.size() > 256 ||
                p->text.find('\0') != std::string::npos)
                return {};
            c.fields[i] = p->text;
            ++decoded;
        }
    for (auto [name, dest] :
         {std::pair{"read", &c.read}, {"flagged", &c.flagged}, {"attachment", &c.attachment}})
        if (j.at(name)) {
            if (!is_bool(j, name))
                return {};
            *dest = bool_at(j, name);
            ++decoded;
        }
    for (auto [name, dest] :
         {std::pair{"importance", &c.importance}, {"sensitivity", &c.sensitivity}})
        if (j.at(name)) {
            auto n = j.uint_at(name);
            if (!n || *n > (dest == &c.importance ? 2u : 3u))
                return {};
            *dest = static_cast<unsigned>(*n);
            ++decoded;
        }
    for (auto [name, member] : ranges) {
        auto& r = c.*member;
        for (auto [suffix, dest] : {std::pair{"Min", &r.after}, {"End", &r.before}}) {
            std::string key = std::string(name) + suffix;
            if (!j.at(key))
                continue;
            auto n = j.uint_at(key);
            if (!n ||
                *n > (member == &Criteria::size ? UINT64_C(4294967296) : UINT64_C(265046860800000)))
                return {};
            *dest = *n;
            ++decoded;
        }
        if (r.after && r.before && *r.after >= *r.before)
            return {};
    }
    if (decoded != j.object.size())
        return {};
    return c;
}
std::optional<Request> decode_request(std::string_view line) {
    if (line.size() > kCommandBytes)
        return {};
    auto json = parse_json(line);
    if (!json || json->kind != Json::Kind::kObject || json->uint_at("browse") != 1 ||
        !json->uint_at("id") || !*json->uint_at("id") || !text(*json, "op", 16))
        return {};
    const auto& j = *json;
    Request r;
    r.id = *j.uint_at("id");
    r.op = j.string_at("op");
    std::set<std::string> allowed{"browse", "id", "op"};
    if (r.op == "configure") {
        allowed.insert("decode_threads");
        auto threads = j.uint_at("decode_threads");
        if (!threads || !*threads || *threads > 8)
            return {};
        r.decode_threads = static_cast<unsigned>(*threads);
    } else if (r.op == "open") {
        allowed.insert("path");
        if (!text(j, "path", 131040) || j.string_at("path").empty())
            return {};
        r.path = j.string_at("path");
        if (j.at("workspace")) {
            allowed.insert("workspace");
            if (!is_bool(j, "workspace") || !bool_at(j, "workspace") || j.at("recover") ||
                j.at("auto_preview"))
                return {};
            r.workspace = true;
        }
        if (j.at("recover")) {
            allowed.insert("recover");
            if (!is_bool(j, "recover"))
                return {};
            r.recover = bool_at(j, "recover");
        }
        if (j.at("recovery_mode")) {
            allowed.insert("recovery_mode");
            r.recovery_mode = j.string_at("recovery_mode");
            if (!r.recover || (r.recovery_mode != "deep" && r.recovery_mode != "deleted"))
                return {};
        }
        if (j.at("keep_partial")) {
            allowed.insert("keep_partial");
            if (r.recovery_mode.empty() || !is_bool(j, "keep_partial"))
                return {};
            r.keep_partial = bool_at(j, "keep_partial");
        }
        if (j.at("auto_preview")) {
            allowed.insert("auto_preview");
            if (!is_bool(j, "auto_preview"))
                return {};
            r.auto_preview = bool_at(j, "auto_preview");
            if (r.auto_preview && r.recover)
                return {};
        }
        if (j.at("progress")) {
            allowed.insert("progress");
            if (!is_bool(j, "progress"))
                return {};
            r.progress = bool_at(j, "progress");
        }
    } else if (r.op == "cancel") {
        allowed.insert("target");
        if (!j.uint_at("target") || *j.uint_at("target") >= r.id)
            return {};
        r.target = *j.uint_at("target");
    } else if (r.op != "hello" && r.op != "close") {
        if (r.op != "unload" && r.op != "folders" && r.op != "page" && r.op != "item" &&
            r.op != "agenda_item" && r.op != "resource" && r.op != "stats" && r.op != "search" &&
            r.op != "search_step" && r.op != "search_page" && r.op != "render" &&
            r.op != "render_resource" && r.op != "render_close" && r.op != "attachment_chunk" &&
            r.op != "recipients" && r.op != "export_prepare" && r.op != "export_commit" &&
            r.op != "export_abort" && r.op != "check_pst" && r.op != "center" &&
            r.op != "review_page")
            return {};
        allowed.insert("generation");
        allowed.insert("snapshot");
        if (!j.uint_at("generation") || !*j.uint_at("generation") || !text(j, "snapshot", 64) ||
            !digest(j.string_at("snapshot")))
            return {};
        r.generation = *j.uint_at("generation");
        r.snapshot = j.string_at("snapshot");
        if (r.op == "center") {
            allowed.insert("args");
            auto p = j.at("args");
            if (!p || !text(*p, "action", 24) || p->string_at("action").empty() ||
                (p->string_at("action") != "start" && !p->uint_at("job").value_or(0)))
                return {};
            r.args = *p;
        }
        if (r.op == "check_pst" && j.at("progress")) {
            allowed.insert("progress");
            if (!is_bool(j, "progress"))
                return {};
            r.progress = bool_at(j, "progress");
        }
        if (r.op == "export_prepare") {
            allowed.insert({"nid", "path", "format"});
            const bool rebuild = j.string_at("format") == "pst";
            if (j.at("allow_space_estimate")) {
                if (!rebuild || !is_bool(j, "allow_space_estimate"))
                    return {};
                allowed.insert("allow_space_estimate");
                r.allow_space_estimate = bool_at(j, "allow_space_estimate");
            }
            if (j.at("progress")) {
                allowed.insert("progress");
                if (!is_bool(j, "progress"))
                    return {};
                r.progress = bool_at(j, "progress");
            }
            if (!nid(j, "nid") || (rebuild != (*j.uint_at("nid") == 0)) ||
                !text(j, "path", 131040) || j.string_at("path").empty() ||
                (!rebuild && j.string_at("format") != "eml" && j.string_at("format") != "msg"))
                return {};
            r.nid = *j.uint_at("nid");
            r.path = j.string_at("path");
            r.format = j.string_at("format");
        }
        if (r.op == "render" && j.at("mark_links")) {
            allowed.insert("mark_links");
            if (!is_bool(j, "mark_links"))
                return {};
            r.mark_links = bool_at(j, "mark_links");
        }
        if (r.op == "render" && j.at("allow_plain")) {
            allowed.insert("allow_plain");
            if (!is_bool(j, "allow_plain"))
                return {};
            r.allow_plain = bool_at(j, "allow_plain");
        }
        if ((r.op == "item" && j.at("window_day")) || r.op == "agenda_item") {
            auto d = j.uint_at("window_day");
            if (!d || !*d || *d > 2982580)
                return {};
            allowed.insert("window_day");
            r.window_day = uint32_t(*d);
        }
        if (r.op == "item" && j.at("keep_transfer")) {
            allowed.insert("keep_transfer");
            if (!is_bool(j, "keep_transfer"))
                return {};
            r.keep_transfer = bool_at(j, "keep_transfer");
        }
        if (r.op == "render" && j.at("rtf_fonts")) {
            allowed.insert("rtf_fonts");
            if (!is_bool(j, "rtf_fonts"))
                return {};
            r.rtf_fonts = bool_at(j, "rtf_fonts");
        }
        if (r.op == "attachment_chunk") {
            allowed.insert({"nid", "attachment", "offset"});
            if (!nid(j, "nid") || !nid(j, "attachment") || !j.uint_at("offset") ||
                *j.uint_at("offset") > kAttachmentLimit)
                return {};
            r.nid = *j.uint_at("nid");
            r.attachment = *j.uint_at("attachment");
            r.offset = *j.uint_at("offset");
        }
        if (r.op == "recipients" && j.at("calendar_guests")) {
            allowed.insert("calendar_guests");
            if (!is_bool(j, "calendar_guests"))
                return {};
            r.calendar_guests = bool_at(j, "calendar_guests");
        }
        if (r.op == "folders" || r.op == "page" || r.op == "resource" || r.op == "search_page" ||
            r.op == "render_resource" || r.op == "recipients" || r.op == "review_page") {
            allowed.insert("offset");
            allowed.insert("count");
            if (!j.uint_at("offset") || !j.uint_at("count") || !*j.uint_at("count") ||
                *j.uint_at("count") > (r.op == "render_resource" ? kRenderChunk
                                       : r.op == "resource"      ? 4096u
                                                                 : 64u))
                return {};
            r.offset = *j.uint_at("offset");
            r.count = *j.uint_at("count");
        }
        if (r.op == "page" || r.op == "item" || r.op == "agenda_item" || r.op == "resource" ||
            r.op == "search" || r.op == "render" || r.op == "recipients") {
            allowed.insert("nid");
            if (!nid(j, "nid"))
                return {};
            r.nid = *j.uint_at("nid");
        }
        if (r.op == "page") {
            allowed.insert("associated");
            if (!is_bool(j, "associated"))
                return {};
            r.associated = bool_at(j, "associated");
        }
        if (r.op == "page" || r.op == "search_page") {
            if (j.at("progress")) {
                allowed.insert("progress");
                if (!is_bool(j, "progress"))
                    return {};
                r.progress = bool_at(j, "progress");
            }
            if (auto field = j.at("view")) {
                allowed.insert("view");
                auto v = list_view(*field);
                if (!v)
                    return {};
                r.view = *v;
                r.ordered_search = r.op == "search_page";
            }
        }
        if (r.op == "search_page" && r.ordered_search && j.at("through")) {
            allowed.insert("through");
            auto n = j.uint_at("through");
            if (!n || *n > util::mailbox_limits::nodes || r.offset > *n)
                return {};
            r.through = static_cast<size_t>(*n);
            if (j.at("anchor")) {
                allowed.insert("anchor");
                if (!nid(j, "anchor"))
                    return {};
                r.anchor = static_cast<uint32_t>(*j.uint_at("anchor"));
            }
        }
        if (r.op == "resource") {
            allowed.insert("property");
            if (!j.uint_at("property") || *j.uint_at("property") > UINT16_MAX)
                return {};
            r.property = *j.uint_at("property");
        }
        if (r.op == "search") {
            allowed.insert("query");
            allowed.insert("include_body");
            if (auto p = j.at("criteria")) {
                allowed.insert("criteria");
                auto c = search_criteria(*p);
                if (!c)
                    return {};
                r.criteria = std::move(*c);
            }
            if (!text(j, "query", 1024) || (j.string_at("query").empty() && r.criteria.empty()) ||
                !is_bool(j, "include_body"))
                return {};
            r.query = j.string_at("query");
            r.include_body = bool_at(j, "include_body");
            if (j.at("subfolders")) {
                allowed.insert("subfolders");
                if (!is_bool(j, "subfolders") || !r.nid)
                    return {};
                r.subfolders = bool_at(j, "subfolders");
            }
        }
        if (r.op == "search_step" || r.op == "search_page" || r.op == "render_resource" ||
            r.op == "render_close" || r.op == "export_commit" || r.op == "export_abort") {
            allowed.insert("token");
            if (!j.uint_at("token") || !*j.uint_at("token") || *j.uint_at("token") >= r.id)
                return {};
            r.token = *j.uint_at("token");
        }
        if (r.op == "render_resource") {
            allowed.insert("url");
            if (!text(j, "url", 256) || j.string_at("url").empty() ||
                r.offset > msg::viewer_limits::body_input)
                return {};
            r.url = j.string_at("url");
        }
    }
    for (const auto& [key, _] : j.object)
        if (!allowed.count(key))
            return {};
    return r;
}
Json request(const Request& r) {
    Json j = object();
    j.object = {{"browse", number(1)}, {"id", number(r.id)}, {"op", string(r.op)}};
    if (r.progress && (r.op == "page" || r.op == "search_page" || r.op == "check_pst"))
        j.object["progress"] = boolean(true);
    if (r.op == "configure") {
        j.object["decode_threads"] = number(r.decode_threads);
    } else if (r.op == "open") {
        j.object["path"] = string(r.path);
        if (r.workspace)
            j.object["workspace"] = boolean(true);
        if (r.recover)
            j.object["recover"] = boolean(true);
        if (!r.recovery_mode.empty())
            j.object["recovery_mode"] = string(r.recovery_mode);
        if (r.keep_partial)
            j.object["keep_partial"] = boolean(true);
        if (r.auto_preview)
            j.object["auto_preview"] = boolean(true);
        if (r.progress)
            j.object["progress"] = boolean(true);
    } else if (r.op == "cancel")
        j.object["target"] = number(r.target);
    else if (r.op != "hello" && r.op != "close") {
        j.object["generation"] = number(r.generation);
        j.object["snapshot"] = string(r.snapshot);
        if (r.op == "center")
            j.object["args"] = r.args;
        if (r.op == "export_prepare") {
            j.object["nid"] = number(r.nid);
            j.object["path"] = string(r.path);
            j.object["format"] = string(r.format);
            if (r.allow_space_estimate)
                j.object["allow_space_estimate"] = boolean(true);
            if (r.progress)
                j.object["progress"] = boolean(true);
        }
        if (r.op == "render" && r.mark_links)
            j.object["mark_links"] = boolean(true);
        if (r.op == "render" && r.rtf_fonts)
            j.object["rtf_fonts"] = boolean(true);
        if (r.op == "render" && r.allow_plain)
            j.object["allow_plain"] = boolean(true);
        if (r.op == "item" && r.keep_transfer)
            j.object["keep_transfer"] = boolean(true);
        if ((r.op == "item" || r.op == "agenda_item") && r.window_day)
            j.object["window_day"] = number(r.window_day);
        if (r.op == "attachment_chunk") {
            j.object["nid"] = number(r.nid);
            j.object["attachment"] = number(r.attachment);
            j.object["offset"] = number(r.offset);
        }
        if (r.op == "folders" || r.op == "page" || r.op == "resource" || r.op == "search_page" ||
            r.op == "render_resource" || r.op == "recipients" || r.op == "review_page") {
            j.object["offset"] = number(r.offset);
            j.object["count"] = number(r.count);
            if (r.op == "recipients" && r.calendar_guests)
                j.object["calendar_guests"] = boolean(true);
        }
        if (r.op == "page" || r.op == "item" || r.op == "agenda_item" || r.op == "resource" ||
            r.op == "search" || r.op == "render" || r.op == "recipients")
            j.object["nid"] = number(r.nid);
        if (r.op == "page")
            j.object["associated"] = boolean(r.associated);
        if ((r.op == "page" && r.view != msg::ListView{}) ||
            (r.op == "search_page" && r.ordered_search)) {
            auto v = object();
            v.object = {{"by", string(r.view.by)},
                        {"filter", string(r.view.filter)},
                        {"descending", boolean(r.view.descending)}};
            j.object["view"] = std::move(v);
        }
        if (r.op == "resource")
            j.object["property"] = number(r.property);
        if (r.op == "search_page" && r.through) {
            j.object["through"] = number(*r.through);
            if (r.anchor)
                j.object["anchor"] = number(r.anchor);
        }
        if (r.op == "search") {
            j.object["query"] = string(r.query);
            j.object["include_body"] = boolean(r.include_body);
            if (!r.criteria.empty())
                j.object["criteria"] = encode_criteria(r.criteria);
            if (r.subfolders)
                j.object["subfolders"] = boolean(true);
        }
        if (r.op == "search_step" || r.op == "search_page" || r.op == "render_resource" ||
            r.op == "render_close" || r.op == "export_commit" || r.op == "export_abort")
            j.object["token"] = number(r.token);
        if (r.op == "render_resource")
            j.object["url"] = string(r.url);
    }
    return j;
}
} // namespace openmailstudio::gui::browse
