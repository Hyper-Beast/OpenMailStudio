#include <string>
#include <vector>

#include "openmailstudio/msg/body_text.h"
#include "../../src/msg/rtf_html.h"

#include "test_support.h"
namespace msg = openmailstudio::msg;
using openmailstudio::util::ByteView;
ByteView view(const std::string& value) {
    return ByteView(reinterpret_cast<const uint8_t*>(value.data()), value.size());
}
std::vector<uint8_t> packed(std::string text, bool compressed) {
    std::vector<uint8_t> content;
    if (compressed) {
        size_t i = 0;
        while (text.size() - i >= 8) {
            content.push_back(0);
            for (int n = 0; n < 8; ++n)
                content.push_back(static_cast<uint8_t>(text[i++]));
        }
        unsigned tail = static_cast<unsigned>(text.size() - i);
        content.push_back(static_cast<uint8_t>(1u << tail));
        while (i < text.size())
            content.push_back(static_cast<uint8_t>(text[i++]));
        auto end = static_cast<uint16_t>(((207 + text.size()) % 4096) << 4);
        content.push_back(static_cast<uint8_t>(end >> 8));
        content.push_back(static_cast<uint8_t>(end));
    } else
        content.assign(text.begin(), text.end());
    uint32_t crc = 0;
    if (compressed)
        for (auto c : content) {
            crc ^= c;
            for (int n = 0; n < 8; ++n)
                crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
        }
    std::vector<uint8_t> out;
    for (uint32_t value :
         {static_cast<uint32_t>(content.size() + 12), static_cast<uint32_t>(text.size()),
          compressed ? 0x75465a4cu : 0x414c454du, crc})
        for (int n = 0; n < 4; ++n)
            out.push_back(static_cast<uint8_t>(value >> (8 * n)));
    out.insert(out.end(), content.begin(), content.end());
    return out;
}
std::vector<uint8_t> compressed_tokens(std::vector<uint8_t> content, uint32_t raw_size) {
    uint32_t crc = 0;
    for (auto c : content) {
        crc ^= c;
        for (int n = 0; n < 8; ++n)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    std::vector<uint8_t> out;
    for (uint32_t value : {static_cast<uint32_t>(content.size() + 12), raw_size, 0x75465a4cu, crc})
        for (int n = 0; n < 4; ++n)
            out.push_back(static_cast<uint8_t>(value >> (8 * n)));
    out.insert(out.end(), content.begin(), content.end());
    return out;
}
int main() {
    for (std::string text : {"A<!-->Invoice<!--end-->B", "A<!--->Invoice<!--end-->B"}) {
        auto parsed = msg::extract_body_text(msg::BodyKind::html, view(text), 65001);
        TEST_CHECK(parsed.ok() && parsed.value().complete && parsed.value().text == "AInvoiceB");
    }
    auto notes = packed(R"({\rtf1\ansi One\par\par Two\par\par})", false);
    auto contact = msg::extract_body_text(msg::BodyKind::rtf, {notes.data(), notes.size()}, 1252,
                                          false, {}, false, true);
    TEST_CHECK(contact.ok() && contact.value().text == "One\r\n\r\nTwo\r\n");
    auto escaped_breaks = msg::rtf_plain_alternative(R"({\rtf1\ansi A\'0D\'0AB})", 1252, {});
    TEST_CHECK(escaped_breaks.ok() && escaped_breaks.value() == "A\r\n\r\nB");
    auto fallback_break = msg::rtf_plain_alternative(R"({\rtf1\ansi\uc1\u65\'0D B})", 1252, {});
    TEST_CHECK(fallback_break.ok() && fallback_break.value() == "A B");
    auto html = msg::extract_body_text(
        msg::BodyKind::html,
        view(std::string("<html><head><style>采购 secret</style></head><body>采<b>购</b>合同 &amp; "
                         "&#x4E2D;&#25991;<script>not visible</script><p>签名</p></body></html>")));
    TEST_CHECK(html.ok() && !html.value().complete); // stylesheet semantics are incomplete
    TEST_CHECK(html.value().text.find("采购合同 & 中文") != std::string::npos);
    TEST_CHECK(html.value().text.find("secret") == std::string::npos &&
               html.value().text.find("not visible") == std::string::npos);
    auto hidden = msg::extract_body_text(
        msg::BodyKind::html,
        view(std::string("<div hidden>secret<div>nested</div>still hidden</div>"
                         "<img hidden src='https://example.invalid/x'><span>采购</span>"
                         "<div style='display: none'>private</div><b>合同</b>"
                         "<script>const x = '</head>'; if (x < 3) x++;</script>正文")));
    TEST_CHECK(hidden.ok() && !hidden.value().complete);
    TEST_CHECK(hidden.value().text == "采购合同正文");
    auto project=[](const std::string& s){return msg::extract_body_text(msg::BodyKind::html,view(s));};
    auto searchable=[](const std::string& s){return msg::extract_body_text(msg::BodyKind::html,view(s),0,false,{},true);};
    auto layers=searchable("<head><title>metaToken</title></head>A"
        "<!--[IF mso]><div>条<b>件</b>&amp;证据<script>badScript</script></div><![endif]-->"
        "<!--[if !mso]><!--><i hidden>hideTwo</i><!--<![endif]-->B"
        "<!-- commentToken --><noscript>C</noscript><div style='display:none'>D</div>"
        "<style>.CSSCode{}</style><img alt='attrToken'>");
    TEST_CHECK(layers.ok());
    if(layers.ok()) {
        auto& extra=layers.value().possible;
        for(auto word:{"条件&证据","hideTwo","C","D"}) TEST_CHECK(extra.find(word)!=extra.npos);
        for(auto word:{"metaToken","badScript","commentToken","CSSCode","attrToken","hideTwoB"})
            TEST_CHECK(extra.find(word)==extra.npos && layers.value().text.find(word)==extra.npos);
    }
    auto inline_layers=searchable("A<span hidden>secret</span>B<em style='visibility:hidden'>uncertain</em>C");
    TEST_CHECK(inline_layers.ok() && inline_layers.value().text=="ABC" &&
               inline_layers.value().possible.find("secret")!=std::string::npos &&
               inline_layers.value().possible.find("Asecret")==std::string::npos);
    auto crossing=searchable("foo<i hidden>noise</i><b style='text-transform:uppercase'>bar</b>");
    TEST_CHECK(crossing.ok() && crossing.value().possible.find("foobar")!=std::string::npos);
    auto cascade=searchable("<style>.irrelevant{display:none}.pretty{color:blue}</style>"
        "ordinary<b class='pretty'>word</b><span class='irrelevant'>cssHidden</span>");
    TEST_CHECK(cascade.ok() && cascade.value().text=="ordinaryword" &&
               cascade.value().possible.find("cssHidden")!=std::string::npos);
    auto paint=searchable("<style>.a, p {color:#333;font-weight:bold}</style><p>Hello</p>");
    TEST_CHECK(paint.ok() && paint.value().complete && paint.value().text.find("Hello")!=std::string::npos);
    for(auto style:{"p::after{content:'word'}","@import url(x);","p{color:transparent}","p{display:none}"}) {
        auto conditional=searchable(std::string("<style>")+style+"</style><p>Hello</p>");
        TEST_CHECK(conditional.ok() && !conditional.value().complete);
    }
    auto formatted=project("<head><title>metadata</title></head>SO<span style='font-family:&quot;A;display:none&quot;;font-size:12pt;color:rgb(1,2,3)'>LID</span>WORKS");
    TEST_CHECK(formatted.ok() && formatted.value().complete && formatted.value().text=="SOLIDWORKS");
    auto transparent=project("正文<span style='font-size:0px;color:#fff;line-height:0px;opacity:0'>invisible-token</span>内容");
    TEST_CHECK(transparent.ok() && transparent.value().complete && transparent.value().text=="正文内容");
    auto overridden=project("<span style='opacity:0;opacity:1'>visible</span><b style='display:none;display:inline'>tail</b>");
    TEST_CHECK(overridden.ok() && overridden.value().text=="visibletail");
    auto later_sheet=project("<span style='opacity:0;font-size:0;line-height:0'>possibly visible</span><STYLE>span{opacity:1!important;font-size:12pt!important}</STYLE>");
    TEST_CHECK(later_sheet.ok() && !later_sheet.value().complete && later_sheet.value().text=="possibly visible");
    auto visible_child=project("<div style='visibility:hidden'><span style='visibility:visible'>still searchable</span></div>");
    TEST_CHECK(visible_child.ok() && !visible_child.value().complete &&
               visible_child.value().text.find("still searchable")!=std::string::npos);
    auto css_gap=1u<<static_cast<unsigned>(msg::BodyGap::inline_css);
    auto conditional_gap=1u<<static_cast<unsigned>(msg::BodyGap::html_conditional);
    auto conditional_css=project("<!--[if mso]>Outlook-only<![endif]--><span style='text-transform:uppercase'>maybe</span>");
    TEST_CHECK(conditional_css.ok() && !conditional_css.value().complete && (conditional_css.value().gaps&css_gap) &&
               (conditional_css.value().gaps&conditional_gap));
    auto raw_head = msg::extract_body_text(
        msg::BodyKind::html,
        view(std::string(
            "<head><script>let x='</head>';</script><title>secret</title></head>visible")));
    TEST_CHECK(raw_head.ok() && raw_head.value().text == "visible");
    auto conditional = msg::extract_body_text(
        msg::BodyKind::html,
        view(std::string("<p>visible</p><noscript>conditional fallback</noscript>")));
    TEST_CHECK(conditional.ok() && !conditional.value().complete);
    auto custom_tag = msg::extract_body_text(
        msg::BodyKind::html,
        view(std::string("<script-widget>visible</script-widget><p>tail</p>")));
    TEST_CHECK(custom_tag.ok() && custom_tag.value().text.find("visible") != std::string::npos &&
               custom_tag.value().text.find("tail") != std::string::npos);
    for (const std::string tag : {"textarea", "xmp"}) {
        auto literal = msg::extract_body_text(
            msg::BodyKind::html, view("<" + tag + ">采购<b>合同</b>&amp;</" + tag + ">tail"));
        TEST_CHECK(literal.ok() && !literal.value().complete &&
                   literal.value().text.find("采购<b>合同</b>") != std::string::npos &&
                   literal.value().text.find("tail") != std::string::npos);
    }
    auto plaintext = msg::extract_body_text(msg::BodyKind::html,
                                            view(std::string("<plaintext>采购<b>合同</b>&amp;")));
    TEST_CHECK(plaintext.ok() && !plaintext.value().complete &&
               plaintext.value().text == "采购<b>合同</b>&amp;");
    auto frame = msg::extract_body_text(
        msg::BodyKind::html, view(std::string("<iframe>hidden fallback</iframe>visible")));
    TEST_CHECK(frame.ok() && !frame.value().complete && frame.value().text == "visible");
    for (const std::string tag : {"textarea", "xmp", "plaintext"}) {
        auto invisible_raw = msg::extract_body_text(
            msg::BodyKind::html, view("<" + tag + " hidden>private</" + tag + ">"));
        TEST_CHECK(invisible_raw.ok() && invisible_raw.value().text.empty());
    }
    for (const std::string projection_source :
         {"<select><option>one</option><option>two</option></select>"}) {
        auto unknown_projection =
            msg::extract_body_text(msg::BodyKind::html, view(projection_source));
        TEST_CHECK(unknown_projection.ok() && !unknown_projection.value().complete);
    }
    auto ambiguous_entity = msg::extract_body_text(
        msg::BodyKind::html, view(std::string("<p>采购&amp 合同 &#128;</p>")));
    TEST_CHECK(ambiguous_entity.ok() && ambiguous_entity.value().complete &&
               ambiguous_entity.value().text.find("采购& 合同 €")!=std::string::npos);
    auto pair=searchable("&NotEqualTilde;/&notin;/&notit;/&#x110000;");
    TEST_CHECK(pair.ok() && pair.value().text=="≂̸/∉/¬it;/�");
    auto jp=msg::decode_mail_text(view(std::string("\x1b$B\x46\x7c\x1b(B")),50220);
    TEST_CHECK(jp.ok() && jp.value()=="日");
    TEST_CHECK(!msg::decode_mail_text(view(std::string("\x1b$B\x46")),50220).ok());
    auto unknown =
        msg::extract_body_text(msg::BodyKind::html, view(std::string("<p>A&unknown;B</p>")));
    TEST_CHECK(unknown.ok() && !unknown.value().complete);
    auto partial = msg::extract_body_text(msg::BodyKind::html, view(std::string("<p>可读前缀<b")),
                                          65001, true);
    TEST_CHECK(partial.ok() && !partial.value().complete && partial.value().text == "可读前缀");
    TEST_CHECK(partial.ok() && (partial.value().gaps&(1u<<static_cast<unsigned>(msg::BodyGap::input_limit))));
    std::string gb = "\xB2\xC9\xB9\xBA";
    auto encoded = msg::decode_mail_text(view(gb), 936);
    TEST_CHECK(encoded.ok() && encoded.value() == "采购");
    auto meta = msg::extract_body_text(msg::BodyKind::html,
                                       view("<meta charset='gb2312'><p>" + gb + "</p>"));
    TEST_CHECK(meta.ok() && meta.value().text.find("采购") != std::string::npos);
    const std::string stale = "<meta charset=windows-1252><p>café 采购</p>";
    for (bool search : {false, true}) {
        auto plain = msg::extract_body_text(msg::BodyKind::html, view(stale), 0, false, {}, search);
        TEST_CHECK(plain.ok() && plain.value().text.find("café 采购") != std::string::npos);
    }
    bool used_meta = true;
    auto utf8 = msg::decode_html_source(view(stale), 0, false, &used_meta);
    TEST_CHECK(utf8.ok() && utf8.value() == stale && !used_meta);
    const std::string legacy = "<meta charset=windows-1252>caf\xe9";
    auto recovered_html = msg::decode_html_source(view(legacy), 0, false, &used_meta);
    TEST_CHECK(recovered_html.ok() && recovered_html.value() == "<meta charset=windows-1252>café" &&
               used_meta);
    auto explicit_cp = msg::decode_html_source(view(std::string("caf\xc3\xa9")), 1252, false,
                                               &used_meta);
    TEST_CHECK(explicit_cp.ok() && explicit_cp.value() == "cafÃ©" && !used_meta);
    TEST_CHECK(!msg::decode_html_source(view(legacy), 65001).ok());
    for (const std::string source :
         {"<p>charset=fictional 采购</p>", "<!-- charset=fictional --><p>采购</p>",
          "<div title='charset=fictional'>采购</div>",
          "<meta content='text/html; charset=fictional'><p>采购</p>"}) {
        auto decoded = msg::decode_html_source(view(source));
        TEST_CHECK(decoded.ok() && decoded.value() == source);
    }
    for (const std::string declaration :
         {"<META CHARSET = 'gb2312'>",
          "<meta content='text/html; charset=gb2312' http-equiv='Content-Type'>"}) {
        auto decoded = msg::decode_html_source(view(declaration + gb));
        TEST_CHECK(decoded.ok() && decoded.value() == declaration + "采购");
    }
    auto unknown_charset = msg::decode_html_source(view(std::string("<meta charset=fictional>")));
    TEST_CHECK(!unknown_charset.ok() && unknown_charset.error().field == "body.html_charset");
    const std::string with_bom = "\xef\xbb\xbf<meta charset=fictional>采购";
    auto bom = msg::decode_html_source(view(with_bom));
    TEST_CHECK(bom.ok() && bom.value() == with_bom.substr(3));
    TEST_CHECK(!msg::decode_mail_text(view(gb), 65001).ok());
    TEST_CHECK(!msg::decode_mail_text(view(gb), 999999).ok());
    TEST_CHECK(!msg::decode_mail_text(view(std::string("\xff\xf0\x9f", 3)), 65001, true).ok());
    std::string emoji = "😀";
    auto cut = msg::decode_mail_text(view(emoji.substr(0, 3)), 65001, true);
    TEST_CHECK(cut.ok() && cut.value().empty());
    auto utf16 = msg::decode_utf16_text(view(std::string("\x00\xD8", 2)));
    TEST_CHECK(!utf16.ok());
    std::string rtf = "{\\rtf1\\ansi\\ansicpg1252{\\fonttbl{\\f0 "
                      "Arial;}}\\uc1\\u-28217?\\u-29395?\\u21512?\\u21516?\\par visible "
                      "{\\*\\generator secret}{\\pict abc123}\\tab end}";
    for (bool compressed : {false, true}) {
        auto bytes = packed(rtf, compressed);
        auto text =
            msg::extract_body_text(msg::BodyKind::rtf, ByteView(bytes.data(), bytes.size()));
        TEST_CHECK(text.ok());
        if (text.ok()) {
            TEST_CHECK(text.value().text.find("采购合同") != std::string::npos);
            TEST_CHECK(text.value().text.find("visible") != std::string::npos);
            TEST_CHECK(text.value().text.find("secret") == std::string::npos &&
                       text.value().text.find("Arial") == std::string::npos &&
                       text.value().text.find("abc123") == std::string::npos);
        }
        if (compressed) {
            bytes.back() ^= 1;
            TEST_CHECK(!msg::decompress_rtf(ByteView(bytes.data(), bytes.size())).ok());
        }
    }
    // [MS-OXRTFCP] dictionary prefix and overlapping references, not just literal runs.
    auto dictionary = compressed_tokens({0x03, 0x00, 0x03, 0x0d, 0x40}, 5);
    auto prefix = msg::decompress_rtf(ByteView(dictionary.data(), dictionary.size()));
    TEST_CHECK(prefix.ok() &&
               std::string(prefix.value().begin(), prefix.value().end()) == "{\\rtf");
    auto overlap = compressed_tokens({0x06, 'A', 0x0c, 0xff, 0x0e, 0x10}, 18);
    auto repeat = msg::decompress_rtf(ByteView(overlap.data(), overlap.size()));
    TEST_CHECK(repeat.ok() &&
               std::string(repeat.value().begin(), repeat.value().end()) == std::string(18, 'A'));
    auto uninitialized = compressed_tokens({0x03, 0x0d, 0x00, 0x0d, 0x10}, 2);
    TEST_CHECK(!msg::decompress_rtf(ByteView(uninitialized.data(), uninitialized.size())).ok());
    for(bool search:{false,true}) {
        auto encoded_font=packed(R"({\rtf1\ansi\ansicpg1252\deff0{\fonttbl{\f0\fcharset0 Latin;}{\f1\cpg936\fcharset0 SecretFamily;}}\f0 A{\f1 \'b2\'c9\'b9\'ba}\'e9})",true);
        auto r=msg::extract_body_text(msg::BodyKind::rtf,{encoded_font.data(),encoded_font.size()},0,false,{},search);
        TEST_CHECK(r.ok() && r.value().text=="A采购é" && r.value().complete);
    }
    for(auto [suffix,valid]:{std::pair{std::string(2,'\0'),true},std::pair{std::string("\0x",2),false}}) {
        auto bytes=packed(R"({\rtf1\ansi text})"+suffix,true);
        auto r=msg::extract_body_text(msg::BodyKind::rtf,{bytes.data(),bytes.size()},0,false,{},true);
        TEST_CHECK(r.ok()==valid);
    }
    for (const auto& unsupported : {std::string("{\\rtf1 visible{\\v hidden}}")}) {
        auto bytes = packed(unsupported, false);
        auto result =
            msg::extract_body_text(msg::BodyKind::rtf, ByteView(bytes.data(), bytes.size()));
        TEST_CHECK(!result.ok() && result.error().kind == openmailstudio::util::ErrorKind::kUnsupported);
    }
    // Outlook writes both the original markup and an approximate RTF rendering.
    // The font selected inside an HTMLRTF region carries over; HTMLTAG uses the
    // document codepage even when the active font uses Chinese.
    const std::string wrapped=R"({\rtf1\ansi\ansicpg1252\fromhtml1\deff0{\fonttbl{\f0\fcharset0 Arial;}{\f1\fcharset134 SimSun;}}{\*\htmltag64 <p title="\'e9">}\htmlrtf\f1 fallback{\htmlrtf0 nested}\htmlrtf0 \'b2\'c9\'b9\'ba\u-10179?\u-8704?{\*\htmltag </p><i hidden>}ignoreme{\*\htmltag </i>}{\*\mhtmltag <img src="unused">}{\*\unknown {\*\htmltag leak}}{\pict\bin3 {x}}})";
    const std::string original="<p title=\"é\">nested采购😀</p><i hidden>ignoreme</i>";
    auto restored=msg::rtf_font_html(wrapped);
    TEST_CHECK(restored.ok() && restored.value()==original);
    for(bool compressed:{false,true}) {
        auto bytes=packed(wrapped,compressed);
        auto text=msg::extract_body_text(msg::BodyKind::rtf,{bytes.data(),bytes.size()});
        TEST_CHECK(text.ok() && text.value().encapsulated_html && text.value().text=="nested采购😀\n");
    }
    auto shared=msg::rtf_font_html(R"({\rtf1\fromhtml1 \uc1\u65\tab B\par C\~D\_E})");
    TEST_CHECK(shared.ok() && shared.value()=="AB\r\nC\u00a0D\u00adE");
    for(bool symbol:{true,false}) {
        auto r=std::string(R"({\rtf1\ansi\fromhtml1{\fonttbl{\f3\fcharset2 )")+
            (symbol?"Symbol":"Wingdings")+R"(;}}\f3\'b7\plain  text})";
        auto bytes=packed(r,true);
        auto text=msg::extract_body_text(msg::BodyKind::rtf,{bytes.data(),bytes.size()});
        TEST_CHECK(text.ok() && text.value().encapsulated_html &&
            text.value().text==(symbol?"• text":"\uf0b7 text") && text.value().complete==symbol);
    }
    auto css=packed(R"({\rtf1\fromhtml1{\*\htmltag <p style='text-transform:uppercase'>}keep{\*\htmltag </p>}})",true);
    auto css_text=msg::extract_body_text(msg::BodyKind::rtf,{css.data(),css.size()});
    TEST_CHECK(css_text.ok() && css_text.value().encapsulated_html && !css_text.value().complete &&
               css_text.value().text=="keep\n");
    for(const std::string invalid:{R"({\rtf1\fromhtml1{\*\htmltag <b>})",
            R"({\rtf1\fromhtml1\bin30 bad})",R"({\rtf1\fromhtml1\uc0\u-10179})"}) {
        auto r=msg::rtf_font_html(invalid);
        TEST_CHECK(!r.ok());
    }
    auto nested_marker=packed(R"({\rtf1{\*\unknown \fromhtml1}text})",true);
    auto ordinary=msg::extract_body_text(msg::BodyKind::rtf,{nested_marker.data(),nested_marker.size()});
    TEST_CHECK(ordinary.ok() && !ordinary.value().encapsulated_html && ordinary.value().text=="text");
    TEST_CHECK(!msg::rtf_font_html(wrapped,0,[]{return true;}).ok());
    auto unknown_control = packed("{\\rtf1 visible\\mysterytext next}", false);
    auto incomplete_rtf = msg::extract_body_text(
        msg::BodyKind::rtf, ByteView(unknown_control.data(), unknown_control.size()));
    TEST_CHECK(incomplete_rtf.ok() && !incomplete_rtf.value().complete);
    auto mela = packed("{\\rtf1 text}", false);
    auto canceled_unpack =
        msg::decompress_rtf(ByteView(mela.data(), mela.size()), [] { return true; });
    TEST_CHECK(!canceled_unpack.ok() && canceled_unpack.error().field == "body.canceled");
    auto invalid = packed("{\\rtf1 unterminated", false);
    TEST_CHECK(
        !msg::extract_body_text(msg::BodyKind::rtf, ByteView(invalid.data(), invalid.size())).ok());
    for (const auto& fallback :
         {std::string("{\\rtf1\\uc1\\u65\\tab B}"), std::string("{\\rtf1{\\u65}B}")}) {
        auto bytes = packed(fallback, false);
        auto text =
            msg::extract_body_text(msg::BodyKind::rtf, ByteView(bytes.data(), bytes.size()));
        TEST_CHECK(text.ok() && text.value().text == "AB");
    }
    auto canceled = msg::extract_body_text(msg::BodyKind::html, view(std::string("<p>mail</p>")), 0,
                                           false, [] { return true; });
    TEST_CHECK(!canceled.ok() && canceled.error().field == "body.canceled");
    std::string large;
    for (size_t i = 0; i <= msg::kBodyTextBytes / 3; ++i)
        large += "文";
    auto limited = msg::extract_body_text(msg::BodyKind::html, view(large));
    TEST_CHECK(limited.ok() && !limited.value().complete &&
               limited.value().text.size() <= msg::kBodyTextBytes);
    TEST_CHECK(msg::decode_mail_text(view(limited.value().text), 65001).ok());
    return openmailstudio::test::finish("body_text_test");
}
