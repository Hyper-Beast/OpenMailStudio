#include <filesystem>
#include <string>

#include "openmailstudio/msg/browse.h"

#include "../browse_fixture.h"
#include "test_support.h"
namespace msg = openmailstudio::msg;
namespace fixture = browse_fixture;
int main() {
    const std::string embedded =
        "<img src='data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///ywAAAAAAQABAAACAUwAOw=='>"
        "<img src='cid:logo'>";
    auto local = msg::prepare_preview_html(embedded, 88);
    TEST_CHECK(local.ok() && local.value().html ==
        "<img src='https://mail.invalid/88/image/0'><img src='https://mail.invalid/88/image/1'>");
    TEST_CHECK(local.ok() && local.value().images.size() == 1 &&
               local.value().images.contains("https://mail.invalid/88/image/1") &&
               local.value().embedded.size() == 1 &&
               local.value().embedded.begin()->second.mime == "image/gif");
    const std::string blocked =
        "<img src='data:image/svg+xml;base64,PHN2Zy8+'>"
        "<img src='data:image/png;base64,R0lGODlh'>"
        "<img src='data:image/gif;base64,R0lGODlh@@'>"
        "<img src='data:text/html;base64,R0lGODlh'>";
    auto denied = msg::prepare_preview_html(blocked, 89);
    TEST_CHECK(denied.ok() && denied.value().html == blocked && denied.value().embedded.empty());
    auto literalLess = msg::prepare_preview_html("1 < 2", 1);
    TEST_CHECK(literalLess.ok() && literalLess.value().html == "1 < 2");
    auto afterLess = msg::prepare_preview_html(
        "< <img src='cid:logo'> < <img src='https://example.invalid/logo'>", 1);
    TEST_CHECK(afterLess.ok() && afterLess.value().images.size() == 1 &&
               afterLess.value().external_images);
    bool simplified = false;
    const std::string literal = "<img src='cid:x'>&";
    auto markup = msg::reader_markup({"plain", {literal.begin(), literal.end()}}, simplified);
    TEST_CHECK(markup.ok() && markup.value().find("&lt;img src='cid:x'&gt;&amp;")!=std::string::npos);
    // Font changes and a nested type reset belong to individual runs, including Asian
    // text and font-table names in the declared legacy charset.
    auto fonts=msg::rtf_font_html(
        R"({\rtf1\ansi\ansicpg1252\deff0{\fonttbl{\f0\fnil Arial;}{\f1\fcharset134 \'cb\'ce\'cc\'e5;}})"
        R"(\fs21 Original {\f1\fs28\b\i \'b2\'c9\'b9\'ba}{\plain <body>&} End})");
    TEST_CHECK(fonts.ok());
    if (fonts.ok()) {
        const auto& html=fonts.value();
        TEST_CHECK(html.find("font-family:'Arial';font-size:10.5pt;\">Original ")!=html.npos);
        TEST_CHECK(html.find("font-family:'宋体';font-size:14pt;font-weight:bold;font-style:italic;\">采购")!=html.npos);
        TEST_CHECK(html.find("font-family:'Arial';\">&lt;body&gt;&amp;")!=html.npos);
        TEST_CHECK(html.find("font-family:'Arial';font-size:10.5pt;\"> End")!=html.npos);
    }
    TEST_CHECK(!msg::rtf_font_html(R"({\rtf1 visible{\v hidden}})").ok());
    auto damagedName = msg::rtf_font_html(
        R"({\rtf1\ansi\deff0{\fonttbl{\f0\fcharset134 \'cb\'ce\'cc\e5;}}\f0 \'b2\'c9\'b9\'ba})");
    TEST_CHECK(damagedName.ok() && damagedName.value().find("采购") != std::string::npos &&
               damagedName.value().find("font-family") == std::string::npos);
    TEST_CHECK(!msg::rtf_font_html(R"({\rtf1\ansi{\fonttbl{\f0\fcharset134 Test;}}\f0 \'cc})").ok());
    TEST_CHECK(!msg::rtf_font_html(R"({\rtf1\ansi{\fonttbl{\f0\fcharset2 Symbol;}}\f0 x})").ok());
    TEST_CHECK(!msg::rtf_font_html(R"({\rtf1\ansi\unknowntextcontrol Hello})").ok());
    auto skipped=msg::rtf_font_html(R"({\rtf1 visible{\*\generator meta}{\pict private}{\object hidden}})");
    TEST_CHECK(skipped.ok() && skipped.value().find("visible")!=std::string::npos &&
               skipped.value().find("private")==std::string::npos && skipped.value().find("hidden")==std::string::npos);
    TEST_CHECK(msg::content_id("<x@y>").ok() && msg::content_id("<x@y>").value() == "x@y");
    TEST_CHECK(msg::content_id("CID:x%2Fy%40z", true).value() == "x/y@z");
    for (const auto& cid : {"cid:", "cid:x%", "cid:x%0a", "cid:x?y", "file:x", "cid:<x>"})
        TEST_CHECK(!msg::content_id(cid, true).ok());
    TEST_CHECK(msg::content_id("A@b").value() != msg::content_id("a@b").value());
    const std::string untouched =
        "<span>Ÿ</span><span style='font-family:Arial'>Ÿ</span>"
        "<span style='font-family:Wingdings 2'>Ÿ</span>"
        "<span style='font-family:Arial' style='font-family:Wingdings'>Ÿ</span>"
        "<span style='font-family:Wingdings; font-family:Arial'>Ÿ</span>"
        "<span style='font-family:Wingdings'>Ÿard</span>"
        "<!-- <span style='font-family:Wingdings'>Ÿ</span> -->"
        "<textarea><span style='font-family:Wingdings'>Ÿ</span></textarea>";
    auto bullets = msg::prepare_preview_html(
        untouched + "<span style='font-family: Wingdings;'>Ÿ</span>2026"
                    "<img src='cid:local'><span style='FONT-FAMILY:&quot;wingdings&quot;'>"
                    "&#x178;</span>End", 18);
    TEST_CHECK(bullets.ok() && bullets.value().html.starts_with(untouched));
    TEST_CHECK(bullets.ok() && bullets.value().html.find(">•</span>2026") != std::string::npos &&
               bullets.value().html.ends_with(">•</span>End") && bullets.value().images.size() == 1);
    auto rewritten = msg::prepare_preview_html(
        "literal cid:x <img SRC='cid:x&#64;y'><img src=cid:x%40y>"
        "<!--<img src='cid:comment'>--><script>let x=\"<img src='cid:script'>\"</script>"
        "<img src='cid:first' src='cid:ignored'>",
        12);
    TEST_CHECK(rewritten.ok() && rewritten.value().images.size() == 2);
    TEST_CHECK(rewritten.ok() && !rewritten.value().external_images);
    auto logo=msg::prepare_preview_html("<img alt='Company Logo' src=' HTTPS://images.invalid/logo?a=1&b=2'>",12);
    TEST_CHECK(logo.ok() && logo.value().external_images && logo.value().images.empty());
    auto offline=msg::prepare_preview_html("<!-- <img src='https://unused.invalid'> --><a href='https://only-a-link.invalid'>join</a>",12);
    TEST_CHECK(offline.ok() && !offline.value().external_images);
    if (rewritten.ok()) {
        TEST_CHECK(rewritten.value().images.at("https://mail.invalid/12/image/0") == "x@y");
        TEST_CHECK(rewritten.value().images.at("https://mail.invalid/12/image/1") == "first");
        TEST_CHECK(rewritten.value().html.find("literal cid:x") == 0 &&
                   rewritten.value().html.find("cid:comment") != std::string::npos &&
                   rewritten.value().html.find("cid:script") != std::string::npos);
    }
    TEST_CHECK(!msg::prepare_preview_html("<img src='cid:x", 1).ok());
    TEST_CHECK(!msg::prepare_preview_html("x", 0).ok());
    std::string passthrough="<a href='https://one.invalid'>https://two.invalid</a>"
        "<!-- https://comment.invalid --><style>/* https://style.invalid */</style>"
        "<img alt='https://attr.invalid'><textarea>https://literal.invalid</textarea>";
    std::string url="https://example.invalid/a(b)?x=%2B&amp;y=2";
    auto links=msg::prepare_preview_html(passthrough+" ("+url+").",9,{},true);
    TEST_CHECK(links.ok() && links.value().html==passthrough+" (<a href=\""+url+"\">"+url+"</a>).");
    auto canceled_html = msg::prepare_preview_html("<p>mail</p>", 10, [] { return true; });
    TEST_CHECK(!canceled_html.ok() && canceled_html.error().field == "browse.canceled");
    size_t checks = 0;
    auto canceled_rewrite = msg::prepare_preview_html(
        std::string(20000, 'x') + "<img src='cid:late'>", 11, [&] { return ++checks >= 3; });
    TEST_CHECK(!canceled_rewrite.ok() && canceled_rewrite.error().field == "browse.canceled");
    auto boolean_src = msg::prepare_preview_html("<img src src='cid:ignored'>", 13);
    TEST_CHECK(boolean_src.ok() && boolean_src.value().images.empty() &&
               boolean_src.value().html == "<img src src='cid:ignored'>");
    auto raw_boundary = msg::prepare_preview_html(
        "<script></scriptx><img src='cid:raw'></script><img src='cid:visible'>", 14);
    TEST_CHECK(raw_boundary.ok() && raw_boundary.value().images.size() == 1 &&
               raw_boundary.value().images.at("https://mail.invalid/14/image/0") == "visible" &&
               raw_boundary.value().html.find("<img src='cid:raw'>") != std::string::npos);
    for (const std::string tag : {"xmp", "iframe", "noembed", "noframes"}) {
        const auto html =
            "<" + tag + "><img src='cid:literal'></" + tag + "><img src='cid:visible'>";
        auto raw = msg::prepare_preview_html(html, 15);
        TEST_CHECK(raw.ok() && raw.value().images.size() == 1 &&
                   raw.value().images.at("https://mail.invalid/15/image/0") == "visible" &&
                   raw.value().html.find("<img src='cid:literal'>") != std::string::npos);
    }
    const std::string plaintext =
        "<plaintext><img src='cid:literal'></plaintext><img src='cid:also-literal'>";
    auto plain_tail = msg::prepare_preview_html(plaintext, 16);
    TEST_CHECK(plain_tail.ok() && plain_tail.value().images.empty() &&
               plain_tail.value().html == plaintext);
    auto custom =
        msg::prepare_preview_html("<img-custom src='cid:literal'><img2 src='cid:also-literal'>"
                                  "<script-widget><img src='cid:visible'></script-widget>",
                                  17);
    TEST_CHECK(custom.ok() && custom.value().images.size() == 1 &&
               custom.value().images.at("https://mail.invalid/17/image/0") == "visible" &&
               custom.value().html.find("<img-custom src='cid:literal'>") == 0 &&
               custom.value().html.find("<img2 src='cid:also-literal'>") != std::string::npos);
    auto path = std::filesystem::path(OPENMAILSTUDIO_FIXTURE_DIR) / "preview-document.ost";
    TEST_CHECK(fixture::write(path, false, true));
    auto opened = msg::BrowseSession::open(path.wstring());
    TEST_CHECK(opened.ok());
    if (!opened.ok())
        return 1;
    auto session = opened.take();
    auto doc = session->document(fixture::message(26));
    TEST_CHECK(doc.ok() && doc.value().kind == "html");
    if (doc.ok()) {
        std::string html(doc.value().bytes.begin(), doc.value().bytes.end());
        TEST_CHECK(html.find("<table>") != std::string::npos &&
                   html.find("采购合同") != std::string::npos &&
                   html.find("cid:shared%40example.invalid") != std::string::npos);
    }
    auto refs = session->inline_images(fixture::message(26));
    TEST_CHECK(refs.ok() && refs.value().size() == 1 && refs.value()[0].state == "ok" &&
               refs.value()[0].cid == "shared@example.invalid");
    TEST_CHECK(session->metrics().attachment_payload_reads == 0);
    auto image = session->inline_image(fixture::message(26), "shared@example.invalid");
    auto other = session->inline_image(fixture::message(27), "shared@example.invalid");
    TEST_CHECK(image.ok() && other.ok() && image.value().mime == "image/bmp");
    if (image.ok() && other.ok()) {
        TEST_CHECK(image.value().bytes[18] == 1 && other.value().bytes[18] == 2);
        TEST_CHECK(image.value().bytes != other.value().bytes);
    }
    auto payload_reads = session->metrics().attachment_payload_reads;
    TEST_CHECK(!session->inline_image(fixture::message(0), "shared@example.invalid").ok());
    TEST_CHECK(!session->inline_image(fixture::message(26), "SHARED@example.invalid").ok());
    TEST_CHECK(!session->inline_image(fixture::message(28), "shared@example.invalid").ok());
    TEST_CHECK(!session->inline_image(fixture::message(29), "shared@example.invalid").ok());
    TEST_CHECK(!session->inline_image(fixture::message(32), "bad\ncid").ok());
    TEST_CHECK(session->metrics().attachment_payload_reads == payload_reads);
    // Unknown metadata must not let a readable attachment win an unproved unique CID.
    for (unsigned i : {33u, 34u}) {
        auto unresolved = session->inline_image(fixture::message(i), "shared@example.invalid");
        TEST_CHECK(!unresolved.ok());
    }
    TEST_CHECK(session->metrics().attachment_payload_reads == payload_reads);
    auto duplicate = session->inline_images(fixture::message(28));
    TEST_CHECK(duplicate.ok() && duplicate.value().size() == 2 &&
               duplicate.value()[0].state == "ambiguous" &&
               duplicate.value()[1].state == "ambiguous");
    auto larger_image = session->inline_image(fixture::message(30), "shared@example.invalid");
    TEST_CHECK(larger_image.ok() && larger_image.value().bytes.size() == 2 * 1024 * 1024 + 1);
    TEST_CHECK(!session->inline_image(fixture::message(31), "shared@example.invalid").ok());
    TEST_CHECK(!session->inline_image(fixture::message(26), "shared@example.invalid", 16).ok());
    TEST_CHECK(!session
                    ->inline_image(fixture::message(26), "shared@example.invalid",
                                   msg::kInlineImageBytes + 1)
                    .ok());
    TEST_CHECK(!session->document(fixture::message(26), 16).ok());
    TEST_CHECK(!session->document(fixture::message(0)).ok()); // plain alternative is not HTML
    auto lzfu_text = session->body(fixture::message(35));
    TEST_CHECK(lzfu_text.ok() && lzfu_text.value().kind == "rtf" && lzfu_text.value().complete &&
               lzfu_text.value().text == "采购 LzfuOnlyNeedle");
    auto unsupported_rtf = session->body(fixture::message(36));
    TEST_CHECK(!unsupported_rtf.ok() &&
               unsupported_rtf.error().kind == openmailstudio::util::ErrorKind::kUnsupported);
    auto preserved_rtf = session->document(fixture::message(36));
    TEST_CHECK(preserved_rtf.ok() && preserved_rtf.value().kind == "rtf");
    if (preserved_rtf.ok()) {
        std::string original(preserved_rtf.value().bytes.begin(),
                             preserved_rtf.value().bytes.end());
        TEST_CHECK(original == "{\\rtf1\\ansi visible{\\v UnsupportedHiddenNeedle}}");
    }
    auto rtf = session->document(fixture::message(11));
    TEST_CHECK(rtf.ok() && rtf.value().kind == "rtf" && rtf.value().bytes[0] == '{');
    auto encoded = session->document(fixture::message(12));
    TEST_CHECK(encoded.ok() && encoded.value().kind == "html");
    if (encoded.ok()) {
        std::string html(encoded.value().bytes.begin(), encoded.value().bytes.end());
        TEST_CHECK(html == "<p>采<b>购</b></p>");
    }
    TEST_CHECK(!session->document(fixture::message(26), msg::kBodyInputBytes + 1).ok());
    TEST_CHECK(
        !session->document(fixture::message(26), msg::kBodyInputBytes, [] { return true; }).ok());
    TEST_CHECK(!session
                    ->inline_image(fixture::message(26), "shared@example.invalid",
                                   msg::kInlineImageBytes, [] { return true; })
                    .ok());
    TEST_CHECK(session->metrics().index_builds == 1);
    session.reset();
    std::filesystem::remove(path);
    return openmailstudio::test::finish("preview_document_test");
}
