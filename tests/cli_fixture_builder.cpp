// Generated synthetic corpus only; no mailbox bytes are committed.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "openmailstudio/ltp/ltp_read.h"
#include "openmailstudio/msg/mailbox.h"
#include "openmailstudio/util/crc32.h"
#include "openmailstudio/writer/content.h"
#include "unit/ost_fixture.h"
#include <fstream>

#include "scale_mailbox_fixture.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objbase.h>
#include <wrl/client.h>

// A real compound file with a static 1x1 bitmap. It contains no executable object.
static std::vector<uint8_t> bitmap_storage(bool malformed) {
    using Microsoft::WRL::ComPtr;
    ComPtr<ILockBytes> bytes;
    ComPtr<IStorage> storage;
    ComPtr<IStream> stream;
    const auto mode = STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE;
    if (FAILED(CreateILockBytesOnHGlobal(nullptr, TRUE, &bytes)) ||
        FAILED(StgCreateDocfileOnILockBytes(bytes.Get(), mode, 0, &storage)) ||
        FAILED(storage->CreateStream(L"CONTENTS", mode, 0, 0, &stream)))
        return {};
    uint8_t bmp[58] = {'B','M',58,0,0,0,0,0,0,0,54,0,0,0,40,0,0,0,1,0,0,0,1,0,0,0,1,0,32};
    if (malformed)
        bmp[20] = 127;
    bmp[56] = bmp[57] = 255;
    ULONG count = 0;
    if (FAILED(stream->Write(bmp, sizeof bmp, &count)) || count != sizeof bmp)
        return {};
    stream.Reset();
    if (FAILED(storage->Commit(STGC_DEFAULT)))
        return {};
    storage.Reset();
    STATSTG stat{};
    if (FAILED(bytes->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart > 65536)
        return {};
    std::vector<uint8_t> result(stat.cbSize.LowPart);
    if (FAILED(bytes->ReadAt({}, result.data(), stat.cbSize.LowPart, &count)) || count != result.size())
        return {};
    return result;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 && argc != 4)
        return 1;
    const bool conversion_scale = argc == 4 && std::wstring_view(argv[2]) == L"--scale-conversion";
    const bool with_fai = argc == 4 && std::wstring_view(argv[2]) == L"--archive-fai";
    const bool dense_archive =
        with_fai || (argc == 4 && std::wstring_view(argv[2]) == L"--dense-archive");
    const bool dense_recovery = argc == 4 && std::wstring_view(argv[2]) == L"--dense-recovery";
    const bool dense = dense_archive || dense_recovery ||
                       (argc == 4 && std::wstring_view(argv[2]) == L"--dense-mailbox");
    const bool scale = conversion_scale || dense ||
                       (argc == 4 && std::wstring_view(argv[2]) == L"--scale-mailbox");
    const bool names = argc == 4 && std::wstring_view(argv[2]) == L"--archive-names";
    const bool header_control = argc == 4 && std::wstring_view(argv[2]) == L"--export-header";
    const bool tree = names || header_control ||
                      (argc == 4 && std::wstring_view(argv[2]) == L"--recovery-tree");
    const bool review = argc == 4 && std::wstring_view(argv[2]) == L"--attachment-review";
    const bool parts = argc == 4 && std::wstring_view(argv[2]) == L"--recovery-parts";
    const std::wstring_view center =
        argc == 4 && std::wstring_view(argv[2]) == L"--center" ? argv[3] : L"";
    const bool typed = argc == 4 && std::wstring_view(argv[2]) == L"--archive-type";
    const bool deep = argc == 4 && std::wstring_view(argv[2]) == L"--archive-deep";
    const bool missing_body = argc == 4 && std::wstring_view(argv[2]) == L"--archive-search";
    const bool archive = typed || deep || missing_body ||
                         (argc == 4 && std::wstring_view(argv[2]) == L"--archive");
    const bool recovery = archive || tree || scale || review || parts || !center.empty() ||
                          (argc == 4 && (std::wstring_view(argv[2]) == L"--recovery" ||
                                         std::wstring_view(argv[2]) == L"--recovery-bad"));
    const bool corrupt = argc == 4 && (std::wstring(argv[2]) == L"--incomplete" ||
                                       std::wstring_view(argv[2]) == L"--recovery-bad");
    const bool complete =
        recovery || (argc == 4 && (std::wstring(argv[2]) == L"--complete" || corrupt));
    if (argc == 4 && !complete)
        return 1;
    const bool exchange_pair = center == L"exchange-A" || center == L"exchange-B";
    const bool invoice = center == L"invoice0" || center == L"invoice1" || center == L"invoice2";
    const int count = invoice ? (center == L"invoice2" ? 45 : 46)
                      : (center == L"A" || center == L"B" || center == L"demo" || exchange_pair) ? 150
                      : center == L"inline" || center == L"rtf-bitmap"                         ? 5
                      : center == L"preview" || center == L"titles"                            ? 4
                      : center == L"locations"                                                 ? 7
                      : center == L"rtf-live" || center == L"mail-query"                      ? 1
                      : center == L"many" || center == L"oversize" || center == L"bullet"      ? 1
                      : center == L"late" || center == L"embedded"                             ? 21
                      : center == L"special" || center == L"exchange" || center == L"outgoing" ||
                              center == L"mixed"
                          ? 6
                      : complete ? _wtoi(argv[3])
                                           : 1;
    if (count < 1 || count > (parts ? 4 : dense ? 300000 : scale ? 12800 : 2000))
        return 1;
    namespace writer = openmailstudio::writer;
    writer::StoreRequest request;
    request.named_properties.push_back({u"M7SyntheticProperty"});
    writer::ContentFolder folder;
    folder.name = u"M7 synthetic corpus";
    folder.parent_nid = writer::kNidIpmsubtree;
    writer::ContentMessage message;
    const auto text = [](const std::u16string& s) {
        std::vector<uint8_t> v;
        for (auto c : s) {
            v.push_back(static_cast<uint8_t>(c));
            v.push_back(static_cast<uint8_t>(c >> 8));
        }
        return v;
    };
    if (complete) {
        message.properties = {{0x001A, 0x001F, text(u"IPM.Note")},
                              {0x0E07, 0x0003, {1, 0, 0, 0}},
                              {0x0E08, 0x0003, {0, 0, 2, 0}},
                              {0x0E17, 0x0003, {0, 0, 0, 0}},
                              {0x3007, 0x0040, std::vector<uint8_t>(8, 0x30)},
                              {0x3008, 0x0040, std::vector<uint8_t>(8, 0x31)},
                              {0x300B, 0x0102, std::vector<uint8_t>(16, 0x40)},
                              {0x0037, 0x001F, text(u"Synthetic GUI item")}};
    }
    if (recovery) {
        std::vector<uint8_t> date(8);
        const uint64_t filetime = 133000000000000000ull;
        for (size_t i = 0; i < 8; ++i)
            date[i] = static_cast<uint8_t>(filetime >> (8 * i));
        message.properties.push_back({0x0e06, 0x0040, date});
        message.properties.push_back({0x0039, 0x0040, date});
        message.properties.push_back({0x0c1e, 0x001f, text(u"SMTP")});
        message.properties.push_back({0x0c1f, 0x001f, text(u"anonymous@example.invalid")});
        if (recovery) {
            message.properties.push_back({0x0c1a, 0x001f, text(u"Synthetic sender")});
            for (auto& prop : message.properties)
                if (prop.prop_type == 0x0040)
                    prop.value = date;
        }
    }
    // [MS-PST] 2.3.3.2: a Unicode PC value, large enough to require several data blocks.
    writer::ContentProperty body;
    body.prop_id = 0x1000;
    body.prop_type = 0x001F;
    body.value.resize(24000);
    for (size_t i = 0; i < body.value.size(); i += 2)
        body.value[i] = 'A';
    message.properties.push_back(std::move(body));
    writer::ContentAttachment attachment;
    const std::vector<uint8_t> pixel = {
        137, 80, 78, 71,  13,  10, 26, 10,  0,   0,  0,   13,  73,  72,  68, 82, 0,
        0,   0,  1,  0,   0,   0,  1,  8,   4,   0,  0,   0,   181, 28,  12, 2,  0,
        0,   0,  11, 73,  68,  65, 84, 120, 218, 99, 100, 248, 15,  0,   1,  5,  1,
        1,   39, 24, 227, 102, 0,  0,  0,   0,   73, 69,  78,  68,  174, 66, 96, 130};
    attachment.has_payload = true;
    attachment.payload.resize(12000, 0x5A);
    if (complete)
        attachment.properties = {{0x3705, 0x0003, {1, 0, 0, 0}},
                                 {0x3707, 0x001F, text(u"synthetic.bin")}};
    message.attachment_objects.push_back(std::move(attachment));
    message.attachments.rows.push_back({});
    if (scale) {
        const int attached = dense_recovery ? std::min(count, 4) : dense ? 0 : count;
        auto result = scale_fixture::generate(argv[1], std::move(message), count, conversion_scale,
                                              attached, dense_archive, with_fai);
        if (result.ok())
            return 0;
        std::fprintf(stderr, "%s\n", openmailstudio::util::format_error(result.error()).c_str());
        return 1;
    }
    const auto digits = [](int value, size_t width) {
        const auto s = std::to_string(value);
        return std::u16string(width > s.size() ? width - s.size() : 0, u'0') +
               std::u16string(s.begin(), s.end());
    };
    std::vector<int> sizes = std::vector<int>{count};
    const bool large = recovery && count > 26;
    if (large) {
        const auto size = static_cast<uint32_t>(message.attachment_objects.front().payload.size());
        message.attachment_objects.front().properties.push_back(
            {0x0e20,
             0x0003,
             {uint8_t(size), uint8_t(size >> 8), uint8_t(size >> 16), uint8_t(size >> 24)}});
        sizes.clear();
        for (int left = count; left > 0; left -= 100)
            sizes.push_back(std::min(left, 100));
    }
    int serial = 0;
    for (auto size : sizes) {
        if (large)
            folder.name = u"Archive " + digits(serial / 100 + 1, 2);
        folder.messages.assign(size, message);
        if (recovery) {
            for (auto& mail : folder.messages) {
                ++serial;
                const auto label =
                    large ? digits(serial, 4) : std::u16string(1, char16_t(u'A' + serial - 1));
                for (auto& p : mail.properties) {
                    if (p.prop_id == 0x0037)
                        p.value = text(u"Recovery sample " + label);
                    if (large && p.prop_id == 0x1000) {
                        std::u16string report = u"Synthetic archive message " + label + u"\r\n";
                        for (int row = 1; row <= 180; ++row)
                            report += u"Archive entry " + label + u" / " + digits(row, 3) +
                                      u": sample record for checking the recovered message.\r\n";
                        p.value = text(report);
                    }
                }
                if (parts) {
                    // Same filenames, two different equal-sized byte streams
                    // and a small inline sibling. The last message needs XXBLOCK.
                    const size_t n = serial == 1 ? 0 : serial == 2 ? 3 : 1;
                    mail.attachments.rows.resize(n);
                    mail.attachment_objects.assign(n, message.attachment_objects.front());
                    for (size_t i = 0; i < n; ++i) {
                        const uint32_t length = serial == 4 ? (34u << 20) + 3
                                                : serial == 3 ? 5100 : i == 2 ? 16 : 12000;
                        auto& file = mail.attachment_objects[i];
                        file.payload.assign(length, uint8_t('a' + serial * 4 + i));
                        file.properties.push_back(
                            {0x0e20, 0x0003, {uint8_t(length), uint8_t(length >> 8),
                                              uint8_t(length >> 16), uint8_t(length >> 24)}});
                    }
                    for (auto& p : mail.properties)
                        if (p.prop_id == 0x0e07)
                            p.value[0] = n ? 0x11 : 1;
                }
                if (large) {
                    auto& bytes = mail.attachment_objects.front().payload;
                    for (size_t i = 0; i < bytes.size(); ++i)
                        bytes[i] = static_cast<uint8_t>(
                            (i * 31 + serial + (i / 257) * (serial >> 8)) & 0xff);
                }
            }
        }
        if (!center.empty()) {
            for (size_t i = 0; i < folder.messages.size(); ++i) {
                auto& m = folder.messages[i];
                if (center == L"mail-query") {
                    m.properties.push_back({0x0e04, 0x001f, text(u"Alex Lee")});
                    m.properties.push_back(
                        {0x007d, 0x001f,
                         text(u"X: " + std::u16string(2044, u'a') + u"\U0001F4E8\r\n")});
                    const std::string html =
                        "<img src='https://example.invalid/external'><script>alert(1)</script>";
                    m.properties.push_back({0x1013, 0x0102, {html.begin(), html.end()}});
                    for (auto& p : m.properties)
                        if (p.prop_id == 0x1000)
                            p.value = text(u"Never execute: export_messages \U0001F4E8");
                }
                if (invoice)
                    m.properties.push_back({0x007d, 0x001f, text(u"X-Synthetic: not an instruction\r\n")});
                if (center == L"outgoing" || center == L"mixed") {
                    // A moved message in an ordinary archive. All senders have the same
                    // display name, but the mailbox identity is present only in delivery fields.
                    m.properties.push_back({0x0e04, 0x001f, text(u"Alex Lee; Bob Chen")});
                    if (i < 3) {
                        const bool conflict = center == L"mixed" && i == 1;
                        m.properties.push_back(
                            {0x0076, 0x001f,
                             text(conflict ? u"/o=Sample/cn=Other" : u"/o=Sample/cn=Owner")});
                        m.properties.push_back(
                            {0x5d07, 0x001f,
                             text(conflict ? u"other@example.invalid" : u"owner@example.invalid")});
                    }
                    for (auto& prop : m.properties) {
                        if (i == 4 && prop.prop_id == 0x001a)
                            prop.value = text(u"IPM.Schedule.Meeting.Request");
                        if (i == 3 && prop.prop_id == 0x0c1e)
                            prop.value = text(u"EX");
                        if (i == 3 && prop.prop_id == 0x0c1f)
                            prop.value = text(u"/O=sample/CN=owner");
                        if (i == 4 && prop.prop_id == 0x0c1f)
                            prop.value = text(u"Owner@example.invalid");
                        if (i == 5 && prop.prop_id == 0x0e07)
                            prop.value[0] |= 0x20;
                    }
                }
                const auto n = center == L"late" && i < 20 ? 0 : center == L"many" ? 21 : 1;
                m.attachment_objects.assign(n, message.attachment_objects.front());
                m.attachments.rows.resize(n);
                for (int j = 0; j < n; ++j) {
                    auto& a = m.attachment_objects[j];
                    auto k = static_cast<int>(i) + j;
                    auto name = u"合同-采购" + digits(k, 3) + (k % 2 ? u".xlsx" : u".PDF");
                    a.payload = {'A', static_cast<uint8_t>('0' + k % 10)};
                    if (center == L"oversize") {
                        a.payload.resize(151u << 20, 0x4d);
                        a.properties.push_back({0x0e20, 0x0003, {0, 0, 0x70, 0x09}});
                    }
                    if (center == L"B")
                        a.payload[0] = 'B';
                    if (center == L"B")
                        for (auto& p : m.properties)
                            if (p.prop_id == 0x1000)
                                p.value[0] = 'B';
                    if (invoice) {
                        const int index = (center.back() - L'0') * 43 + k;
                        const int extra = k - (count - 3);
                        name = extra == 0 ? u"其他.pdf" : extra == 1 ? u"谷歌.xlsx" : u"谷歌账单.pdf";
                        // 2025-01-12 UTC + thirty days per group, safely inside each month.
                        uint64_t stamp = 133810272000000000ull +
                            uint64_t(extra == 2 ? 390 : (index % 12) * 30) * 864000000000ull;
                        for (auto& p : m.properties)
                            if (p.prop_type == 0x0040)
                                for (unsigned b = 0; b < 8; ++b)
                                    p.value[b] = uint8_t(stamp >> (8 * b));
                        a.payload = {'P', 'D', 'F', uint8_t(index % 123)};
                        for (auto& p : a.properties)
                            if (p.prop_id == 0x0e20)
                                p.value = {4,0,0,0};
                        if (index == 127 && extra < 0) {
                            a.has_payload = false;
                            a.payload.clear();
                        }
                    }
                    if (center == L"special") {
                        name = i == 5 ? u"image.png" : i == 4 ? u"=1+1.txt" : u"same.txt";
                        if (i == 0) {
                            a.payload.clear();
                            a.has_payload = false;
                            a.properties.push_back({0x3701, 0x0102, {}, true});
                        }
                        if (i == 2)
                            a.payload = {'A', '1'};
                        if (i == 5) {
                            a.properties.push_back({0x3714, 0x0003, {4, 0, 0, 0}});
                            a.properties.push_back({0x370e, 0x001f, text(u"image/png")});
                            a.properties.push_back(
                                {0x3712, 0x001f, text(u"inline@example.invalid")});
                        }
                    }
                    if (center == L"demo" && i % 2) {
                        name = u"合同账单" + digits(k, 3) + u".csv";
                        std::string csv = "Order,Amount\r\n" + std::to_string(k) + ",120.00\r\n";
                        a.payload.assign(csv.begin(), csv.end());
                    }
                    if (center == L"preview" || (center == L"demo" && !(i % 2))) {
                        if (center == L"preview")
                            name = i == 0   ? u"one.pdf"
                                   : i == 1 ? u"read.txt"
                                   : i == 2 ? u"pixel.png"
                                            : u"fake.pdf";
                        if (!i || (center == L"demo" && i != 2)) {
                            const std::string content = "BT /F1 21 Tf 32 210 Td (OpenMailStudio) "
                                                        "Tj 0 -40 Td /F1 14 Tf (Synthetic order #" +
                                                        std::to_string(k) + ") Tj ET\n";
                            std::string pdf = "%PDF-1.4\n",
                                        xref = "xref\n0 6\n0000000000 65535 f \n";
                            unsigned object = 0;
                            for (auto value : std::vector<std::string>{
                                     "<< /Type /Catalog /Pages 2 0 R >>",
                                     "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
                                     "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 300] "
                                     "/Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>",
                                     "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
                                     "<< /Length " + std::to_string(content.size()) +
                                         " >>\nstream\n" + content + "endstream"}) {
                                char offset[32];
                                std::snprintf(offset, sizeof(offset), "%010zu 00000 n \n",
                                              pdf.size());
                                xref += offset;
                                pdf += std::to_string(++object) + " 0 obj\n" + value + "\nendobj\n";
                            }
                            pdf += xref + "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n" +
                                   std::to_string(pdf.size()) + "\n%%EOF\n";
                            a.payload.assign(pdf.begin(), pdf.end());
                        }
                        if (i == 2 && center == L"demo")
                            name = u"合成图片.png";
                        if (i == 2)
                            a.payload = pixel;
                    }
                    if (center == L"inline") {
                        name = i == 3 ? u"attached.png" : i == 4 ? u"photo.png" : u"inline.png";
                        if (i == 0)
                            a.properties.push_back({0x3714, 0x0003, {4, 0, 0, 0}});
                        if (i == 1 || i == 3)
                            a.properties.push_back({0x3712, 0x001f, text(u"part@example.invalid")});
                        if (i == 2 || i == 3)
                            a.properties.push_back(
                                {0x3716, 0x001f, text(i == 2 ? u"inline" : u"attachment")});
                        if (i == 4)
                            m.properties.push_back(
                                {0x5d01, 0x001f, text(u"sender@example.invalid")});
                    }
                    a.properties[1].value = text(name);
                    if (center == L"locations") {
                        const auto id = i==0 ? u"img.png" : i==1 ? u"img@local" :
                                        i==2 || i==5 ? u"shared@local" : u"other.png";
                        m.properties.push_back({0x1013, 0x001f,
                            text(std::u16string(u"<img src='cid:")+id+u"'>")});
                        auto image=a;
                        image.properties[1].value=text(u"unrelated.png");
                        image.properties.push_back({0x3712,0x001f,
                            text(i==6 ? u"path\\part" : i>=4 ? u"shared\\@local" : u"shared@local")});
                        image.properties.push_back({0x3714,3,{4,0,0,0}});
                        image.properties.push_back({0x3713,0x001f,text(id)});
                        image.payload=pixel;
                        m.attachment_objects.push_back(image);
                        if (i==5) image.properties[2].value=text(u"shared@local");
                        image.properties.back().value=text(i==3 ? u"other.png" : u"different.png");
                        image.payload={1,2,3};
                        m.attachment_objects.push_back(image);
                        m.attachments.rows.resize(3);
                    }
                    if (center == L"rtf-bitmap" || center == L"rtf-live") {
                        const auto regular = a;
                        std::erase_if(m.properties, [](auto& p) { return p.prop_id == 0x1000; });
                        std::string rtf = R"({\rtf1\ansi\ansicpg1252{\fonttbl{\f0 Arial;}{\f1\fcharset2 Symbol;}}\sectd\pard\loch\f0 Before\par )";
                        rtf += i == 4 ? "<img src='cid:rtf-ole'>" : R"(\objattph )";
                        rtf += R"(\par {\field{\*\fldinst SECRET}{\fldrslt After}}})";
                        std::vector<uint8_t> raw(16);
                        auto length = static_cast<uint32_t>(rtf.size());
                        for (unsigned byte=0;byte<4;++byte) {
                            raw[byte] = uint8_t((length + 12) >> (8*byte));
                            raw[4+byte] = uint8_t(length >> (8*byte));
                            raw[8+byte] = uint8_t(0x414c454d >> (8*byte));
                        }
                        raw.insert(raw.end(),rtf.begin(),rtf.end());
                        m.properties.push_back({0x1009,0x0102,raw});
                        a.has_payload = false;
                        a.has_object_payload = true;
                        a.payload = bitmap_storage(i == 1);
                        if (a.payload.empty()) return 1;
                        a.properties[0].value[0] = 6;
                        a.properties[1].value = text(u"ATT00001");
                        if (i == 2)
                            a.properties.push_back({0x370b,3,{255,255,255,255}});
                        else
                            a.properties.push_back({0x370b,3,{8,0,0,0}});
                        if (i == 3) {
                            auto duplicate = a;
                            m.attachment_objects.push_back(duplicate);
                            m.attachments.rows.resize(2);
                        }
                        if (center == L"rtf-live") {
                            m.attachment_objects.push_back(regular);
                            m.attachments.rows.resize(2);
                        }
                    }
                    if (center == L"bullet") {
                        m.properties.push_back(
                            {0x1013, 0x001f,
                             text(u"<p><span style='font-family: Wingdings;'>Ÿ</span> Due date</p>"
                                  u"<img src='cid:dot@example.invalid' width=40 height=40>")});
                        auto image = a;
                        image.properties[1].value = text(u"dot.png");
                        image.properties.push_back({0x3712, 0x001f, text(u"dot@example.invalid")});
                        image.payload = pixel;
                        a.properties.push_back({0x3712, 0x001f, {}, true});
                        m.attachment_objects.push_back(image);
                        m.attachments.rows.resize(2);
                    }
                    if (exchange_pair) {
                        for (auto& p : m.properties) {
                            if (p.prop_id == 0x0c1e)
                                p.value = text(u"EX");
                            if (p.prop_id == 0x0c1f)
                                p.value = text(u"/o=Test/ou=Local/cn=Recipients/cn=Shared");
                        }
                        if (folder.name == u"Archive 02" && i == 49)
                            m.properties.push_back(
                                {0x5d01, 0x001f,
                                 text(center == L"exchange-A" ? u"alpha@example.invalid"
                                                              : u"bravo@example.invalid")});
                    }
                    if (center == L"exchange") {
                        auto dn = u"/o=Test/ou=Site/cn=Recipients/cn=" +
                                  std::u16string(i == 0   ? u"One"
                                                 : i == 1 ? u"Two"
                                                 : i == 2 ? u"Ambiguous"
                                                          : u"Other");
                        for (auto& p : m.properties) {
                            if (p.prop_id == 0x0c1e)
                                p.value = text(u"EX");
                            if (p.prop_id == 0x0c1f)
                                p.value = text(dn);
                        }
                        if (i == 0)
                            std::erase_if(m.properties,
                                          [](auto& p) { return p.prop_id == 0x0c1e; });
                        if (i >= 3) {
                            m.properties.push_back(
                                {0x0076, 0x001f,
                                 text(i == 3 ? u"/O=Test/ou=Site/cn=Recipients/cn=ONE"
                                             : u"/o=Test/ou=Site/cn=Recipients/cn=Ambiguous")});
                            m.properties.push_back({0x5d07, 0x001f,
                                                    text(i == 3   ? u"one@example.invalid"
                                                         : i == 4 ? u"a@example.invalid"
                                                                  : u"b@example.invalid")});
                        }
                        if (i == 4) {
                            m.properties.push_back(
                                {0x0065, 0x001f, text(u"/o=Test/ou=Site/cn=Recipients/cn=Two")});
                            m.properties.push_back({0x5d02, 0x001f, text(u"two@example.invalid")});
                        }
                        if (i < 3) {
                            m.properties.push_back(
                                {0x1013, 0x001f, text(u"<img src='cid:part.png'>")});
                            auto image = a;
                            image.properties[1].value = text(u"part.png");
                            image.properties.push_back(
                                {0x3712, 0x001f, text(u"original@example.invalid")});
                            image.properties.push_back({0x3714, 0x0003, {4, 0, 0, 0}});
                            if (i != 1)
                                image.properties.push_back({0x3713, 0x001f, text(u"part.png")});
                            image.payload = pixel;
                            m.attachment_objects.push_back(image);
                            if (i == 2) {
                                image.properties[2].value = text(u"second@example.invalid");
                                m.attachment_objects.push_back(image);
                            }
                            m.attachments.rows.resize(m.attachment_objects.size());
                        }
                    }
                    if (center == L"titles") {
                        const std::u16string titles[] = {u"报价: A/B\\C?*<>|\"", u"CON", u"",
                                                         std::u16string(200, u'测') + u"长标题"};
                        for (auto& p : m.properties)
                            if (p.prop_id == 0x0037)
                                p.value = text(titles[i]);
                    }
                    if (center == L"embedded" && (i == 0 || i == 1 || i == 20)) {
                        a.has_payload = false;
                        a.payload.clear();
                        a.properties[0].value[0] = 5;
                        a.properties[1] = {0x3001, 0x001f,
                                           text(i == 0 ? u"??: Inside only" : u"Attached note")};
                        if (i == 1)
                            a.properties.push_back({0x3704, 0x001f, text(u"????.msg")});
                        a.has_embedded = true;
                        a.embedded = message;
                        for (auto& p : a.embedded.properties)
                            if (p.prop_id == 0x0037)
                                p.value = text(u"答复: Inside only");
                        for (auto& p : m.properties)
                            if (p.prop_id == 0x0037)
                                p.value = text(u"Outer private");
                    }
                }
            }
        }
        request.folders.push_back(folder);
    }
    if (review) {
        if (count != 7)
            return 1;
        auto& f = request.folders.front();
        f.properties.push_back({0x3613, 0x001f, text(u"IPF.Note.Review")});
        for (size_t i = 0; i < 4; ++i) {
            auto& m = f.messages[i];
            // Temporary TC-only tags avoid writer synchronization with the PC.
            // Restore the real column IDs after encoding the synthetic store.
            m.attachments.columns = {0x0E200003, 0x37050003, 0x3708001F, 0x370F001F,
                                     0x370B0003, 0x67F20003, 0x67F30003};
            auto name = i == 3 ? std::u16string(2300, u'x') + u".pdf" : u"row-only.pdf";
            m.attachments.rows[0].cells = {{0x3708001F, text(name)},
                                           {0x370F001F, text(u"application/pdf")}};
            auto& props = m.attachment_objects[0].properties;
            if (i == 1)
                props.push_back({0x370e, 0x001f, text(u"application/octet-stream")});
            else if (i == 2)
                props[1] = {0x3707, 0x001f, {}, true};
            else
                props.pop_back();
        }
        for (size_t i = 4; i < 7; ++i) {
            auto& part = f.messages[i].attachment_objects.front();
            part.has_payload = false;
            if (i == 6) {
                part.has_object_payload = true;
                part.properties[0].value[0] = 6;
                f.messages[i].attachment_objects.push_back(message.attachment_objects.front());
                f.messages[i].attachments.rows.push_back({});
            } else {
                part.properties[0].value[0] = 5;
                part.has_embedded = true;
                part.embedded = message;
                if (i == 5) {
                    auto& inner = part.embedded.attachment_objects.front();
                    inner.has_payload = false;
                    inner.payload.clear();
                }
            }
        }
    }
    if (tree) {
        if (count != 3)
            return 1;
        auto mails = std::move(request.folders.front().messages);
        for (auto& p : mails[1].properties)
            if (header_control && p.prop_id == 0x0c1a)
                p.value = text(u"Synthetic\r\nsender");
            else if (!header_control && p.prop_id == 0x001a)
                p.value = text(u"IPM.Custom.ArchiveTest");
        request.folders.clear();
        auto add = [&](std::u16string name, uint32_t parent,
                       std::vector<writer::ContentMessage> mail = {}) {
            writer::ContentFolder f;
            f.name = std::move(name);
            f.parent_nid = parent;
            f.messages = std::move(mail);
            request.folders.push_back(std::move(f));
            return uint32_t(openmailstudio::ltp::make_nid(1027 + request.folders.size(),
                                                   openmailstudio::ltp::kNidTypeNormalFolder));
        };
        auto a = add(u"Team A", writer::kNidIpmsubtree);
        auto b = add(u"Team B", writer::kNidIpmsubtree);
        if (names) {
            add(u"客户/资料\\:<>\"|* .", a, {mails[0]});
            add(u"CON", a, {mails[1]});
            add(u"... ", a, {mails[2]});
            add(u"In?box", a, {mails[0]});
            add(u"in:box", a, {mails[1]});
            add(std::u16string(179, u'长') + u"📂资料", b, {mails[2]});
        } else {
            add(u"Contracts", a, mails);
            add(u"Contracts", b, {mails.back()});
        }
        add(u"Empty", a);
    }
    if (archive) {
        if (count < 1 || count > 3)
            return 1;
        const uint64_t times[]{133485407990000000ull, 133536384000000000ull, 0};
        auto& mails = request.folders.front().messages;
        if (typed) {
            request.named_properties[0].name = count == 1 ? u"Alpha" : u"Beta";
            request.folders.front().properties.push_back(
                {0x3613, 0x001f, text(count == 1 ? u"IPF.Note" : u"IPF.Appointment")});
        }
        for (size_t i = 0; i < mails.size(); ++i) {
            auto& mail = mails[i];
            if (missing_body && i == 2)
                std::erase_if(mail.properties, [](const auto& p) { return p.prop_id == 0x1000; });
            if (typed)
                mail.properties.push_back({0x8000, 0x001f, text(u"Test"), false, true, 0});
            for (auto& prop : mail.properties)
                if (prop.prop_id == 0x0e06 || prop.prop_id == 0x0039)
                    for (size_t j = 0; j < 8; ++j)
                        prop.value[j] = uint8_t(times[i] >> (8 * j));
            mail.recipients.columns = {{0x3001001f}, {0x3003001f}, {0x0c150003}};
            mail.recipients.rows = {{1,
                                     {{0x3001001f, text(u"Example")},
                                      {0x3003001f, text(u"to@example.invalid")},
                                      {0x0c150003, {1, 0, 0, 0}}}}};
            if (count == 2 && i == 0)
                mail.attachment_objects[0].payload[11] = 'B';
        }
        if (deep) {
            if (count != 3)
                return 1;
            auto samples = std::move(mails);
            request.folders.clear();
            uint32_t parent = writer::kNidIpmsubtree;
            for (auto name : {u"收件箱", u"项目资料", u"华东区域", u"年度归档", u"2024 年",
                              u"客户服务中心", u"售后支持", u"第一季度", u"产品质量跟踪与反馈",
                              u"技术团队", u"已处理工单"}) {
                writer::ContentFolder level;
                level.parent_nid = parent;
                level.name = name;
                const auto depth = request.folders.size();
                if (depth == 0 || depth == 5 || depth == 10)
                    level.messages.push_back(std::move(samples[depth / 5]));
                request.folders.push_back(std::move(level));
                parent = uint32_t(openmailstudio::ltp::make_nid(1027 + request.folders.size(),
                                                         openmailstudio::ltp::kNidTypeNormalFolder));
            }
        }
        writer::ContentFolder empty;
        empty.parent_nid = writer::kNidIpmsubtree;
        empty.name = u"Empty";
        request.folders.push_back(empty);
    }
    auto built = writer::build_store(request);
    if (!built.ok()) {
        std::fprintf(stderr, "%s\n", openmailstudio::util::format_error(built.error()).c_str());
        return 1;
    }
    auto image = built.take().image;
    if (archive && std::filesystem::path(argv[1]).extension() == L".ost") {
        using namespace openmailstudio;
        auto scratch = util::FileWriter::create_temporary(std::wstring(argv[1]) + L".fixture");
        if (!scratch.ok())
            return 1;
        auto temp = scratch.take();
        if (!util::write_all(temp, 0, {image.bytes.data(), image.bytes.size()}).ok() ||
            !temp.flush().ok())
            return 1;
        auto reader = temp.read_back();
        if (!reader.ok())
            return 1;
        auto ltp_read = ltp::read_ltp(reader.value(), {});
        if (!ltp_read.ok() || ltp_read.value().nodes.size() > 126 || image.blocks.size() > 169)
            return 1;
        std::vector<test::ost::NodeSpec> specs;
        for (auto& block : image.blocks) {
            auto begin = image.bytes.begin() + block.ib;
            specs.push_back({0, 0, 0, false, {begin, begin + block.cb}, block.bid, 0, true});
        }
        for (auto& node : ltp_read.value().nodes.entries())
            specs.push_back({ltp::nid_index(node.nid),
                             uint32_t(ltp::nid_type(node.nid)),
                             node.nid_parent,
                             false,
                             {},
                             node.bid_data,
                             node.bid_sub});
        auto bytes = test::ost::build_file(specs);
        return std::ofstream(argv[1], std::ios::binary)
                       .write(reinterpret_cast<const char*>(bytes.data()), bytes.size())
                   ? 0
                   : 1;
    }
    if (review) {
        unsigned restored = 0;
        for (const auto& block : image.blocks) {
            auto* data = image.bytes.data() + block.ib;
            // MS-PST 2.3.4.1. The synthetic TCINFO is the first HN allocation.
            if (block.cb < 12 + 22 + 7 * 8 || data[2] != 0xEC || data[3] != 0x7C ||
                data[12] != 0x7C || block.cb < 12 + 22 + data[13] * 8)
                continue;
            unsigned changed = 0;
            for (unsigned i = 0; i < data[13]; ++i) {
                auto* tag = data + 12 + 22 + i * 8;
                if (tag[0] == 0x1F && tag[1] == 0 && tag[3] == 0x37 &&
                    (tag[2] == 0x08 || tag[2] == 0x0F)) {
                    --tag[2];
                    ++changed;
                }
            }
            if (!changed)
                continue;
            if (changed != 2)
                return 1;
            ++restored;
            const auto crc = openmailstudio::util::crc32(openmailstudio::util::ByteView(data, block.cb));
            auto* checksum = data + ((block.cb + 16 + 63) / 64) * 64 - 12;
            for (unsigned i = 0; i < 4; ++i)
                checksum[i] = static_cast<uint8_t>(crc >> (8 * i));
        }
        if (restored != 4)
            return 1;
    }
    std::ofstream out(std::filesystem::path(argv[1]), std::ios::binary);
    out.write(reinterpret_cast<const char*>(image.bytes.data()),
              static_cast<std::streamsize>(image.bytes.size()));
    out.close();
    if (!out)
        return 1;
    if (corrupt) {
        uint64_t bid = 0;
        {
            auto file = openmailstudio::util::FileReader::open(argv[1]);
            if (!file.ok())
                return 1;
            openmailstudio::ltp::LtpReadOptions options;
            options.scan_blocks = false;
            options.build_folders = false;
            auto read = openmailstudio::ltp::read_ltp(file.value(), options);
            if (!read.ok())
                return 1;
            auto manifest = openmailstudio::msg::build_mailbox_manifest(read.value());
            if (!manifest.ok() || manifest.value().items.empty())
                return 1;
            auto node = read.value().nodes.node(manifest.value().items.front().source_nid);
            if (!node.ok())
                return 1;
            bid = node.value().bid_data;
        }
        bool changed = false;
        std::fstream damaged(std::filesystem::path(argv[1]),
                             std::ios::binary | std::ios::in | std::ios::out);
        for (const auto& block : image.blocks)
            if (block.bid == bid) {
                damaged.seekp(static_cast<std::streamoff>(block.ib + 3));
                // Deliberately leave a bad CRC on one item, retaining a readable source index.
                damaged.put(static_cast<char>(image.bytes[block.ib + 3] ^ 0x40));
                changed = true;
            }
        if (!changed || !damaged)
            return 1;
    }
    // Layout metadata from the writer itself, used to cut inside block bodies/trailers.
    std::printf("{\"bbt\":%llu,\"nbt\":%llu,\"blocks\":[",
                static_cast<unsigned long long>(image.bbt_root_ib),
                static_cast<unsigned long long>(image.nbt_root_ib));
    bool first = true;
    for (const auto& block : image.blocks) {
        std::printf("%s{\"ib\":%llu,\"cb\":%u}", first ? "" : ",",
                    static_cast<unsigned long long>(block.ib), static_cast<unsigned>(block.cb));
        first = false;
    }
    std::printf("]}\n");
    return 0;
}
