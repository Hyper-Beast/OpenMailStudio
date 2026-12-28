#include "browse_preview.h"
#include <algorithm>

namespace openmailstudio::cli {
namespace wire = gui::browse;
using gui::Json;
using wire::boolean;
using wire::number;
using wire::string;
void BrowsePreview::render(const wire::Request& r, msg::BrowseSession* session,
                           msg::StandaloneFile* single, const msg::BrowseCancel& cancel,
                           BrowseReply& reply) {
    auto& [data, status] = reply;
    if (renders.size() == 5)
        reply.error("preview.context_limit");
    else {
        util::Result<msg::MailDocument> document =
            single ? (single->rich.kind.empty()
                          ? util::Result<msg::MailDocument>(util::make_error(
                                util::ErrorKind::kUnsupported, "preview.unavailable", 0))
                          : util::Result<msg::MailDocument>(single->rich))
                   : session->document(static_cast<uint32_t>(r.nid), msg::kBodyInputBytes, cancel,
                                       r.allow_plain);
        if (!document.ok())
            reply.report(document.error());
        else {
            RenderContext context;
            bool externalImages = false, simplified = false;
            context.nid = static_cast<uint32_t>(r.nid);
            context.document = document.take();
            if ((r.rtf_fonts && context.document.kind == "rtf") ||
                context.document.kind == "plain") {
                auto html = msg::reader_markup(context.document, simplified, cancel,
                                               single ? nullptr : &context.rtf_bitmap);
                if (!html.ok())
                    reply.report(html.error());
                else {
                    context.document.kind = "html";
                    context.document.bytes.assign(html.value().begin(), html.value().end());
                }
            }
            if (context.document.kind == "html") {
                auto prepared = msg::prepare_preview_html(
                    std::string(context.document.bytes.begin(), context.document.bytes.end()), r.id,
                    cancel, r.mark_links);
                if (!prepared.ok())
                    reply.report(prepared.error());
                else {
                    auto value = prepared.take();
                    externalImages = value.external_images;
                    context.document.bytes.assign(value.html.begin(), value.html.end());
                    context.images = std::move(value.images);
                    context.embedded = std::move(value.embedded);
                }
            }
            if (status == "ok" && !cancel()) {
                data.object = {
                    {"token", number(r.id)},
                    {"nid", number(r.nid)},
                    {"kind", string(context.document.kind)},
                    {"bytes", number(context.document.bytes.size())},
                    {"url", string("https://mail.invalid/" + std::to_string(r.id) + "/body")}};
                if (externalImages)
                    data.object["external_images"] = boolean(true);
                if (simplified)
                    data.object["simplified"] = boolean(true);
                if (context.document.html_encoding_fallback)
                    data.object["html_encoding_fallback"] = boolean(true);
                renders.emplace(r.id, std::move(context));
            }
        }
    }
}

bool BrowsePreview::close(uint64_t token) {
    if (!renders.erase(token))
        return false;
    for (auto it = image_order.begin(); it != image_order.end();)
        if (it->first == token) {
            image_cache_bytes -= image_cache.at(*it).bytes.size();
            image_cache.erase(*it);
            it = image_order.erase(it);
        } else
            ++it;
    return true;
}
void BrowsePreview::resource(const wire::Request& r, msg::BrowseSession* session,
                             msg::StandaloneFile* single, const msg::BrowseCancel& cancel,
                             BrowseReply& reply) {
    auto& [data, status] = reply;
    auto context = renders.find(r.token);
    if (context == renders.end())
        reply.error("preview.stale");
    else {
        const std::vector<uint8_t>* bytes = nullptr;
        std::string mime;
        auto& render = context->second;
        if (r.url == "https://mail.invalid/" + std::to_string(r.token) + "/body") {
            bytes = &render.document.bytes;
            mime = render.document.kind == "html" ? "text/html" : "application/rtf";
        } else {
            auto image = render.images.find(r.url);
            auto embedded = render.embedded.find(r.url);
            if (image == render.images.end() && embedded == render.embedded.end())
                reply.error("preview.resource_denied");
            else {
                ImageKey key{r.token, r.url};
                auto cached = image_cache.find(key);
                if (cached == image_cache.end()) {
                    auto loaded = embedded != render.embedded.end()
                                      ? util::Result<msg::InlineImage>(embedded->second)
                                  : render.rtf_bitmap && image->second == "rtf-ole"
                                      ? session->rtf_bitmap(render.nid, cancel)
                                  : single ? single->image(image->second)
                                           : session->inline_image(render.nid, image->second,
                                                                   msg::kInlineImageBytes, cancel);
                    if (!loaded.ok())
                        reply.report(loaded.error());
                    else if (!render.admitted_images.contains(r.url) &&
                             loaded.value().bytes.size() >
                                 msg::viewer_limits::message_images - render.image_bytes)
                        reply.error("preview.image_budget");
                    else if (!cancel()) {
                        if (render.admitted_images.emplace(r.url, loaded.value().bytes.size())
                                .second)
                            render.image_bytes += loaded.value().bytes.size();
                        while (!image_order.empty() &&
                               (image_order.size() >= 16 ||
                                loaded.value().bytes.size() >
                                    msg::viewer_limits::image_cache - image_cache_bytes)) {
                            image_cache_bytes -= image_cache.at(image_order.front()).bytes.size();
                            image_cache.erase(image_order.front());
                            image_order.pop_front();
                        }
                        image_order.push_back(key);
                        image_cache_bytes += loaded.value().bytes.size();
                        cached = image_cache.emplace(key, loaded.take()).first;
                    }
                }
                if (cached != image_cache.end()) {
                    auto order = std::find(image_order.begin(), image_order.end(), key);
                    if (order != image_order.end())
                        image_order.erase(order);
                    image_order.push_back(key);
                    bytes = &cached->second.bytes;
                    mime = cached->second.mime;
                }
            }
        }
        if (status == "ok" && bytes) {
            if (r.offset > bytes->size())
                reply.error("preview.resource_range");
            else {
                auto size = (std::min)(r.count, bytes->size() - r.offset);

                auto hex = chunk_hex(std::span<const uint8_t>(*bytes).subspan(
                    static_cast<size_t>(r.offset), static_cast<size_t>(size)));
                data.object = {{"token", number(r.token)},
                               {"url", string(r.url)},
                               {"offset", number(r.offset)},
                               {"total", number(bytes->size())},
                               {"mime", string(mime)},
                               {"hex", string(std::move(hex))},
                               {"more", boolean(r.offset + size < bytes->size())}};
            }
        }
    }
}
} // namespace openmailstudio::cli
