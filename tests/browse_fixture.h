#pragma once
// Fixed synthetic identities for A/B/C/D. No real-mail bytes or clock-dependent values.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <tuple>

#include "openmailstudio/writer/content.h"

namespace browse_fixture {
namespace writer = openmailstudio::writer;
namespace ltp = openmailstudio::ltp;
inline constexpr uint32_t inbox = static_cast<uint32_t>(ltp::make_nid(1028, 2));
inline constexpr uint32_t other = static_cast<uint32_t>(ltp::make_nid(1029, 2));
inline constexpr uint32_t empty = static_cast<uint32_t>(ltp::make_nid(1030, 2));
inline uint32_t message(unsigned i) {
    return static_cast<uint32_t>(ltp::make_nid(65537 + i, 4));
}
inline constexpr uint32_t fai = static_cast<uint32_t>(ltp::make_nid(32769, 8));
inline std::vector<uint8_t> text(const std::u16string& value) {
    std::vector<uint8_t> out;
    for (auto c : value) {
        out.push_back(static_cast<uint8_t>(c));
        out.push_back(static_cast<uint8_t>(c >> 8));
    }
    return out;
}
inline std::vector<uint8_t> time(unsigned i) {
    uint64_t value = 133000000000000000ull + (i % 7) * 10000000ull;
    std::vector<uint8_t> out(8);
    for (unsigned n = 0; n < 8; ++n)
        out[n] = static_cast<uint8_t>(value >> (n * 8));
    return out;
}
// [MS-OXRTFCP] 2.1.3.1.1 / 2.2.3: literal runs followed by a completion reference.
inline std::vector<uint8_t> compressed_rtf(const std::string& value) {
    std::vector<uint8_t> content;
    size_t i = 0;
    while (value.size() - i >= 8) {
        content.push_back(0);
        for (unsigned n = 0; n < 8; ++n)
            content.push_back(static_cast<uint8_t>(value[i++]));
    }
    const auto tail = static_cast<unsigned>(value.size() - i);
    content.push_back(static_cast<uint8_t>(1u << tail));
    while (i < value.size())
        content.push_back(static_cast<uint8_t>(value[i++]));
    const auto end = static_cast<uint16_t>(((207 + value.size()) % 4096) << 4);
    content.push_back(static_cast<uint8_t>(end >> 8));
    content.push_back(static_cast<uint8_t>(end));
    uint32_t crc = 0;
    for (auto c : content) {
        crc ^= c;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    std::vector<uint8_t> result;
    for (uint32_t word : {static_cast<uint32_t>(content.size() + 12),
                          static_cast<uint32_t>(value.size()), 0x75465a4cu, crc})
        for (unsigned n = 0; n < 4; ++n)
            result.push_back(static_cast<uint8_t>(word >> (n * 8)));
    result.insert(result.end(), content.begin(), content.end());
    return result;
}
inline openmailstudio::util::Result<writer::StoreImage>
build(bool search_samples = false, bool render_samples = false, bool benchmark_samples = false,
      bool budget_samples = false, bool export_samples = false, bool msg_edges = false) {
    if (budget_samples)
        render_samples = true;
    writer::StorePlan all;
    auto append = [&](writer::ContentPlan plan) {
        uint64_t offset = all.blocks.size();
        std::function<void(writer::StoreSubnode&)> sub = [&](auto& node) {
            for (auto& block : node.data_blocks)
                block += offset;
            for (auto& child : node.subnodes)
                sub(child);
        };
        for (auto& node : plan.plan.nodes) {
            for (auto& block : node.data_blocks)
                block += offset;
            for (auto& child : node.subnodes)
                sub(child);
            all.nodes.push_back(std::move(node));
        }
        for (auto& block : plan.plan.blocks)
            all.blocks.push_back(std::move(block));
        if (!plan.plan.rgnid.empty())
            all.rgnid = std::move(plan.plan.rgnid);
    };
    struct Rows : writer::TcRowSource {
        std::vector<writer::TcRow> rows;
        uint64_t count() const override { return rows.size(); }
        openmailstudio::util::Result<writer::TcRow> read(uint64_t i) const override {
            return rows.at(static_cast<size_t>(i));
        }
    } normals, associated, others;
    for (unsigned i = 0; i < 73; ++i) {
        bool internal = i == 72;
        auto nid = internal ? fai : message(i);
        writer::ContentMessage item;
        item.properties = {{0x001A, 0x001F, text(u"IPM.Note")},
                           {0x0E07, 0x0003, {1, 0, 0, 0}},
                           {0x0E08, 0x0003, {0, 0, 2, 0}},
                           {0x0E17, 0x0003, {0, 0, 0, 0}},
                           {0x0037, 0x001F, text(u"同名邮件 — Synthetic mail")},
                           {0x0C1A, 0x001F, text(u"Synthetic sender")},
                           {0x0E04, 0x001F, text(u"Synthetic recipient")},
                           {0x0E03, 0x001F, text(u"Synthetic copy")},
                           {0x0E06, 0x0040, time(i)},
                           {0x0E1B, 0x000B, {1, 0}}};
        if (!search_samples && !render_samples && !benchmark_samples) {
            // Sender detail cases: explicit SMTP outranks EX, an SMTP-typed address,
            // and an internal-only identity that must not be presented as an email.
            if (i >= 8 && i <= 10) {
                item.properties.push_back({0x0c1e, 0x001f, text(i == 9 ? u"SMTP" : u"EX")});
                item.properties.push_back(
                    {0x0c1f, 0x001f,
                     text(i == 9 ? u"fallback@example.invalid" : u"/o=Example/cn=Internal")});
                if (i == 8)
                    item.properties.push_back({0x5d01, 0x001f, text(u"actual@example.invalid")});
            }
            for (auto& p : item.properties) {
                if (p.prop_id == 0x0E07)
                    p.value[0] = i == 0 ? 1 : 0;
                if (p.prop_id == 0x0E08)
                    p.value[0] = static_cast<uint8_t>(i);
                if (p.prop_id == 0x0C1A && i == 63)
                    p.value = text(u"A first sender");
            }
            if (i == 68)
                item.properties.push_back({0x0E69, 0x000B, {1, 0}});
            if (i == 37 || i == 38) {
                std::u16string display;
                if (i == 37)
                    item.recipients.columns = {
                        {0x3001001f}, {0x3003001f}, {0x39fe001f}, {0x0c150003}, {0x300b0102}};
                for (unsigned n = 0; n < (i == 37 ? 1100u : 80u); ++n) {
                    auto digits = std::to_string(n);
                    auto num = std::u16string(digits.begin(), digits.end());
                    auto name = (n == 19 || n == 20) ? u"林明" : u"Synthetic Person " + num;
                    if (!display.empty())
                        display += u"; ";
                    display += name;
                    if (i == 37) {
                        const auto email = n == 19   ? u"lin@first.invalid"
                                           : n == 20 ? u"lin@second.invalid"
                                                     : u"p" + num + u"@example.invalid";
                        item.recipients.rows.push_back(
                            {n,
                             {{0x3001001f, text(name)},
                              {0x3003001f, text(u"/o=Example/cn=" + num)},
                              {0x39fe001f, n < 1097 ? text(email) : std::vector<uint8_t>{}},
                              {0x0c150003,
                               {static_cast<uint8_t>(n == 1097   ? 2
                                                     : n == 1098 ? 3
                                                                 : 1),
                                0, 0, 0}},
                              {0x300b0102, n == 1097 ? std::vector<uint8_t>{'S', 'M', 'T', 'P', ':',
                                                                            'c', '@', 'x', 0}
                                                     : std::vector<uint8_t>{}}}});
                    }
                }
                for (auto& p : item.properties)
                    if (p.prop_id == 0x0e04)
                        p.value = text(display);
            }
            if (i % 7 == 0)
                item.properties.push_back({0x1090, 0x0003, {2, 0, 0, 0}});
            if (i == 43) {
                // The accepted export reads String8 using PidTagMessageCodepage.
                for (auto& p : item.properties)
                    if (p.prop_id == 0x0037) {
                        p.prop_type = 0x001e;
                        p.value = {1, 2, 0xb2, 0xc9, 0xb9, 0xba};
                    }
                item.properties.push_back({0x3ffd, 0x0003, {0xa8, 3, 0, 0}});
            }
        }
        std::u16string body = u"Synthetic body ";
        for (char c : std::to_string(i))
            body += static_cast<char16_t>(c);
        if (i == 4)
            body += std::u16string(100000, u'文');
        if (i == 1)
            item.properties.push_back(
                {0x1013, 0x0102, {'<', 'p', '>', 'H', 'T', 'M', 'L', '<', '/', 'p', '>'}});
        else if (i == 2)
            item.properties.push_back({0x1009, 0x0102, {1, 2, 3, 4}});
        else if (i == 17 && !search_samples && !render_samples && !benchmark_samples)
            item.properties.push_back(
                {0x1013, 0x001F,
                 text(u"<style>.uncertain {display:none}</style><p>采购合同</p><p "
                      u"hidden>hidden</p>")});
        else if (i == 10)
            item.properties.push_back(
                {0x1013, 0x001F,
                 text(u"<div hidden>hidden</div><p style='color:black'>采<b>购</b>合同</p>")});
        else if (i == 11) {
            const std::string rtf = "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0 Arial;}{\\f1 SimSun;}}"
                                    "\\uc1{\\f1\\fs28\\u-28217?\\u-29395?} contract}";
            std::vector<uint8_t> packed;
            // [MS-OXRTFCP] 2.1.3.1.1: uncompressed MELA with ignored CRC.
            for (uint32_t value : {static_cast<uint32_t>(rtf.size() + 12),
                                   static_cast<uint32_t>(rtf.size()), 0x414c454du, 0u})
                for (unsigned n = 0; n < 4; ++n)
                    packed.push_back(static_cast<uint8_t>(value >> (8 * n)));
            packed.insert(packed.end(), rtf.begin(), rtf.end());
            item.properties.push_back({0x1009, 0x0102, std::move(packed)});
        } else if (i == 12) {
            const std::string html = "<p>\xB2\xC9<b>\xB9\xBA</b></p>";
            item.properties.push_back({0x1013, 0x0102, {html.begin(), html.end()}});
            item.properties.push_back({0x3FDE, 0x0003, {0xA8, 0x03, 0, 0}}); // codepage 936
        } else
            item.properties.push_back({0x1000, 0x001F, text(i == 3 ? u"" : body)});
        if (search_samples) {
            auto replace = [&](uint16_t id, const std::u16string& value) {
                std::erase_if(item.properties, [&](const auto& p) { return p.prop_id == id; });
                item.properties.push_back({id, 0x001f, text(value)});
            };
            auto clear_body = [&] {
                std::erase_if(item.properties, [](const auto& p) {
                    return p.prop_id == 0x1000 || p.prop_id == 0x1013 || p.prop_id == 0x1009;
                });
            };
            if (i == 13 || i == 23) {
                replace(0x0037, u"年度采购合同汇总");
                replace(0x0c1a, i == 13 ? u"Alpha Buyer" : u"Other Buyer");
            }
            if (i == 14)
                replace(0x0037, u"合同已交采购部");
            if (i == 15) {
                replace(0x0037, u"采购");
                replace(0x0c1a, u"合同");
            }
            if (i == 17) {
                replace(0x0c1f, u"Case.Sender@Example.invalid");
                item.recipients.columns = {{0x3001001f}, {0x3003001f}, {0x0c150003}};
                item.recipients.rows = {{0,
                                         {{0x3001001f, text(u"Address Only Recipient")},
                                          {0x3003001f, text(u"buyer.address@Example.invalid")},
                                          {0x0c150003, {2, 0, 0, 0}}}}};
                item.properties.push_back({0x0039, 0x0040, time(3)});
                item.properties.push_back({0x3008, 0x0040, time(4)});
                item.properties.push_back({0x0015, 0x0040, time(5)});
                item.properties.push_back({0x0036, 0x0003, {3, 0, 0, 0}});
                item.properties.push_back({0x0017, 0x0003, {2, 0, 0, 0}});
                item.properties.push_back({0x1090, 0x0003, {2, 0, 0, 0}});
            }
            if (i == 18)
                replace(0x1000, u"needlebody42");
            if (i == 19) {
                clear_body();
                replace(0x1013, u"<p>HtmlOnlyNeedle 采<b>购</b>合同 &#x4e2d;文</p>");
            }
            if (i == 20) {
                clear_body();
                const std::string rtf = "{\\rtf1\\ansi RtfOnlyNeedle}";
                std::vector<uint8_t> packed;
                for (uint32_t value : {static_cast<uint32_t>(rtf.size() + 12),
                                       static_cast<uint32_t>(rtf.size()), 0x414c454du, 0u})
                    for (unsigned n = 0; n < 4; ++n)
                        packed.push_back(static_cast<uint8_t>(value >> (8 * n)));
                packed.insert(packed.end(), rtf.begin(), rtf.end());
                item.properties.push_back({0x1009, 0x0102, std::move(packed)});
            }
            if (i == 21) {
                clear_body();
                item.properties.push_back({0x1009, 0x0102, {1, 2, 3}});
            }
            if (i == 22)
                replace(0x1000, std::u16string(60000, u'文') + u"LongBodyBoundaryNeedle");
            if (i == 24)
                replace(0x0e04, u"recipientonly42");
            if (i == 25)
                clear_body();
            if (i == 37) {
                clear_body();
                item.properties.push_back(
                    {0x1009, 0x0102,
                     compressed_rtf(
                         R"({\rtf1\ansi\fromhtml1{\*\htmltag <p><strong>}WrappedHtmlNeedle{\*\htmltag </strong></p>}\htmlrtf RtfDuplicateNeedle\htmlrtf0})")});
            }
            if (i == 38 || i == 39 || i == 40) {
                clear_body();
                replace(0x001a, i == 38 ? u"IPM.Contact" : i == 39 ? u"IPM.DistList" : u"IPM.Note");
                if (i == 40)
                    item.properties.push_back({0x1000, 0x0003, {1, 0, 0, 0}});
            }
            if (i == 63)
                replace(0x0037, u"BeyondPageNeedle");
            if (i == 42) {
                item.recipients.columns = {{0x3001001f}, {0x39fe001f}, {0x300b0102}, {0x0c150003}};
                for (uint8_t role = 1; role <= 3; ++role) {
                    const std::string address =
                        "SMTP:person" + std::to_string(role) + "@role.invalid";
                    std::vector<uint8_t> key(address.begin(), address.end());
                    key.push_back(0);
                    item.recipients.rows.push_back({role,
                                                    {{0x3001001f, text(u"同名同事")},
                                                     {0x300b0102, std::move(key)},
                                                     {0x0c150003, {role, 0, 0, 0}}}});
                }
            }
            if (i == 41) {
                replace(0x1000, u"VisibleTwice");
                replace(0x1013,
                        u"<p>VisibleTwice</p><!--[if mso]><span>证据 <b>条件命中</b></span>"
                        u"<style>.ignoreSelector{}</style><script>ignoreCode</script><![endif]-->"
                        u"<p hidden>VisibleTwice templateOnlyWord</p>");
            }
            if (i == 70)
                replace(0x0037, u"AcrossFolderNeedle");
        }
        if ((search_samples || render_samples) && (i == 35 || i == 36)) {
            std::erase_if(item.properties, [](const auto& p) {
                return p.prop_id == 0x1000 || p.prop_id == 0x1013 || p.prop_id == 0x1009;
            });
            item.properties.push_back(
                {0x1009, 0x0102,
                 compressed_rtf(i == 35 ? "{\\rtf1\\ansi\\uc1\\u-28217?\\u-29395? LzfuOnlyNeedle}"
                                        : "{\\rtf1\\ansi visible{\\v UnsupportedHiddenNeedle}}")});
        }
        writer::ContentAttachment attachment;
        if (render_samples && i == 46) {
            // The marker locates five common bold labels and a genuinely colored control
            // in a screenshot of the isolated body WebView. No real mail values.
            std::u16string html =
                u"<html><head><style>body{margin:0;color:black;background:white}"
                u"p{margin:0;height:24px;font:11pt/24px '宋体',serif}"
                u"section{display:flex}section div{width:88px;flex:none}</style></head><body>"
                u"<div style='width:24px;height:16px;background:#872b53'></div><section>";
            for (bool inherit_font : {false, true, false}) {
                html += u"<div>";
                for (auto label : {u"发件人:", u"发送时间:", u"收件人:", u"抄送:", u"主题:"}) {
                    html += inherit_font ? u"<p><b><span style='color:black'>"
                                         : u"<p><b><span style='font-family:等线'>";
                    html += label;
                    html += u"</span></b></p>";
                }
                html += u"</div>";
            }
            html += u"</section><p style='color:#187544'><b>保留原文颜色</b></p></body></html>";
            item.properties.push_back({0x1013, 0x001f, text(html)});
        }
        attachment.has_payload = true;
        attachment.payload.assign(12000, 0x5A);
        attachment.properties = {{0x3705, 0x0003, {1, 0, 0, 0}},
                                 {0x0E20, 0x0003, {0xE0, 0x2E, 0, 0}},
                                 {0x3707, 0x001F, text(u"synthetic.bin")}};
        if ((render_samples || search_samples) && i == 25)
            attachment.properties.push_back({0x3714, 0x0003, {4, 0, 0, 0}});
        if (render_samples && i == 27)
            attachment.properties.back().value = text(u"photo.bmp");
        if ((render_samples && ((i >= 26 && i <= 34) || i == 62)) || benchmark_samples ||
            (budget_samples && (i == 64 || i == 65))) {
            std::u16string html = u"<h1>中文报价</h1>";
            if (benchmark_samples) {
                // Distinct synthetic documents for the manual performance harness. Defaults
                // above, including all corrupt/cache-gap regressions, remain unchanged.
                std::erase_if(item.properties, [](const auto& property) {
                    return property.prop_id == 0x1000 || property.prop_id == 0x1009 ||
                           property.prop_id == 0x1013;
                });
                body = u"Synthetic body ";
                for (char c : std::to_string(i))
                    body += static_cast<char16_t>(c);
                html += u"<p>" + body + u"</p><table>";
                for (unsigned row = 0; row < 20; ++row) {
                    html += u"<tr><td>采购合同</td><td>1280</td><td>交货日期与业务说明</td></tr>";
                    body += u"\r\n采购合同 1280 交货日期与业务说明";
                }
                html += u"</table>";
                item.properties.push_back({0x1000, 0x001f, text(body)});
            } else
                html += u"<table><tr><td>采购合同</td><td>1280</td></tr></table>";
            html += i == 62 && render_samples
                        ? u"<img src='cid:resource100'>"
                        : u"<p>合成签名</p><img id=cid src='cid:shared%40example.invalid'>";
            if (!benchmark_samples && i == 26)
                html += u"<span style='display:none'>HIDDEN_SHOULD_NOT_SELECT</span>"
                        u"<script>document.body.insertAdjacentText('beforeend',"
                        u"'SCRIPT_SHOULD_NOT_RUN');</script>";
            item.properties.push_back({0x1013, 0x001f, text(html)});
            attachment.properties.push_back({0x3712, 0x001f, text(u"shared@example.invalid")});
            unsigned width = i == 27 ? 2 : 1;
            unsigned stride = (width * 3 + 3) & ~3u;
            attachment.payload.assign(54 + stride, 0);
            auto put = [&](size_t offset, uint32_t value) {
                for (unsigned n = 0; n < 4; ++n)
                    attachment.payload[offset + n] = static_cast<uint8_t>(value >> (8 * n));
            };
            attachment.payload[0] = 'B';
            attachment.payload[1] = 'M';
            put(2, static_cast<uint32_t>(attachment.payload.size()));
            put(10, 54);
            put(14, 40);
            put(18, width);
            put(22, 1);
            attachment.payload[26] = 1;
            attachment.payload[28] = 24;
            attachment.payload[55] = 180;
            if (render_samples && i == 62) {
                attachment.properties[2].value = text(u"inline.bmp");
                attachment.properties.back().value = text(u"resource100");
                unsigned number = 0;
                for (auto name : {u"copy.bmp", u"different.bmp", u"attached.bmp", u"standalone.bmp",
                                  u"keep.pdf"}) {
                    auto sibling = attachment;
                    sibling.properties[2].value = text(name);
                    sibling.properties.back().value =
                        text(u"resource10" + std::u16string(1, char16_t(u'1' + number)));
                    if (number == 1)
                        sibling.payload.back() ^= 1; // equal length is not identity
                    if (number == 2)
                        sibling.properties.push_back({0x3716, 0x001f, text(u"attachment")});
                    if (number == 3)
                        sibling.properties.pop_back(); // same raster, ordinary attachment
                    item.attachment_objects.push_back(std::move(sibling));
                    item.attachments.rows.push_back({});
                    ++number;
                }
            }
            if (!benchmark_samples && i == 26)
                attachment.properties.push_back({0x7FFE, 0x000b, {1, 0}});
            if (!benchmark_samples && i == 28) {
                item.attachment_objects.push_back(attachment);
                item.attachment_objects.back().properties.push_back({0x7ffe, 0x000b, {1, 0}});
                item.attachments.rows.push_back({});
            }
            if (!benchmark_samples && i == 29)
                attachment.properties.front().value = {2, 0, 0, 0}; // by reference: never resolve
            if (!benchmark_samples && i == 30)
                attachment.payload.resize(2 * 1024 * 1024 + 1, 0);
            if (budget_samples && i == 64)
                attachment.payload.resize(16 * 1024 * 1024 + 1, 0);
            if (budget_samples && i == 65) {
                attachment.payload.resize(13 * 1024 * 1024, 0);
                std::u16string many;
                for (unsigned n = 0; n < 5; ++n) {
                    auto cid = u"budget" + std::u16string(1, char16_t(u'0' + n));
                    many += u"<img src='cid:" + cid + u"'>";
                    auto sibling = attachment;
                    sibling.properties.back().value = text(cid);
                    item.attachment_objects.push_back(std::move(sibling));
                    item.attachments.rows.push_back({});
                }
                item.properties.back().value = text(many);
                attachment.properties.back().value = text(u"unreferenced");
            }
            if (!benchmark_samples && i == 31) {
                const std::string svg = "<svg xmlns='http://www.w3.org/2000/svg'><script/></svg>";
                attachment.payload.assign(svg.begin(), svg.end());
            }
            if (!benchmark_samples && i == 32)
                attachment.properties.back().value = text(u"bad\ncid");
            if (!benchmark_samples && (i == 33 || i == 34)) {
                auto unresolved = attachment;
                if (i == 33)
                    unresolved.properties.front() = {0x3705, 0x001f, text(u"bad method type")};
                else
                    unresolved.properties.back().value = text(u"bad\ncid");
                item.attachment_objects.push_back(std::move(unresolved));
                item.attachments.rows.push_back({});
            }
        }
        if (search_samples && i == 18) {
            const std::string private_payload = "attachmentonly42";
            std::copy(private_payload.begin(), private_payload.end(),
                      attachment.payload.begin() + 100);
            attachment.properties.back().value = text(u"attachmentonly42.bin");
        }
        if (!benchmark_samples && i == 5)
            attachment.properties = {{0x3705, 0x0003, {1, 0, 0, 0}},
                                     {0x3704, 0x001F, text(u"short.bin")}};
        if (!benchmark_samples && i == 9)
            attachment.properties.back().value = {0, 0xD8}; // invalid metadata, body stays readable
        if (render_samples && i == 63) {
            // libpff format notes, "Attachment": method 5 / PtypObject is an embedded PFF item.
            attachment.properties.front().value = {5, 0, 0, 0};
            attachment.properties.back().value = text(u"Synthetic embedded mail");
            attachment.has_payload = false;
            attachment.payload.clear();
            attachment.has_embedded = true;
            attachment.embedded.properties = {{0x001a, 0x001f, text(u"IPM.Note")},
                                              {0x0037, 0x001f, text(u"Synthetic attached subject")},
                                              {0x1000, 0x001f, text(u"Synthetic attached body")}};
        }
        if (budget_samples && i == 67) {
            auto tiny = attachment;
            tiny.payload = {1};
            for (unsigned n = 0; n < 249; ++n) {
                item.attachment_objects.push_back(tiny);
                item.attachments.rows.push_back({});
            }
        }
        if (!benchmark_samples && i == 8)
            for (unsigned n = 0; n < 64; ++n) {
                item.attachment_objects.push_back(attachment);
                item.attachments.rows.push_back({});
            }
        if (render_samples && i == 45) {
            attachment.payload = {1, 2, 3};
            auto duplicate = attachment;
            duplicate.payload = {4, 5, 6};
            item.attachment_objects.push_back(std::move(duplicate));
            item.attachments.rows.push_back({});
        }
        item.attachment_objects.push_back(std::move(attachment));
        item.attachments.rows.push_back({});
        if (!search_samples && !render_samples && !benchmark_samples && i == 63) {
            item.attachments.rows.clear();
            item.attachment_objects.clear();
            for (auto& p : item.properties)
                if (p.prop_id == 0x0E1B)
                    p.value[0] = 0;
        }
        if (budget_samples && i == 66) {
            std::string large = "<p>" + std::string(5 * 1024 * 1024, 'a') + "</p>";
            item.properties.push_back({0x1013, 0x0102, {large.begin(), large.end()}});
        }
        if (budget_samples && (i == 67 || i == 68)) {
            auto& bytes = item.attachment_objects.back().payload;
            bytes.resize(150u * 1024 * 1024 + (i == 68));
            for (size_t j = 0; j < bytes.size(); ++j)
                bytes[j] = uint8_t(j);
        }
        if (budget_samples && (i == 67 || i == 68)) {
            std::erase_if(item.properties,
                          [](const auto& p) { return p.prop_id == 0x1000 || p.prop_id == 0x1013; });
            std::vector<uint8_t> large(12 * 1024 * 1024, 'a');
            item.properties.push_back({0x1000, 0x001e, large});
            item.properties.push_back({0x1013, 0x0102, std::move(large)});
        }
        if (export_samples) {
            auto replace = [&](uint16_t id, uint16_t type, std::vector<uint8_t> value) {
                std::erase_if(item.properties, [&](const auto& p) { return p.prop_id == id; });
                item.properties.push_back({id, type, std::move(value)});
            };
            replace(0x0039, 0x0040, time(0));
            replace(0x0c1a, 0x001f, text(u"合成寄件人"));
            replace(0x5d01, 0x001f, text(u"sender@example.invalid"));
            replace(0x1035, 0x001f, text(u"<synthetic@example.invalid>"));
            replace(0x1042, 0x001f, text(u"<parent@example.invalid>"));
            replace(0x1039, 0x001f, text(u"<root@example.invalid> <parent@example.invalid>"));
            std::u16string transport =
                u"Content-Type: multipart/mixed; boundary=old\r\nMIME-Version: "
                u"1.0\r\nContent-Transfer-Encoding: quoted-printable\r\nDKIM-Signature: "
                u"stale\r\nSubject: stale\r\nX-Synthetic: preserved\r\nReply-To: "
                u"reply@example.invalid\r\n";
            if (i == 0) {
                transport += u"X-Synthetic-Trace: first";
                for (unsigned line = 0; line < 50; ++line)
                    transport += u"\r\n\t" + std::u16string(75, u'a');
                transport += u"\r\nX-Synthetic-Token: " + std::u16string(950, u'b') + u"\r\n";
            }
            if (i == 25)
                transport = u"Reply-To: Synthetic "
                            u"Shipping\r\n\t<reply@example.invalid>\r\nX-Synthetic: preserved\r\n";
            replace(0x007d, 0x001f, text(transport));
            item.recipients.columns = {{0x3001001f}, {0x39fe001f}, {0x0c150003}};
            item.recipients.rows = {{0,
                                     {{0x3001001f, text(u"收件人甲")},
                                      {0x39fe001f, text(u"to@example.invalid")},
                                      {0x0c150003, {1, 0, 0, 0}}}},
                                    {1,
                                     {{0x3001001f, text(u"收件人乙")},
                                      {0x39fe001f, text(u"cc@example.invalid")},
                                      {0x0c150003, {2, 0, 0, 0}}}},
                                    {2,
                                     {{0x3001001f, text(u"密送人")},
                                      {0x39fe001f, text(u"bcc@example.invalid")},
                                      {0x0c150003, {3, 0, 0, 0}}}}};
            if (i == 0) {
                replace(0x0037, 0x001f, text(u"\x0001\x0001同名邮件 — Synthetic mail"));
                // An explicit pair before the deliberately missing PC must not
                // be accepted when the later identity scan cannot complete.
                replace(0x0c1e, 0x001f, text(u"EX"));
                replace(0x0c1f, 0x001f, text(u"/o=Synthetic/ou=Offline/cn=Author"));
                for (auto& p : item.properties)
                    if (p.prop_type == 0x001f) {
                        p.value.push_back(0);
                        p.value.push_back(0);
                    }
                item.attachments.rows.clear();
                item.attachment_objects.clear();
            }
            if (i == 10) {
                replace(0x1000, 0x001f, text(u"纯文本\n第二行"));
                replace(0x1013, 0x001f,
                        text(u"<html><head><meta content='text/html; charset=gb2312' "
                             u"HTTP-EQUIV='Content-Type'>"
                             u"<!-- <meta charset=comment-only> --><script>const x='<meta "
                             u"charset=script-only>';</script>"
                             u"<style>p::after{content:'charset=style-only'}</style>"
                             u"<title>&lt;meta charset=title-only&gt;</title></head>"
                             u"<body data-note='charset=attribute-only'><p>中文 "
                             u"charset=body-only</p><img "
                             u"src=\"cid:picture@example.invalid\"></body></html>"));
                auto& a = item.attachment_objects.back();
                a.properties.push_back({0x3712, 0x001f, text(u"picture@example.invalid")});
                a.properties.push_back({0x370e, 0x001f, text(u"image/png")});
                a.properties.back().value = text(u"image/png");
                a.payload = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 1, 2, 3};
                auto copy = a;
                std::erase_if(copy.properties, [](const auto& p) { return p.prop_id == 0x3712; });
                item.attachment_objects.push_back(std::move(copy));
                item.attachments.rows.push_back({});
            }
            if (i == 11 || i == 18) {
                auto& a = item.attachment_objects.back();
                a.properties.front().value = {uint8_t(i == 11 ? 5 : 6), 0, 0, 0};
                a.has_payload = false;
                a.payload.clear();
                if (i == 11) {
                    a.has_embedded = true;
                    a.embedded.properties = {{0x001a, 0x001f, text(u"IPM.Note")},
                                             {0x1000, 0x001f, text(u"nested")}};
                }
            }
            if (i == 13) {
                item.attachment_objects.back().has_payload = false;
                item.attachment_objects.back().payload.clear();
            }
            if (i == 12) {
                const std::string html =
                    "<html><head><meta "
                    "charset=gb2312></head><body><p>\xB2\xC9<b>\xB9\xBA</b></p></body></html>";
                replace(0x1013, 0x0102, {html.begin(), html.end()});
            }
            if (i == 23) {
                std::erase_if(item.properties, [](const auto& p) { return p.prop_id == 0x1000; });
                const std::string html = "<meta charset=windows-1252><p>caf\xe9</p>";
                replace(0x1013, 0x0102, {html.begin(), html.end()});
                replace(0x3fde, 0x0003, {0xe4, 4, 0, 0});
            }
            if (i == 47 || i == 48) {
                // Neither stored codepage exists. The same in-band label accompanies
                // two distinct inputs: valid UTF-8 and a legacy-only encoding.
                std::erase_if(item.properties, [](const auto& p) {
                    return p.prop_id == 0x1000 || p.prop_id == 0x3fde || p.prop_id == 0x3ffd;
                });
                std::string html = "<meta charset=windows-1252><p>caf";
                html += i == 47 ? "\xc3\xa9" : "\xe9";
                html += "</p>";
                replace(0x1013, 0x0102, {html.begin(), html.end()});
            }
            if (i == 24) {
                std::erase_if(item.properties, [](const auto& p) { return p.prop_id == 0x1000; });
                replace(
                    0x1013, 0x001f,
                    text(u"<html><head><!--" + std::u16string(1200, u'x') +
                         u"--><META data-keep='a>b' CHARSET='gb2312'>"
                         u"<meta http-equiv=Content-Type content=text/html;charset=windows-1252>"
                         u"</head><body><textarea><meta charset=literal-only></textarea>"
                         u"<p>\u4e2d\u6587</p></body></html>"));
            }
            if (i == 25)
                item.attachment_objects.back().properties.push_back(
                    {0x3712, 0x001f, text(u"file@example.invalid")});
            if (i == 26) {
                replace(
                    0x1013, 0x001f,
                    text(u"<img alt='cid:literal' src='cid:opaque%2Did'><p>cid:literal</p>"
                         u"<!-- <img src='cid:comment'> --><script>let x='cid:script';</script>"
                         u"<img src='c&#105;d:opaque-id'><style>p{background:url(cid:opaque-id)}"
                         u"p:after{content:'cid:literal'}</style>"));
                item.attachment_objects.back().properties.push_back(
                    {0x3712, 0x001f, text(u"opaque-id")});
            }
            if (i == 27 || i == 28) {
                std::erase_if(item.properties, [](const auto& p) { return p.prop_id == 0x5d01; });
                if (i == 27) {
                    replace(0x0c1e, 0x001f, text(u"EX"));
                    replace(0x0c1f, 0x001f, text(u"/o=Synthetic/ou=Offline/cn=Author"));
                }
            }
            if (i == 29) {
                item.properties = {{0x001a, 0x001f, text(u"IPM.Network")},
                                   {0x0039, 0x0040, std::vector<uint8_t>(8)},
                                   {0x3007, 0x0040, time(0)},
                                   {0x0e07, 0x0003, {9, 0, 0, 0}}};
                item.recipients.rows.clear();
                item.attachments.rows.clear();
                item.attachment_objects.clear();
            }
            if (i == 30) {
                std::erase_if(item.properties, [](const auto& p) {
                    return p.prop_id == 0x1000 || p.prop_id == 0x1013;
                });
                replace(0x1009, 0x0102, compressed_rtf("{\\rtf1\\ansi Synthetic RTF only}"));
            }
            if (i == 14) {
                replace(0x3ffd, 0x0003, {0xa8, 3, 0, 0});
                replace(0x1000, 0x001e, {0xb2, 0xc9, 0xb9, 0xba});
            }
            if (i == 15)
                replace(0x0037, 0x001f, text(u"subject\r\nInjected: bad"));
            if (i == 16)
                std::erase_if(item.properties, [](const auto& p) { return p.prop_id == 0x0039; });
            if (i == 17) {
                replace(0x3ffd, 0x0003, {0xff, 0xff, 0, 0});
                replace(0x1000, 0x001e, {'a'});
            }
            if (i == 19)
                replace(0x1013, 0x001f, text(u"<img src=\"cid:missing@example.invalid\">"));
            if (i == 21)
                item.attachment_objects.back().properties.back().value =
                    text(std::u16string(150, u'文') + u".bin");
            if (i == 22)
                item.attachment_objects.back().payload.assign(65 * 1024 * 1024, 0x42);
            if (msg_edges && i == 31) {
                replace(0x0037, 0x001f, text(u"Edge \U0001F600\U00020000"));
                // Many same-name attachments: filenames are MAPI values, not CFB keys.
                const auto base = item.attachment_objects.back();
                item.attachment_objects.clear();
                item.attachments.rows.clear();
                for (uint32_t n = 0; n < 36; ++n) {
                    auto a = base;
                    const uint32_t sizes[] = {4095, 4096, 4097, 8u << 20};
                    const auto size = n < 4 ? sizes[n] : 17u + n;
                    a.payload.resize(size);
                    for (uint32_t j = 0; j < size; ++j)
                        a.payload[j] = static_cast<uint8_t>((j * 13u + (j >> 8) + n) & 255u);
                    for (auto& p : a.properties) {
                        if (p.prop_id == 0x0e20)
                            p.value = {uint8_t(size), uint8_t(size >> 8), uint8_t(size >> 16), 0};
                        if (p.prop_id == 0x3707)
                            p.value = text(n == 0 ? std::u16string(260, u'x') + u"\U00020000"
                                                  : u"no:ext/\U0001F600");
                    }
                    item.attachments.rows.push_back({});
                    item.attachment_objects.push_back(std::move(a));
                }
            }
        }
        auto built = writer::build_item_plan(item, nid, i < 70 || internal ? inbox : other, 0);
        if (!built.ok())
            return built.error();
        auto plan = built.take();
        (internal ? associated.rows : i < 70 ? normals.rows : others.rows).push_back(plan.row);
        if (!benchmark_samples && i == 6)
            plan.content.plan.nodes.front().data_blocks.clear(); // cache gap, NBT identity retained
        if (!benchmark_samples && i == 7)
            plan.content.plan.blocks[plan.content.plan.nodes.front().data_blocks.front()].bytes[2] =
                0; // bad HNHDR
        append(std::move(plan.content));
    }
    std::vector<writer::FolderSummary> folders;
    for (auto [nid, name, count] : {std::tuple{inbox, u"Synthetic folder", 70u},
                                    {other, u"Synthetic folder", 2u},
                                    {empty, u"Empty folder", 0u}}) {
        writer::FolderSummary summary;
        summary.nid = nid;
        summary.parent_nid = writer::kNidIpmsubtree;
        summary.name = name;
        summary.content_count = count;
        folders.push_back(summary);
        writer::FolderPlanRequest request;
        request.folder = summary;
        if (render_samples && nid == other)
            request.properties.push_back({0x3613, 0x001f, text(u"IPF.Contact")});
        if (render_samples && nid == empty)
            request.properties.push_back({0x10f4, 0x000b, {1, 0}});
        request.normal_rows = nid == inbox ? &normals : nid == other ? &others : nullptr;
        request.associated_rows = nid == inbox ? &associated : nullptr;
        auto plan = writer::build_folder_plan(request, 0);
        if (!plan.ok())
            return plan.error();
        append(plan.take());
    }
    auto scaffold = writer::build_scaffold_plan({}, folders, 1030, 65608, 32769);
    if (!scaffold.ok())
        return scaffold.error();
    append(scaffold.take());
    // Remove unreachable blocks of the deliberately missing PC; the writer correctly refuses
    // zero-reference blocks. Subnodes may remain cached even when the message PC is absent.
    std::set<uint64_t> used;
    std::function<void(const writer::StoreSubnode&)> mark = [&](const auto& node) {
        used.insert(node.data_blocks.begin(), node.data_blocks.end());
        for (const auto& child : node.subnodes)
            mark(child);
    };
    for (const auto& node : all.nodes) {
        used.insert(node.data_blocks.begin(), node.data_blocks.end());
        for (const auto& child : node.subnodes)
            mark(child);
    }
    std::vector<uint64_t> remap(all.blocks.size());
    std::vector<writer::StoreBlock> compact;
    for (size_t i = 0; i < all.blocks.size(); ++i)
        if (used.count(i)) {
            remap[i] = compact.size();
            compact.push_back(std::move(all.blocks[i]));
        }
    all.blocks = std::move(compact);
    std::function<void(writer::StoreSubnode&)> relocate = [&](auto& node) {
        for (auto& b : node.data_blocks)
            b = remap[b];
        for (auto& child : node.subnodes)
            relocate(child);
    };
    for (auto& node : all.nodes) {
        for (auto& b : node.data_blocks)
            b = remap[b];
        for (auto& child : node.subnodes)
            relocate(child);
    }
    auto image = writer::write_store(all);
    if (!image.ok())
        return image.error();
    // Poison attachment blocks after CRC calculation. Listing and body reading must still succeed.
    auto result = image.take();
    for (const auto& block : result.blocks)
        if (!export_samples)
            if (block.cb > 100 && result.bytes[block.ib] == 0x5A &&
                result.bytes[block.ib + 1] == 0x5A)
                result.bytes[block.ib] ^= 1;
    return result;
}
inline bool write(const std::filesystem::path& path, bool search_samples = false,
                  bool render_samples = false, bool benchmark_samples = false,
                  bool budget_samples = false, bool export_samples = false,
                  bool msg_edges = false) {
    auto image = build(search_samples, render_samples, benchmark_samples, budget_samples,
                       export_samples, msg_edges);
    if (!image.ok()) {
        std::fprintf(stderr, "%s\n", openmailstudio::util::format_error(image.error()).c_str());
        return false;
    }
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(image.value().bytes.data()),
              static_cast<std::streamsize>(image.value().bytes.size()));
    return bool(out);
}
} // namespace browse_fixture
