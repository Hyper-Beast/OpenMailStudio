#include "workspace_session.h"

namespace openmailstudio::gui::ws {
void Session::pickPdf(uint64_t id) {
    auto job = pdf;
    if (!job || job->id != id || job->chosen)
        return;
    auto status = job->pick(window, choosePdfFile);
    if (pdf != job)
        return;
    if (status != "ok")
        pdf.reset();
    reply(id, status);
}
void Session::copyPdf(uint64_t id) {
    if (!pdf || !id || pdf->printing != id || !pdf->stream)
        return;
    advancePdf(pdf->step());
}
void Session::advancePdf(const char* result) {
    const auto id = pdf->printing;
    if (!result && pdf->stream) {
        if (PostMessageW(window, pdf_copy_step, id, 0))
            return;
        result = "pdf.write";
    }
    if (!result) {
        if (auto file = pdf->attachments.next()) {
            wire::Request r;
            r.op = "attachment_chunk";
            r.generation = generation;
            r.snapshot = snapshot;
            r.nid = file->message;
            r.attachment = file->child;
            r.offset = pdf->attachments.offset();
            pdf->attachmentRequest = submit(r);
            if (pdf->attachmentRequest)
                return;
            result = "busy";
        } else {
            result = pdf->attachments.finish();
            if (!result)
                result = pdf->publish();
        }
    }
    auto data = wire::object();
    if (std::string_view(result) == "ok")
        data.object["showAttachmentNotice"] =
            wire::boolean(pdf->showNotice && !pdf->attachments.empty());
    pdf->discard();
    pdf->printing = 0;
    reply(id, result, std::move(data));
}
void Session::pdfAttachment(const Json& data, const std::string& status) {
    pdf->attachmentRequest = 0;
    const auto* file = pdf->attachments.next();
    if (status != "ok" || !file || data.uint_at("nid") != file->message ||
        data.uint_at("attachment") != file->child ||
        data.uint_at("offset") != pdf->attachments.offset())
        return advancePdf("pdf.attachment");
    // browse_response validates hex, length, offset, and more before routing this reply.
    auto hex = data.string_at("hex");
    auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (size_t i = 0; i < hex.size() / 2; ++i)
        hex[i] = static_cast<char>(digit(hex[2 * i]) * 16 + digit(hex[2 * i + 1]));
    hex.resize(hex.size() / 2);
    advancePdf(pdf->attachments.append(*data.uint_at("total"), hex));
}
bool Session::closeRenderToken(uint64_t token) {
    if (mailbox && mailbox->epoch != epoch)
        return false;
    return (mailbox ? mailbox->host : host).close_render(generation, snapshot, token);
}
bool Session::closePdfRender() {
    if (!pdf || !pdf->token)
        return true;
    if (!closeRenderToken(pdf->token))
        return false;
    pdf->token = 0;
    return true;
}
void Session::endPdf() {
    if (!pdf)
        return;
    closePdfRender();
    if (!pdf->chosen)
        reply(pdf->id, "canceled");
    if (pdf->printing)
        reply(pdf->printing, "canceled");
    pdf->discard();
    pdf.reset();
}
void Session::pdfCommand(const Json& j, uint64_t id, const std::string& op, HKEY settings) {
    if (!generation || j.uint_at("session") != epoch || !printPdf)
        return reply(id, "stale_session");
    if (op == "pdf_begin") {
        auto count = j.uint_at("count");
        auto mode = j.string_at("mode");
        if (j.object.size() != 6 || !count || !*count || *count > UINT32_MAX ||
            (boundNid && *count != 1) ||
            (mode != "single" && mode != "separate" && mode != "merged") ||
            ((mode == "single") != (*count == 1)))
            return reply(id, "error");
        if (fileBusy() || opening || picking)
            return reply(id, "busy");
        pdf = std::make_shared<PdfJob>();
        pdf->showNotice = showPdfNotice(settings);
        pdf->id = id;
        pdf->count = *count;
        pdf->separate = mode == "separate";
        pdf->suggested = wide(j.string_at("subject"));
        if (!PostMessageW(window, pdf_dialog, id, 0)) {
            pdf.reset();
            reply(id, "error");
        }
        return;
    }
    if (!pdf || !pdf->chosen || j.uint_at("job") != pdf->id)
        return reply(id, "stale_session");
    if (op == "pdf_end") {
        endPdf();
        return reply(id, "ok");
    }
    if (pdf->printing)
        return reply(id, "busy");
    wire::Request r;
    r.generation = generation;
    r.snapshot = snapshot;
    if (op == "pdf_item") {
        auto nid = j.uint_at("nid");
        if (!nid || !*nid || *nid > UINT32_MAX || (boundNid && *nid != boundNid) ||
            pdf->visited >= pdf->count || pdf->renderRequest)
            return reply(id, "error");
        if (!closePdfRender())
            return reply(id, "busy");
        ++pdf->visited;
        // A previous message can fail during rendering, before pdf_write or discard.
        if (pdf->separate)
            pdf->attachments = {};
        pdf->nid = uint32_t(*nid);
        pdf->itemRequest = id;
        pdf->subject.clear();
        r.op = "item";
        r.nid = *nid;
        r.keep_transfer = true;
        send(id, r);
        return;
    }
    if (!pdf->nid)
        return reply(id, "error");
    if (op == "pdf_recipients") {
        const auto offset = j.uint_at("offset");
        if (!offset || *offset > UINT32_MAX)
            return reply(id, "error");
        r.op = "recipients";
        r.nid = pdf->nid;
        r.offset = *offset;
        r.count = 64;
        send(id, r);
        return;
    }
    if (op == "pdf_render") {
        if (pdf->token || pdf->renderRequest)
            return reply(id, "busy");
        r.op = "render";
        r.nid = pdf->nid;
        r.rtf_fonts = true;
        r.allow_plain = true;
        if (send(id, r))
            pdf->renderRequest = id;
        return;
    }
    if (op == "pdf_chunk") {
        auto off = j.uint_at("offset");
        r.url = j.string_at("url");
        if (!pdf->token || !off || *off > 16u * 1024 * 1024 ||
            !r.url.starts_with("https://mail.invalid/" + std::to_string(pdf->token) + "/"))
            return reply(id, "error");
        r.op = "render_resource";
        r.token = pdf->token;
        r.offset = *off;
        r.count = wire::kRenderChunk;
        pdf->chunkRequest = id;
        send(id, r);
        return;
    }
    if (op == "pdf_render_close")
        return reply(id, closePdfRender() ? "ok" : "busy");
    if (op == "pdf_write" && (pdf->separate || pdf->visited == pdf->count)) {
        pdf->printing = id;
        std::weak_ptr<PdfJob> weak = pdf;
        if (printPdf([this, id, weak](IStream* stream) {
                auto live = weak.lock();
                if (!live || live != pdf || live->printing != id)
                    return;
                const char* err = live->beginCopy(stream);
                if (!err && PostMessageW(window, pdf_copy_step, id, 0))
                    return;
                live->discard();
                live->printing = 0;
                reply(id, err ? err : "pdf.write");
            }))
            return;
        pdf->printing = 0;
        return reply(id, "pdf.print");
    }
    reply(id, "error");
}
} // namespace openmailstudio::gui::ws
