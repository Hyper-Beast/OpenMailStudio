#include "../../src/cli/center_filter.h"
#include "../../src/gui/browse_protocol.h"
#include "test_support.h"
namespace wire = openmailstudio::gui::browse;
using openmailstudio::gui::Json;
Json empty_page(uint64_t total = 0) {
    auto data = wire::object();
    data.object = {{"total", wire::number(total)},
                   {"offset", wire::number(0)},
                   {"folder", wire::number(10)},
                   {"associated", wire::boolean(false)},
                   {"items", wire::array()}};
    return data;
}
int main() {
    {
        wire::Request request;
        request.op = "review_page";
        request.id = 12;
        request.generation = 1;
        request.snapshot = std::string(64, 'b');
        request.offset = 36;
        request.count = 12;
        auto decoded = wire::decode_request(wire::encode(wire::request(request)));
        TEST_CHECK(decoded && decoded->offset == 36 && decoded->count == 12);
        auto data = wire::object(), rows = wire::array(), row = wire::object();
        row.object = {{"nid", wire::number(36)}, {"subject", wire::string("Synthetic")},
                      {"reason", wire::string("body")}};
        rows.array.push_back(row);
        data.object = {{"offset", wire::number(36)}, {"total", wire::number(37)}, {"items", rows}};
        auto accepted = [&] {
            wire::Client host;
            TEST_CHECK(host.expect(request));
            auto reply = wire::response(request, 1, request.snapshot, "ok", data);
            return host.consume(wire::encode(reply)).has_value();
        };
        TEST_CHECK(accepted());
        data.object["total"] = wire::number(38);
        TEST_CHECK(!accepted()); // truncated page
        data.object["items"].array.push_back(row);
        TEST_CHECK(!accepted()); // duplicated ID
        data.object["items"].array.back().object["nid"] = wire::number(68);
        TEST_CHECK(accepted());
        auto& last = data.object["items"].array.back().object;
        last["reason"] = wire::string("unknown");
        TEST_CHECK(!accepted());
        last["reason"] = wire::string("unreadable");
        last["body"] = wire::string("unexpected");
        TEST_CHECK(!accepted());
        request.count = 65;
        TEST_CHECK(!wire::decode_request(wire::encode(wire::request(request))));
    }
    {
        wire::Request request;
        request.op = "center";
        request.id = 17;
        request.generation = 1;
        request.snapshot = std::string(64, 'b');
        auto data = wire::object();
        data.object = {{"job", wire::number(3)},
                       {"revision", wire::number(2)},
                       {"state", wire::string("complete")}};
        auto accepted = [&] {
            wire::Client host;
            TEST_CHECK(host.expect(request));
            auto reply = wire::response(request, 1, request.snapshot, "ok", data);
            return host.consume(wire::encode(reply)).has_value();
        };
        request.args = wire::object();
        request.args.object = {{"action", wire::string("save_as")},
                               {"job", wire::number(3)},
                               {"key", wire::number(7)}};
        data.object["action"] = wire::string("save_as");
        data.object["name"] = wire::string("file.bin");
        data.object["key"] = wire::number(7);
        TEST_CHECK(accepted());
        data.object["key"] = wire::number(8);
        TEST_CHECK(!accepted());
        request.args.object = {{"action", wire::string("advance")},
                               {"job", wire::number(3)},
                               {"batch", wire::number(9)}};
        data.object.erase("name");
        data.object.erase("key");
        data.object["action"] = wire::string("advance");
        data.object["batch"] = wire::number(9);
        data.object["finished"] = wire::boolean(true);
        data.object["remaining"] = wire::number(0);
        TEST_CHECK(!accepted());
        for (auto key : {"saved", "duplicates", "unsupported", "readErrors",
                         "writeErrors", "checked", "fallback"})
            data.object[key] = wire::number(0);
        data.object["capacity"] = wire::boolean(false);
        data.object["csvSaved"] = wire::boolean(false);
        TEST_CHECK(accepted());
        data.object.erase("writeErrors");
        TEST_CHECK(!accepted());
    }
    {
        wire::Request r;
        r.op = "center";
        r.id = 42;
        r.generation = 1;
        r.snapshot = std::string(64, 'a');
        r.args = wire::object();
        r.args.object = {{"action", wire::string("page")},
                         {"job", wire::number(4)},
                         {"revision", wire::number(7)}};
        auto data = wire::object();
        data.object = {{"action", wire::string("page")},
                       {"job", wire::number(4)},
                       {"state", wire::string("complete")},
                       {"revision", wire::number(8)},
                       {"rows", wire::array()}};
        wire::Client host;
        TEST_CHECK(host.expect(r));
        TEST_CHECK(!host.consume(wire::encode(wire::response(r, 1, r.snapshot, "ok", data))));
    }
    {
        using openmailstudio::cli::CenterFilter;
        auto match = [](std::string pattern, std::string name) {
            CenterFilter f;
            auto args = wire::object();
            args.object["name"] = wire::string(pattern);
            return f.configure(args) && f.matches(name);
        };
        TEST_CHECK(match("合同*", "合同.pdf") && !match("合同*", "旧合同.pdf"));
        TEST_CHECK(match("合同", "旧合同.pdf") && match("*合同", "采购合同.pdf"));
        TEST_CHECK(match("合同*采购*", "合同12采购34.pdf") && !match("合同*采购*", "采购合同.pdf"));
        TEST_CHECK(match("发票2026??", "发票2026😀1.pdf") && !match("发票2026??", "发票20261.pdf"));
        TEST_CHECK(match("合同*;报价*", "报价方案.pptx") && match("*.pdf", "A.PDF"));
        TEST_CHECK(!match("*.pdf", "A.xlsx") && !match("?", "é.txt"));
        TEST_CHECK(match("??", "é.txt") && match("?", "😀"));
        TEST_CHECK(!match(std::string(1025, '*'), "a"));
        TEST_CHECK(match("合同*", "合同-采购123.PDF") && match("合同", "合同2026.xls"));
        TEST_CHECK(!match("合同", "报价.pdf") && !match("*合同", "合同账单.pdf"));
        TEST_CHECK(match("发票2026??", "发票202601.pdf") &&
                   !match("发票2026??", "发票2026011.pdf"));
        TEST_CHECK(match("合同*;报价*", "合同报价.rtf"));
        TEST_CHECK(match("合同 采购 *.pdf", "采购-合同.PDF") &&
                   !match("合同 采购 *.pdf", "合同-采购.xls"));
        TEST_CHECK(match("*.png -image*", "photo.png") && !match("*.png -image*", "Image001.png"));
        TEST_CHECK(match("发票 !作废", "发票2026") && !match("发票 -作废", "作废发票.pdf"));
        TEST_CHECK(match("合同＊ ；； 报价＊ | 发票？？;", "发票汉字.txt"));
        TEST_CHECK(!match("合同* ;;报价*;", "Report.pdf") && !match(" ;|; ", "x"));
        TEST_CHECK(match("\"Project Alpha\" -draft", "Q3 Project Alpha.xlsx") &&
                   !match("\"Project Alpha\"", "Alpha Project.txt"));
        TEST_CHECK(!match("\"Project", "Project") && match("\"-draft\"", "x-draft"));
        TEST_CHECK(match("INV-####-####", "inv-2026-0001.pdf") &&
                   !match("INV-####-####", "INV-2026-0a01.pdf"));
        TEST_CHECK(match("#+", "0012345.pdf") && !match("#+", "123A.pdf") &&
                   !match("#+", "A123.txt"));
        TEST_CHECK(match("a#+#b*", "A12b.zip") && !match("a#+#b*", "a1b"));
        TEST_CHECK(match("\"#\"", "file#1.pdf") && !match("#", "#.pdf"));
        TEST_CHECK(match("2026.05*", "2026.05.pdf") && match("pdf", "xx.PDF"));
        TEST_CHECK(match("***2026***采购***", "a2026b采购.txt"));
        TEST_CHECK(match("报价(1)[最终]+$*", "报价(1)[最终]+$A.xlsx"));
        TEST_CHECK(!match("INV-????-????", "报价单_INV-2026-0001.pdf"));
        TEST_CHECK(match("*INV-????-????*", "报价单_INV-2026-0001.pdf"));
        TEST_CHECK(match("résumé*.pdf", "RÉSUMÉ-1.PDF"));
        TEST_CHECK(match("＃＋.pdf", "007.PDF") && !match("#+.pdf", "0a.PDF"));
        TEST_CHECK(match("@+", "Report.PDF") && match("@+.pdf", "ABC.pdf"));
        TEST_CHECK(!match("@+", "abc1.pdf") && !match("@+", "a-b") && !match("@+", "文档.pdf"));
        TEST_CHECK(match("user@example", "User@example.com.txt") &&
                   match("＠＋-#+", "INV-012.xlsx"));
        TEST_CHECK(match("a | b -c", "ac") && !match("a | b -c", "bc"));
        TEST_CHECK(match("\"a;b\"", "a;b.txt") && !match("\"a;b\"", "a.txt"));
        TEST_CHECK(!match("\"\"", "any.txt"));
        TEST_CHECK(!match(std::string(256, '?') + "?", std::string(257, 'a')));
        TEST_CHECK(match(std::string(256, '?'), std::string(256, 'a')));
        TEST_CHECK(CenterFilter::group("rtf") == "word" && CenterFilter::group("pptx") == "ppt");
        TEST_CHECK(CenterFilter::extension("readme").empty() && CenterFilter::group("") == "other");
        openmailstudio::msg::CenterEntry file;
        file.folder = 3;
        file.file.name = "合同账单.xlsx";
        std::map<uint32_t, uint32_t> parents = {{3, 2}, {2, 1}};
        std::map<std::string, size_t> counts;
        CenterFilter filter;
        auto filter_args = wire::object();
        filter_args.object["name"] = wire::string("合同*");
        TEST_CHECK(filter.configure(filter_args));
        filter.types = {"pdf"};
        TEST_CHECK(!filter.accepts(file, parents, counts));
        filter.types.insert("excel");
        TEST_CHECK(filter.accepts(file, parents, counts));
        file.file.name = "合同附件.docx";
        TEST_CHECK(!filter.accepts(file, parents, counts));
        filter.types.clear();
        filter.folder = 1;
        TEST_CHECK(!filter.accepts(file, parents, counts));
        filter.subfolders = true;
        TEST_CHECK(filter.accepts(file, parents, counts));
        filter.has_high = true;
        TEST_CHECK(!filter.accepts(file, parents, counts));
        file.file.size_known = true;
        TEST_CHECK(filter.accepts(file, parents, counts));
        file.file.hidden = true;
        TEST_CHECK(!filter.accepts(file, parents, counts));
        file.file.hidden = false;
        file.file.possible_inline = true;
        TEST_CHECK(!filter.accepts(file, parents, counts));
    }
    {
        wire::SourceRouter registry;
        auto a = registry.open(1, "a"), b = registry.open(1, "b");
        auto mail = registry.start(a, wire::QueryKind::mail, 1);
        auto files = registry.start(b, wire::QueryKind::attachments, 1);
        TEST_CHECK(mail && files && mail != files);
        TEST_CHECK(registry.matches(b, wire::QueryKind::attachments, files));
        TEST_CHECK(!registry.matches(a, wire::QueryKind::attachments, files));
        registry.cancel(a, mail);
        registry.cancel(a, mail);
        TEST_CHECK(!registry.matches(a, wire::QueryKind::mail, mail));
        auto next = registry.reopen(a, 1, "a");
        TEST_CHECK(!registry.live(a) && registry.live(next) && registry.live(b));
        registry.close(a);
        TEST_CHECK(registry.live(next));
    }
    // The old host rejected a successfully prepared mailbox above 2 GiB; that
    // limit still applies to an individual exported message on the same channel.
    {
        wire::Request req;
        req.op = "export_prepare";
        req.id = 3;
        req.generation = 1;
        req.snapshot = std::string(64, 'b');
        req.format = "pst";
        req.path = "recovered.pst";
        auto data = wire::object();
        data.object = {{"bytes", wire::number(50ull << 30)},
                       {"format", wire::string("pst")},
                       {"token", wire::number(3)}};
        wire::Client host;
        TEST_CHECK(host.expect(req));
        TEST_CHECK(host.consume(wire::encode(wire::response(req, 1, req.snapshot, "ok", data))));
        data.object["format"] = wire::string("eml");
        TEST_CHECK(!wire::valid_response(wire::response(req, 1, req.snapshot, "ok", data)));
        data.object["format"] = wire::string("pst");
        data.object["bytes"] = wire::number((100ull << 30) + 1);
        TEST_CHECK(!wire::valid_response(wire::response(req, 1, req.snapshot, "ok", data)));
    }
    wire::Request config;
    config.id = 1;
    config.op = "configure";
    config.decode_threads = 4;
    TEST_CHECK(wire::decode_request(wire::encode(wire::request(config)))->decode_threads == 4);
    config.decode_threads = 9;
    TEST_CHECK(!wire::decode_request(wire::encode(wire::request(config))));
    wire::Request r;
    r.id = 1;
    r.op = "page";
    r.generation = 2;
    r.snapshot = std::string(64, 'a');
    r.nid = 10;
    auto encoded = wire::encode(wire::request(r));
    TEST_CHECK(wire::decode_request(encoded).has_value());
    TEST_CHECK(!wire::decode_request(encoded.substr(0, encoded.size() - 1)));
    auto bad = wire::request(r);
    bad.object["unexpected"] = wire::number(1);
    TEST_CHECK(!wire::decode_request(wire::encode(bad)));
    bad = wire::request(r);
    bad.object["count"] = wire::number(65);
    TEST_CHECK(!wire::decode_request(wire::encode(bad)));
    bad = wire::request(r);
    bad.object["nid"] = wire::number(1ull << 40);
    TEST_CHECK(!wire::decode_request(wire::encode(bad)));
    TEST_CHECK(!wire::decode_request(std::string(wire::kCommandBytes + 1, ' ')));
    auto reply = wire::response(r, 2, r.snapshot, "ok", empty_page());
    wire::Client client;
    TEST_CHECK(client.expect(r));
    TEST_CHECK(client.consume(wire::encode(reply)));
    TEST_CHECK(client.pending() == 0);
    TEST_CHECK(!client.consume(wire::encode(reply)) && client.broken); // duplicate terminal
    client = {};
    TEST_CHECK(client.expect(r));
    reply.object["generation"] = wire::number(1);
    TEST_CHECK(!client.consume(wire::encode(reply)) && client.broken);
    client = {};
    TEST_CHECK(client.expect(r));
    reply = wire::response(r, 2, r.snapshot, "ok", empty_page(2));
    TEST_CHECK(!client.consume(wire::encode(reply)) && client.broken); // truncated rows
    client = {};
    TEST_CHECK(client.expect(r));
    reply = wire::response(r, 2, r.snapshot, "ok", empty_page());
    reply.object["data"].object["folder"] = wire::number(11);
    TEST_CHECK(!client.consume(wire::encode(reply)) && client.broken);
    client = {};
    for (uint64_t id = 1; id <= 8; ++id) {
        r.id = id;
        TEST_CHECK(client.expect(r));
    }
    r.id = 9;
    TEST_CHECK(!client.expect(r));
    // Delayed replies may arrive in any order; correlation preserves each request's identity.
    r.id = 8;
    reply = wire::response(r, 2, r.snapshot, "ok", empty_page());
    TEST_CHECK(client.consume(wire::encode(reply)));
    r.id = 1;
    reply = wire::response(r, 2, r.snapshot, "ok", empty_page());
    TEST_CHECK(client.consume(wire::encode(reply)));
    client = {};
    r.id = 1;
    TEST_CHECK(client.expect(r));
    reply = wire::response(r, 2, r.snapshot, "ok", empty_page());
    reply.object["done"] = wire::boolean(false);
    TEST_CHECK(!client.consume(wire::encode(reply)));
    wire::Request open;
    open.id = 1;
    open.op = "open";
    open.path = "sample.ost";
    auto reading = wire::object();
    reading.object = {
        {"phase", wire::string("read")}, {"bytes", wire::number(7)}, {"total", wire::number(10)}};
    auto tick = wire::response(open, 1, "", "progress", reading);
    client = {};
    TEST_CHECK(client.expect(open));
    TEST_CHECK(!client.consume(wire::encode(tick))); // no intermediate replies without opt-in
    open.progress = true;
    client = {};
    TEST_CHECK(client.expect(open));
    TEST_CHECK(client.consume(wire::encode(tick)) && client.pending() == 1);
    tick.object["data"].object["bytes"] = wire::number(11);
    TEST_CHECK(!wire::valid_response(tick));
    auto opened = wire::object();
    opened.object["folders"] = wire::number(2);
    TEST_CHECK(
        client.consume(wire::encode(wire::response(open, 1, std::string(64, 'a'), "ok", opened))));
    TEST_CHECK(client.pending() == 0);
    {
        auto scan = open;
        scan.recover = true;
        scan.recovery_mode = "deep";
        auto result = opened;
        result.object["source_kind"] = wire::string("pst");
        auto accepted = [&] {
            wire::Client host;
            TEST_CHECK(host.expect(scan));
            return host.consume(wire::encode(wire::response(
                scan, 1, std::string(64, 'a'), "ok", result))).has_value();
        };
        TEST_CHECK(!accepted()); // Ordinary open cannot complete a recovery request.
        auto& stats = result.object["recovery"] = wire::object();
        stats.object = {{"confirmed", wire::number(1)}, {"unreadable", wire::number(0)},
                        {"mode", wire::string("deep")}, {"partial", wire::number(0)}};
        TEST_CHECK(accepted());
        stats.object["mode"] = wire::string("deleted");
        TEST_CHECK(!accepted());
        stats.object["mode"] = wire::string("deep");
        stats.object["partial"] = wire::number(1);
        TEST_CHECK(!accepted());
        scan.keep_partial = true;
        TEST_CHECK(accepted());
        stats.object["partial"] = wire::number(2);
        TEST_CHECK(!accepted());
        scan = open;
        TEST_CHECK(!accepted());
    }
    r = {};
    r.id = 20;
    r.generation = 2;
    r.snapshot = std::string(64, 'a');
    r.op = "search";
    r.query = "采购合同";
    TEST_CHECK(wire::decode_request(wire::encode(wire::request(r))).has_value());
    auto filter_only = r;
    filter_only.query.clear();
    TEST_CHECK(!wire::decode_request(wire::encode(wire::request(filter_only))));
    filter_only.criteria.read = false;
    filter_only.criteria.fields[openmailstudio::msg::AttachmentName] = "合同.pdf";
    auto frame = wire::request(filter_only);
    auto decoded = wire::decode_request(wire::encode(frame));
    TEST_CHECK(decoded && decoded->criteria.read == false &&
               decoded->criteria.fields[openmailstudio::msg::AttachmentName] == "合同.pdf");
    frame.object["criteria"].object["read"] = wire::string("false");
    TEST_CHECK(!wire::decode_request(wire::encode(frame)));
    frame = wire::request(filter_only);
    frame.object["criteria"].object["unknown"] = wire::boolean(false);
    TEST_CHECK(!wire::decode_request(wire::encode(frame)));
    auto progress = wire::object();
    {
        wire::Request req = r;
        req.op = "recipients";
        req.nid = 10;
        req.offset = 20;
        req.count = 64;
        auto page = wire::object(), rows = wire::array(), person = wire::object();
        person.object = {{"role", wire::string("cc")},
                         {"name", wire::string("林明")},
                         {"address", wire::string("lin@b.invalid")}};
        rows.array.push_back(person);
        page.object = {{"nid", wire::number(10)},
                       {"offset", wire::number(20)},
                       {"total", wire::number(21)},
                       {"partial", wire::boolean(false)},
                       {"rows", rows}};
        wire::Client inbox;
        TEST_CHECK(inbox.expect(req));
        TEST_CHECK(inbox.consume(wire::encode(wire::response(req, 2, req.snapshot, "ok", page))));
        inbox = {};
        TEST_CHECK(inbox.expect(req));
        page.object["nid"] = wire::number(11);
        TEST_CHECK(!inbox.consume(wire::encode(wire::response(req, 2, req.snapshot, "ok", page))));
    }
    progress.object = {{"token", wire::number(20)},     {"total", wire::number(70)},
                       {"scanned", wire::number(0)},    {"matches", wire::number(0)},
                       {"incomplete", wire::number(0)}, {"finished", wire::boolean(false)}};
    client = {};
    TEST_CHECK(client.expect(r));
    TEST_CHECK(
        client.consume(wire::encode(wire::response(r, 2, r.snapshot, "ok", progress))).has_value());
    client = {};
    TEST_CHECK(client.expect(r));
    progress.object["token"] = wire::number(19);
    TEST_CHECK(!client.consume(wire::encode(wire::response(r, 2, r.snapshot, "ok", progress))));
    progress.object["token"] = wire::number(20);
    progress.object["finished"] = wire::boolean(true);
    TEST_CHECK(!wire::valid_response(wire::response(r, 2, r.snapshot, "ok", progress)));
    r.op = "search_step";
    r.id = 21;
    r.token = 21;
    TEST_CHECK(!wire::decode_request(wire::encode(wire::request(r))));
    r.op = "render_resource";
    r.id = 30;
    r.token = 20;
    r.url = "https://mail.invalid/20/body";
    r.count = 4;
    TEST_CHECK(wire::decode_request(wire::encode(wire::request(r))).has_value());
    auto resource = wire::object();
    resource.object = {{"token", wire::number(20)},         {"url", wire::string(r.url)},
                       {"offset", wire::number(0)},         {"total", wire::number(5)},
                       {"mime", wire::string("text/html")}, {"hex", wire::string("61626364")},
                       {"more", wire::boolean(true)}};
    client = {};
    TEST_CHECK(client.expect(r));
    TEST_CHECK(client.consume(wire::encode(wire::response(r, 2, r.snapshot, "ok", resource))));
    client = {};
    TEST_CHECK(client.expect(r));
    resource.object["token"] = wire::number(19);
    TEST_CHECK(!client.consume(wire::encode(wire::response(r, 2, r.snapshot, "ok", resource))));
    resource.object["token"] = wire::number(20);
    resource.object["more"] = wire::boolean(false);
    TEST_CHECK(!wire::valid_response(wire::response(r, 2, r.snapshot, "ok", resource)));
    resource.object["more"] = wire::boolean(true);
    resource.object["hex"] = wire::string("61");
    client = {};
    TEST_CHECK(client.expect(r));
    TEST_CHECK(!client.consume(wire::encode(wire::response(r, 2, r.snapshot, "ok", resource))));
    r.count = wire::kRenderChunk + 1;
    TEST_CHECK(!wire::decode_request(wire::encode(wire::request(r))));
    r.count = wire::kRenderChunk;
    resource.object["total"] = wire::number(r.count + 1);
    resource.object["hex"] = wire::string(std::string(2 * r.count, 'a'));
    client = {};
    TEST_CHECK(client.expect(r));
    TEST_CHECK(client.consume(wire::encode(wire::response(r, 2, r.snapshot, "ok", resource))));
    resource.object["hex"] = wire::string(std::string(2 * r.count + 2, 'a'));
    TEST_CHECK(!wire::valid_response(wire::response(r, 2, r.snapshot, "ok", resource)));
    r.token = r.id;
    TEST_CHECK(!wire::decode_request(wire::encode(wire::request(r))));
    r.token = 20;
    resource.object["hex"] = wire::string(std::string(2 * r.count, 'a'));
    resource.object["total"] = wire::number(16 * 1024 * 1024);
    resource.object["mime"] = wire::string("image/png");
    client = {};
    TEST_CHECK(client.expect(r));
    TEST_CHECK(client.consume(wire::encode(wire::response(r, 2, r.snapshot, "ok", resource))));
    resource.object["total"] = wire::number(16 * 1024 * 1024 + 1);
    TEST_CHECK(!wire::valid_response(wire::response(r, 2, r.snapshot, "ok", resource)));
    {
        wire::Request req;
        req.id = 1;
        req.op = "hello";
        auto data = wire::object();
        data.object = {{"version", wire::number(1)},
                       {"page_size", wire::number(64)},
                       {"body_bytes", wire::number(96 * 1024)},
                       {"resource_bytes", wire::number(4096)},
                       {"readonly", wire::boolean(true)}};
        TEST_CHECK(wire::valid_response(wire::response(req, 0, "", "ok", data)));
        data.object["export_eml"] = wire::string("true");
        TEST_CHECK(!wire::valid_response(wire::response(req, 0, "", "ok", data)));
        data.object["export_eml"] = wire::boolean(true);
        data.object["export_msg"] = wire::boolean(false);
        TEST_CHECK(wire::valid_response(wire::response(req, 0, "", "ok", data)));
        req.op = "export_prepare";
        req.generation = 2;
        req.snapshot = std::string(64, 'a');
        req.nid = 10;
        req.path = "synthetic.eml";
        req.format = "eml";
        data.object = {{"token", wire::number(1)},
                       {"bytes", wire::number(200)},
                       {"format", wire::string("eml")}};
        client = {};
        TEST_CHECK(client.expect(req));
        TEST_CHECK(client.consume(wire::encode(wire::response(req, 2, req.snapshot, "ok", data))));
        for (auto bytes : {0ull, 2ull * 1024 * 1024 * 1024 + 1}) {
            data.object["bytes"] = wire::number(bytes);
            TEST_CHECK(!wire::valid_response(wire::response(req, 2, req.snapshot, "ok", data)));
        }
        data.object["bytes"] = wire::number(200);
        req.format = "msg";
        client = {};
        TEST_CHECK(client.expect(req));
        TEST_CHECK(!client.consume(wire::encode(wire::response(req, 2, req.snapshot, "ok", data))));
    }
    return openmailstudio::test::finish("browse_protocol_test");
}
