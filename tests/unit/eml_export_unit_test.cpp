#include <algorithm>
#include <deque>
#include <filesystem>
#include <fstream>
#define NOMINMAX
#include <windows.h>
#undef small

#include "openmailstudio/msg/message_export.h"

#include "test_support.h"

namespace msg = openmailstudio::msg;
namespace util = openmailstudio::util;
msg::SubsetValue value(uint16_t id, uint16_t type, std::vector<uint8_t> bytes) {
    msg::SubsetValue v;
    v.prop_id = id;
    v.prop_type = type;
    v.tag = uint32_t(id) << 16 | type;
    v.readable = true;
    v.bytes = std::move(bytes);
    return v;
}
msg::SubsetValue text(uint16_t id, std::u16string s) {
    std::vector<uint8_t> bytes;
    for (auto c : s) {
        bytes.push_back(uint8_t(c));
        bytes.push_back(uint8_t(c >> 8));
    }
    return value(id, 0x001f, std::move(bytes));
}
msg::SubsetValue named(msg::SubsetValue v, uint32_t lid, bool meeting = false) {
    v.named = v.name_resolved = v.guid_resolved = true;
    v.numeric_name = lid;
    v.guid = meeting
                 ? std::vector<uint8_t>{0x90, 0xda, 0xd8, 0x6e, 0x0b, 0x45, 0x1b, 0x10,
                                        0x98, 0xda, 0,    0xaa, 0,    0x3f, 0x13, 5}
                 : std::vector<uint8_t>{2, 0x20, 6, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
    return v;
}
msg::MessageExportView mail() {
    msg::MessageExportView v;
    msg::SubsetMessage m;
    m.pc_read = m.subnodes_complete = m.recipient_table = m.recipient_table_read = true;
    uint64_t date = 133000000000000000;
    std::vector<uint8_t> time(8);
    for (unsigned i = 0; i < 8; ++i)
        time[i] = uint8_t(date >> (i * 8));
    m.values = {text(0x001a, u"IPM.Note"), text(0x0037, u"unit"),
                text(0x5d01, u"sender@example.invalid"), value(0x0039, 0x0040, time),
                text(0x1000, u"body")};
    v.raw.messages.push_back(std::move(m));
    return v;
}
// Keep independent, mutable message fixtures off the test runner's stack.
struct MailFixtures {
    std::deque<msg::MessageExportView> values;
    msg::MessageExportView& create() {
        values.push_back(mail());
        return values.back();
    }
    msg::MessageExportView& copy(const msg::MessageExportView& source) {
        values.push_back(source);
        return values.back();
    }
};
struct Pattern final : util::ByteSource {
    mutable size_t largest = 0;
    uint64_t length = 128 * 1024 * 1024, fail_at = UINT64_MAX;
    uint64_t size() const override { return length; }
    util::Status read_at(uint64_t offset, uint8_t* data, size_t count) const override {
        largest = std::max(largest, count);
        if (offset >= fail_at)
            return util::make_error(util::ErrorKind::kIo, "synthetic.read", offset);
        std::fill(data, data + count, uint8_t(0x42));
        return {};
    }
};
void attachment(msg::MessageExportView& view, std::shared_ptr<Pattern> source) {
    msg::SubsetAttachment a;
    a.pc_read = a.payload_read = true;
    a.values = {value(0x3705, 0x0003, {1, 0, 0, 0}), text(0x3707, u"file.bin"),
                value(0x3701, 0x0102, {})};
    a.values.back().source = source;
    view.raw.messages[0].attachments.push_back(std::move(a));
}
void nested_content_limit(bool embedded_first, bool over_limit) {
    auto outer = mail();
    auto inner = mail();
    auto object = std::make_shared<Pattern>();
    object->length = msg::kExportContentBytes - 1;
    msg::SubsetAttachment ole;
    ole.pc_read = ole.object_form = ole.object_data_read = ole.payload_read = true;
    ole.values = {value(0x3705, 3, {6, 0, 0, 0}), text(0x3707, u"file.ole")};
    ole.object_source = object;
    auto small_file = std::make_shared<Pattern>();
    small_file->length = over_limit ? 2 : 1;
    attachment(inner, small_file);
    msg::SubsetAttachment nested;
    nested.pc_read = nested.object_form = nested.embedded_read = true;
    nested.values = {value(0x3705, 3, {5, 0, 0, 0}), text(0x3707, u"nested.eml")};
    nested.embedded = std::move(inner.raw.messages.front());
    auto& files = outer.raw.messages.front().attachments;
    files.push_back(std::move(ole));
    files.push_back(std::move(nested));
    if (embedded_first)
        std::reverse(files.begin(), files.end());
    // Stop at the first byte so the boundary case never streams a GiB.
    bool started = false;
    auto result = msg::serialize_eml(outer, [&](util::ByteView) -> util::Status {
        started = true;
        return util::make_error(util::ErrorKind::kIo, "synthetic.stop", 0);
    });
    TEST_CHECK(!result.ok() && result.error().field ==
                                   (over_limit ? "eml_export.content_limit" : "synthetic.stop"));
    TEST_CHECK(started == !over_limit);
    TEST_CHECK(!object->largest && !small_file->largest);
}
DWORD WINAPI nested_export(void* data) {
    const auto& view = *static_cast<const msg::MessageExportView*>(data);
    auto sink = [](util::ByteView) { return util::Status{}; };
    return msg::serialize_eml(view, sink).ok() ? 0 : 1;
}
int main(int argc, char** argv) {
    for (bool embedded_first : {false, true}) {
        nested_content_limit(embedded_first, false);
        nested_content_limit(embedded_first, true);
    }
    MailFixtures fixtures;
    auto sink = [](util::ByteView) { return util::Status{}; };
    // The production reader allows four embedded messages. Each attached message
    // adds both a multipart container and message/rfc822 to the serializer's walk.
    auto& deep = fixtures.create();
    for (unsigned depth = 0; depth < 4; ++depth) {
        auto& parent = fixtures.create();
        msg::SubsetAttachment file;
        file.pc_read = file.object_form = file.embedded_read = true;
        file.values = {value(0x3705, 3, {5, 0, 0, 0}), text(0x3707, u"nested.eml")};
        file.embedded = std::move(deep.raw.messages.front());
        parent.raw.messages.front().attachments.push_back(std::move(file));
        deep = std::move(parent);
    }
    auto thread = CreateThread(nullptr, 1024 * 1024, nested_export, &deep,
                               STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    TEST_CHECK(thread != nullptr);
    if (thread) {
        TEST_CHECK(WaitForSingleObject(thread, 30000) == WAIT_OBJECT_0);
        DWORD code = 1;
        TEST_CHECK(GetExitCodeThread(thread, &code) && code == 0);
        CloseHandle(thread);
    }
    auto& too_deep = fixtures.create();
    msg::SubsetAttachment fifth;
    fifth.pc_read = fifth.object_form = fifth.embedded_read = true;
    fifth.values = {value(0x3705, 3, {5, 0, 0, 0}), text(0x3707, u"nested.eml")};
    fifth.embedded = std::move(deep.raw.messages.front());
    too_deep.raw.messages.front().attachments.push_back(std::move(fifth));
    bool wrote = false;
    auto limit = msg::serialize_eml(too_deep, [&](util::ByteView) {
        wrote = true;
        return util::Status{};
    });
    TEST_CHECK(!limit.ok() && limit.error().field == "eml_export.content_limit" && !wrote);
    auto& named_file = fixtures.create();
    auto name_payload = std::make_shared<Pattern>();
    name_payload->length = 1;
    attachment(named_file, name_payload);
    auto& filename_value = named_file.raw.messages.front().attachments.front().values[1];
    // A four-byte scalar crosses the 15-byte continuation boundary intact.
    filename_value = text(0x3707, u"12345678901234\U0001f600.txt");
    std::string filename_wire;
    TEST_CHECK(msg::serialize_eml(named_file, [&](util::ByteView bytes) {
                   filename_wire.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                   return util::Status{};
               }).ok());
    TEST_CHECK(filename_wire.find("filename*1*=%F0%9F%98%80%2E%74%78%74") != filename_wire.npos);
    filename_value = value(0x3707, 0x001e, std::vector<uint8_t>(32, 0x80));
    const auto invalid_name = msg::serialize_eml(named_file, sink);
    TEST_CHECK(!invalid_name.ok() && invalid_name.error().field == "eml_export.charset");
    // MS-PST 2.5.3.1.1.1: two Subject metadata characters are not header text.
    auto& prefixed = fixtures.create();
    prefixed.raw.messages[0].values[1] = text(0x0037, u"\x0001\x0005RE: Unit");
    std::string serialized;
    auto collect = [&](util::ByteView data) {
        serialized.append(reinterpret_cast<const char*>(data.data()), data.size());
        return util::Status{};
    };
    auto fixture = [&](const char* name) {
        if (argc < 2)
            return;
        std::filesystem::create_directories(argv[1]);
        std::ofstream out(std::filesystem::path(argv[1]) / name, std::ios::binary);
        out.write(serialized.data(), serialized.size());
        TEST_CHECK(bool(out));
    };
    TEST_CHECK(msg::serialize_eml(prefixed, collect).ok());
    TEST_CHECK(serialized.find("Subject: =?UTF-8?B?UkU6IFVuaXQ=?=") != serialized.npos);
    prefixed.raw.messages[0].values[1] =
        value(0x0037, 0x001e, {1, 5, 'R', 'E', ':', ' ', 'U', 'n', 'i', 't', 0});
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(prefixed, collect).ok());
    TEST_CHECK(serialized.find("Subject: =?UTF-8?B?UkU6IFVuaXQ=?=") != serialized.npos);
    auto& terminated = fixtures.create();
    for (auto& field : terminated.raw.messages[0].values) {
        if (field.prop_type == 0x001f) {
            field.bytes.push_back(0);
            field.bytes.push_back(0);
        }
    }
    TEST_CHECK(msg::serialize_eml(terminated, sink).ok());
    auto& legacy_html = fixtures.create();
    legacy_html.raw.messages[0].values.push_back(text(
        0x1013, u"<html><head><meta http-equiv='Content-Type' content='text/html; charset=gb2312'>"
                u"</head><body><p>\u4e2d\u6587</p></body></html>"));
    TEST_CHECK(msg::serialize_eml(legacy_html, sink).ok());
    auto& long_headers = fixtures.create();
    std::u16string folded = u"X-Synthetic-Trace: first";
    for (unsigned i = 0; i < 50; ++i)
        folded += u"\r\n\t" + std::u16string(75, u'a');
    // RFC 5322 2.1.1 / 2.2.3 limit physical lines, not unfolded field values.
    std::u16string token = u"X-Synthetic-Token: ";
    token.resize(998, u'b');
    auto trace = folded + u"\r\n" + token + u"\r\n";
    long_headers.raw.messages[0].values.push_back(text(0x007d, trace));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(long_headers, collect).ok());
    std::string expected_trace;
    for (auto c : trace)
        expected_trace += static_cast<char>(c);
    TEST_CHECK(serialized.find(expected_trace) != serialized.npos);
    auto& named_reply = fixtures.create();
    named_reply.raw.messages[0].values.push_back(
        text(0x007d, u"Reply-To: Synthetic Shipping <reply@example.invalid>\r\n"));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(named_reply, collect).ok());
    TEST_CHECK(serialized.find("Reply-To: Synthetic Shipping <reply@example.invalid>\r\n") !=
               serialized.npos);
    auto& quoted_word = fixtures.create();
    quoted_word.raw.messages[0].values.push_back(
        text(0x7d, u"Reply-To: \"=?UTF-8?B?U3ludGhldGlj?=\" <reply@example.invalid>\r\n"));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(quoted_word, collect).ok());
    TEST_CHECK(serialized.find("Reply-To: =?UTF-8?B?U3ludGhldGlj?= <reply@example.invalid>") !=
               serialized.npos);
    auto& plain_cid = fixtures.create();
    auto small = std::make_shared<Pattern>();
    small->length = 17;
    attachment(plain_cid, small);
    plain_cid.raw.messages[0].attachments[0].values.push_back(
        text(0x3712, u"file@example.invalid"));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(plain_cid, collect).ok());
    TEST_CHECK(serialized.find("Content-ID: <file@example.invalid>") != serialized.npos);
    TEST_CHECK(serialized.find("multipart/related") == serialized.npos);
    auto& optional = fixtures.create();
    auto absent_id = text(0x1042, u"");
    absent_id.absent = true;
    optional.raw.messages[0].values.push_back(absent_id);
    attachment(optional, small);
    auto absent_cid = text(0x3712, u"");
    absent_cid.absent = true;
    optional.raw.messages[0].attachments[0].values.push_back(absent_cid);
    TEST_CHECK(msg::serialize_eml(optional, sink).ok());
    optional.raw.messages[0].attachments[0].values.push_back(
        text(0x370e, u"application/vnd.example.sheet"));
    TEST_CHECK(msg::serialize_eml(optional, sink).ok());
    auto& duplicates = fixtures.create();
    attachment(duplicates, small);
    attachment(duplicates, small);
    for (auto& a : duplicates.raw.messages[0].attachments)
        a.values.push_back(text(0x3712, u"duplicate@example.invalid"));
    TEST_CHECK(msg::serialize_eml(duplicates, sink).ok());
    auto& iso = fixtures.create();
    iso.raw.messages[0].values.push_back(value(0x3fde, 0x0003, {0x2c, 0xc4, 0, 0}));
    std::string iso_html = "<p>\x1b$B\x46\x7c\x4b\x5c\x38\x6c\x1b(B</p>";
    iso.raw.messages[0].values.push_back(value(0x1013, 0x0102, {iso_html.begin(), iso_html.end()}));
    TEST_CHECK(msg::serialize_eml(iso, sink).ok());
    auto& tab_subject = fixtures.create();
    tab_subject.raw.messages[0].values[1] = text(0x0037, u"Synthetic\tSubject");
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(tab_subject, collect).ok());
    TEST_CHECK(serialized.find("U3ludGhldGljCVN1YmplY3Q=") != serialized.npos);
    TEST_CHECK(serialized.find("eml_export.subject_cleaned") == serialized.npos);
    {
        auto& repaired = fixtures.create();
        auto& sample = repaired.raw.messages.front();
        sample.values[1] = text(0x0037, u"\rReport\r\n\u4e2d\u6587\n");
        sample.values.push_back(text(0x0c1a, u"Eve\r\nBcc: test"));
        msg::SubsetRecipient recipient;
        recipient.values = {value(0x0c15, 3, {1, 0, 0, 0}),
                            text(0x39fe, u"bob@example.invalid"), text(0x3001, u"Bob\x7fSmith")};
        sample.recipients.push_back(recipient);
        attachment(repaired, name_payload);
        sample.attachments[0].values[1] = text(0x3707, u"a\r\nb.txt");
        std::vector<std::string> notes;
        serialized.clear();
        TEST_CHECK(msg::serialize_eml(repaired, collect, {}, &notes).ok());
        TEST_CHECK(notes.size() == 3);
        TEST_CHECK(serialized.find("Subject: =?UTF-8?B?UmVwb3J0IOS4reaWhw==?=") != serialized.npos);
        TEST_CHECK(serialized.find("From: =?UTF-8?B?RXZlIEJjYzogdGVzdA==?=") != serialized.npos);
        TEST_CHECK(serialized.find("\r\nBcc:") == serialized.npos);
        TEST_CHECK(serialized.find("To: =?UTF-8?B?Qm9iIFNtaXRo?=") != serialized.npos);
        TEST_CHECK(serialized.find("filename*0*=utf-8''%61%5F%62%2E%74%78%74") != serialized.npos);
        for (const auto* code : {"eml_export.subject_cleaned", "eml_export.display_name_cleaned",
                                 "eml_export.attachment_name_cleaned"})
            TEST_CHECK(std::find(notes.begin(), notes.end(), code) != notes.end());
        fixture("cleaned-headers.eml");
        auto& bad_address = fixtures.copy(repaired);
        bad_address.raw.messages[0].values[2] = text(0x5d01, u"a\r\nb@example.invalid");
        auto& bad_mime = fixtures.copy(repaired);
        bad_mime.raw.messages[0].attachments[0].values.push_back(text(0x370e, u"text/\nplain"));
        for (const auto* invalid : {&bad_address, &bad_mime}) {
            serialized.clear();
            auto result = msg::serialize_eml(*invalid, collect, {}, &notes);
            TEST_CHECK(!result.ok() && result.error().field == "eml_export.header_control");
            TEST_CHECK(serialized.empty() && notes.empty());
        }
    }
    auto& gb18030 = fixtures.create();
    gb18030.raw.messages[0].values.push_back(value(0x3fde, 3, {0x98, 0xd6, 0, 0}));
    // GB18030 U+4E2D and supplementary U+1F600 exercise two/four-byte sequences.
    std::string gb_html = "<p>\xd6\xd0\x94\x39\xfc\x36</p>";
    gb18030.raw.messages[0].values.push_back(
        value(0x1013, 0x0102, {gb_html.begin(), gb_html.end()}));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(gb18030, collect).ok());
    TEST_CHECK(serialized.find("PHA+5Lit8J+YgDwvcD4=") != serialized.npos);
    gb18030.raw.messages[0].values.back().bytes = {'<', 'p', '>', 0x94, 0x39, 0xfc};
    auto truncated_gb18030 = msg::serialize_eml(gb18030, sink);
    TEST_CHECK(!truncated_gb18030.ok() && truncated_gb18030.error().field == "eml_export.charset");
    auto& voicemail = fixtures.create();
    voicemail.raw.messages[0].values[0] = text(0x1a, u"IPM.Note.Microsoft.Voicemail.UM.CA");
    TEST_CHECK(msg::serialize_eml(voicemail, sink).ok());
    auto& located = fixtures.create();
    attachment(located, std::make_shared<Pattern>());
    located.raw.messages[0].attachments[0].values.push_back(text(0x3713, u"\u4e2d.png"));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(located, collect).ok());
    TEST_CHECK(serialized.find("Content-Location: %E4%B8%AD.png") != serialized.npos);
    auto& broken_transport = fixtures.create();
    broken_transport.raw.messages[0].values.push_back(
        text(0x7d, u"X-Trace: valid\r\n\u4e2d\u6587\r\n"));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(broken_transport, collect).ok());
    TEST_CHECK(serialized.find("X-Trace: valid\r\n") != serialized.npos);
    TEST_CHECK(serialized.find("X-OPENMAILSTUDIO-Unparsed-Transport-Line:") != serialized.npos);
    auto& signed_mail = fixtures.create();
    signed_mail.raw.messages[0].values[0] = text(0x1a, u"IPM.Note.SMIME.MultipartSigned");
    const std::string signed_body =
        "--signed-boundary\r\nContent-Type: text/plain\r\n\r\nSigned body\r\n"
        "--signed-boundary\r\nContent-Type: application/pkcs7-signature\r\n"
        "Content-Transfer-Encoding: base64\r\n\r\nAQID\r\n--signed-boundary--\r\n";
    const std::string signed_entity =
        "MIME-Version: 1.0\r\nContent-Type: multipart/signed; boundary=\"signed-boundary\"; "
        "protocol=\"application/pkcs7-signature\"; micalg=sha-256\r\n\r\n" +
        signed_body;
    msg::SubsetAttachment signature;
    signature.pc_read = signature.payload_read = true;
    signature.values = {value(0x3705, 3, {1, 0, 0, 0}), text(0x370e, u"multipart/signed"),
                        value(0x3701, 0x102, {signed_entity.begin(), signed_entity.end()})};
    signed_mail.raw.messages[0].attachments.push_back(std::move(signature));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(signed_mail, collect).ok());
    TEST_CHECK(serialized.ends_with(signed_body));
    fixture("signed.eml");
    auto refuse_signed = [&](std::string entity) {
        auto& broken = fixtures.copy(signed_mail);
        broken.raw.messages[0].attachments[0].values.back().bytes.assign(entity.begin(),
                                                                         entity.end());
        auto result = msg::serialize_eml(broken, sink);
        TEST_CHECK(!result.ok() && result.error().field == "eml_export.signed_mime");
    };
    refuse_signed(signed_entity.substr(0, signed_entity.size() - 23));
    auto bad_signature = signed_entity;
    bad_signature.replace(bad_signature.find("AQID"), 4, "AQ!D");
    refuse_signed(bad_signature);
    auto& legacy_signature = fixtures.copy(signed_mail);
    auto legacy_entity = signed_entity;
    legacy_entity.replace(legacy_entity.find("protocol=\"application/"), 22,
                          "protocol=\"application/x-");
    legacy_signature.raw.messages[0].attachments[0].values.back().bytes.assign(
        legacy_entity.begin(), legacy_entity.end());
    TEST_CHECK(msg::serialize_eml(legacy_signature, sink).ok());
    auto& auxiliary = fixtures.create();
    auxiliary.raw.messages[0].values.push_back(
        text(0x1013, u"<link href='cid:missing-filelist' rel='File-List'>"
                     u"<link rel='Edit-Time-Data' href='cid:missing-editdata'><p>body</p>"));
    TEST_CHECK(msg::serialize_eml(auxiliary, sink).ok());
    auto& stylesheet = fixtures.create();
    stylesheet.raw.messages[0].values.push_back(
        text(0x1013, u"<link href='cid:missing-sheet' rel='stylesheet'>"));
    TEST_CHECK(msg::serialize_eml(stylesheet, sink).ok());
    auto& invite = fixtures.create();
    auto& iv = invite.raw.messages[0].values;
    iv[0] = text(0x1a, u"IPM.Schedule.Meeting.Request");
    iv.push_back(text(0x5d02, u"organizer@example.invalid"));
    iv.push_back(text(0x42, u"Organizer ^ \"A\""));
    iv.push_back(named(text(0x8009, u"Room, A; B"), 0x8208));
    iv.push_back(named(value(0x8001, 0x40, iv[3].bytes), 0x820d));
    auto end = iv[3].bytes;
    end[4] += 1;
    iv.push_back(named(value(0x8002, 0x40, end), 0x820e));
    iv.push_back(named(value(0x8003, 0x40, iv[3].bytes), 0x1a, true));
    std::vector<uint8_t> goid = {4,    0,    0,    0,    0x82, 0,    0xe0, 0,
                                 0x74, 0xc5, 0xb7, 0x10, 0x1a, 0x82, 0xe0, 8};
    goid.resize(40, 0);
    goid[36] = 13;
    const std::string uid = std::string("vCal-Uid\1\0\0\0", 12) + "synthetic-uid";
    goid.resize(40);
    goid.insert(goid.end(), uid.begin(), uid.end());
    goid[36] = uint8_t(uid.size());
    iv.push_back(named(value(0x8004, 0x102, goid), 3, true));
    iv.push_back(named(value(0x8005, 0x3, {1, 0, 0, 0}), 0x8217));
    iv.push_back(value(0x63, 0xb, {1, 0, 0, 0}));
    msg::SubsetRecipient attendee;
    attendee.values = {value(0xc15, 3, {1, 0, 0, 0}), text(0x39fe, u"attendee@example.invalid"),
                       text(0x3001, u"Attendee")};
    invite.raw.messages[0].recipients.push_back(attendee);
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(invite, collect).ok());
    TEST_CHECK(serialized.find("text/calendar; charset=utf-8; method=REQUEST") != serialized.npos);
    fixture("request.eml");
    for (auto tag : {0x8009, 0x1000}) {
        auto& bad = fixtures.copy(invite);
        for (auto& field : bad.raw.messages[0].values) {
            if (field.prop_id != tag)
                continue;
            field.bytes = text(field.prop_id, u"first\r\nsecond\tline").bytes;
            TEST_CHECK(msg::serialize_eml(bad, sink).ok());
            field.bytes = text(field.prop_id, u"bad\x0001line").bytes;
        }
        auto result = msg::serialize_eml(bad, sink);
        TEST_CHECK(!result.ok() && result.error().field == "eml_export.calendar_text");
    }
    // MS-OXOCAL 2.2.1.25: the delivery table is not the full meeting roster.
    // Stored counted properties follow MFCMAPI RecipientRowStream/blockPV.
    auto& roster_invite = fixtures.copy(invite);
    std::vector<uint8_t> roster;
    const auto put_roster = [&](uint32_t v, unsigned bytes = 4) {
        for (unsigned i = 0; i < bytes; ++i)
            roster.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    put_roster(1);
    put_roster(4);
    const auto roster_row = [&](std::u16string name, std::u16string smtp, uint32_t role,
                                uint32_t flags, uint32_t track) {
        std::vector<msg::SubsetValue> fields{value(0x0c15, 3, {uint8_t(role), 0, 0, 0}),
                                             text(0x3001, name),
                                             text(0x39fe, smtp),
                                             value(0x5ffd, 3, {uint8_t(flags), 0, 0, 0}),
                                             value(0x5fff, 3, {uint8_t(track), 0, 0, 0}),
                                             value(0x3905, 0x0a, {0x0f, 1, 4, 0x80}),
                                             value(0x0e0f, 0x0b, {1, 0}),
                                             value(0x0fff, 0x0102, {0xde, 0xad, 0xbe, 0xef})};
        put_roster(static_cast<uint32_t>(fields.size()));
        put_roster(0);
        for (const auto& f : fields) {
            put_roster((uint32_t(f.prop_id) << 16) | f.prop_type);
            if (f.prop_type == 0x001f || f.prop_type == 0x001e || f.prop_type == 0x0102)
                put_roster(static_cast<uint32_t>(f.bytes.size()), 2);
            roster.insert(roster.end(), f.bytes.begin(), f.bytes.end());
        }
    };
    roster_row(u"Calendar Alias", u"attendee@example.invalid", 2, 0x80, 3);
    roster_row(u"参会者", u"other@example.invalid", 1, 0x80, 0);
    roster_row(u"Optional", u"optional@example.invalid", 2, 0x80, 2);
    roster_row(u"Removed", u"removed@example.invalid", 1, 0x20, 0);
    roster_invite.raw.messages[0].values.push_back(named(value(0x8050, 0x0102, roster), 0x825d));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(roster_invite, collect).ok());
    fixture("roster-request.eml");
    if (argc > 1) {
        std::ofstream raw(std::filesystem::path(argv[1]) / "roster-source.bin", std::ios::binary);
        raw.write(reinterpret_cast<const char*>(roster.data()), roster.size());
        TEST_CHECK(bool(raw));
    }
    auto& bad_roster = fixtures.copy(roster_invite);
    const auto refuse_roster = [&](const std::vector<uint8_t>& bytes) {
        bad_roster.raw.messages[0].values.back().bytes = bytes;
        auto result = msg::serialize_eml(bad_roster, sink);
        TEST_CHECK(!result.ok());
    };
    for (size_t n = 0; n < roster.size(); ++n)
        refuse_roster({roster.begin(), roster.begin() + n});
    for (auto offset : {size_t(0), size_t(4), size_t(8), size_t(12), size_t(16)}) {
        auto corrupt = roster;
        corrupt[offset] = 0xff; // version, count, property count, reserved, unknown type.
        if (offset == 4 || offset == 8)
            corrupt[offset + 1] = 0xff;
        refuse_roster(corrupt);
    }
    auto duplicate_roster = roster;
    // First property's role and next property's display name now share one ID.
    duplicate_roster[26] = 0x15;
    duplicate_roster[27] = 0x0c;
    refuse_roster(duplicate_roster);
    auto trailing_roster = roster;
    trailing_roster.push_back(0);
    refuse_roster(trailing_roster);
    auto excessive_roster = roster;
    excessive_roster.resize(1024 * 1024 + 1);
    refuse_roster(excessive_roster);
    auto invalid_role = roster;
    invalid_role[20] = 4;
    refuse_roster(invalid_role);
    invalid_role = roster;
    invalid_role[16] = 0x0a; // An unavailable role must not become organizer zero.
    refuse_roster(invalid_role);
    auto& canceled = fixtures.copy(invite);
    canceled.raw.messages[0].values[0] = text(0x1a, u"IPM.Schedule.Meeting.Canceled");
    for (auto& v : canceled.raw.messages[0].values)
        if (v.numeric_name == 0x8217)
            v.bytes = {5, 0, 0, 0};
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(canceled, collect).ok());
    TEST_CHECK(serialized.find("method=CANCEL") != serialized.npos);
    fixture("cancel.eml");
    auto& instance = fixtures.copy(invite);
    auto& instance_values = instance.raw.messages[0].values;
    for (auto& v : instance_values)
        if (v.numeric_name == 3 && v.guid[0] == 0x90) {
            v.bytes[16] = 7;
            v.bytes[17] = 0xea;
            v.bytes[18] = 11;
            v.bytes[19] = 28;
        }
    std::vector<uint8_t> zone(48, 0);
    zone[0] = 0x20;
    zone[1] = 0xfe;
    zone[2] = zone[3] = 0xff; // UTC+08:00, no DST.
    instance_values.push_back(named(value(0x8010, 0x102, zone), 0x8233));
    instance_values.push_back(named(value(0x8011, 3, {0, 0x90, 0, 0}), 0xe, true));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(instance, collect).ok());
    fixture("instance.eml");
    auto& weekly = fixtures.copy(invite);
    auto& wv = weekly.raw.messages[0].values;
    auto little = [](uint64_t n, size_t size) {
        std::vector<uint8_t> out;
        for (size_t i = 0; i < size; ++i)
            out.push_back(uint8_t(n >> (8 * i)));
        return out;
    };
    for (auto& v : wv) {
        if (v.numeric_name == 0x820d)
            v.bytes = little(134401320000000000ull, 8);
        if (v.numeric_name == 0x820e)
            v.bytes = little(134401374000000000ull, 8);
    }
    wv.push_back(named(value(0x8010, 0x102, zone), 0x8233));
    wv.push_back(named(value(0x8012, 0xb, {1, 0, 0, 0}), 0x8223));
    auto reminder = named(value(0x8014, 0xb, {1, 0, 0, 0}), 0x8503);
    reminder.guid[0] = 8;
    wv.push_back(reminder);
    reminder = named(value(0x8015, 3, {15, 0, 0, 0}), 0x8501);
    reminder.guid[0] = 8;
    wv.push_back(reminder);
    std::vector<uint8_t> pattern;
    auto put = [&](uint64_t n, size_t size = 4) {
        auto b = little(n, size);
        pattern.insert(pattern.end(), b.begin(), b.end());
    };
    constexpr uint32_t day = 224002080;
    for (auto n : {0x3004, 0x3004, 0x200b, 1, 0})
        put(n, 2);
    for (auto n : {(day - 3 * 1440) % (2 * 10080), 2u, 0u, 16u, 0x2021u, 12u, 1u, 2u,
                   day + 14 * 1440, day + 28 * 1440, 1u, day + 14 * 1440, day, day + 154 * 1440,
                   0x3006u, 0x3009u, 600u, 690u})
        put(n);
    put(1, 2);
    put(day + 14 * 1440 + 660);
    put(day + 14 * 1440 + 750);
    put(day + 14 * 1440 + 600);
    put(8, 2);
    put(0);
    put(0);
    put(4);
    put(0);
    put(0);
    put(0);
    wv.push_back(named(value(0x8013, 0x102, pattern), 0x8216));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(weekly, collect).ok());
    fixture("weekly.eml");
    auto& changed_weekly = fixtures.copy(weekly);
    pattern.resize(84);
    put(day + 14 * 1440 + 660);
    put(day + 14 * 1440 + 750);
    put(day + 14 * 1440 + 600);
    put(0x230, 2);
    put(2, 2);
    put(1, 2);
    put('R', 1);
    put(2);
    put(0);
    put(4);
    put(0);
    put(0);
    put(day + 14 * 1440 + 660);
    put(day + 14 * 1440 + 750);
    put(day + 14 * 1440 + 600);
    put(1, 2);
    put('R', 2);
    put(0);
    put(0);
    changed_weekly.raw.messages[0].values.back().bytes = pattern;
    serialized.clear();
    std::vector<std::string> changed_notices;
    TEST_CHECK(msg::serialize_eml(changed_weekly, collect, {}, &changed_notices).ok());
    TEST_CHECK(std::find(changed_notices.begin(), changed_notices.end(),
                         "eml_export.calendar_exception_content_absent") != changed_notices.end());
    fixture("weekly-changed.eml");
    auto& truncated_weekly = fixtures.copy(changed_weekly);
    for (size_t n = 0; n < pattern.size(); ++n) {
        truncated_weekly.raw.messages[0].values.back().bytes.assign(pattern.begin(),
                                                                    pattern.begin() + n);
        TEST_CHECK(!msg::serialize_eml(truncated_weekly, sink).ok());
    }
    std::vector<uint8_t> definition = {2, 1, 6, 0, 2, 0, 0, 0, 1, 0, 2, 1, 0x3e, 0, 3, 0, 0x41, 6};
    definition.resize(76, 0);
    std::copy_n(zone.begin(), 12, definition.begin() + 32);
    weekly.raw.messages[0].values.push_back(named(value(0x8016, 0x102, definition), 0x8260));
    TEST_CHECK(msg::serialize_eml(weekly, sink).ok());
    weekly.raw.messages[0].values.back().bytes[14] = 2; // Effective flag only, source anomaly.
    weekly.raw.messages[0].values.back().bytes[18] = 1; // Nonzero unused byte: preserve and warn.
    changed_notices.clear();
    TEST_CHECK(msg::serialize_eml(weekly, sink, {}, &changed_notices).ok());
    TEST_CHECK(std::find(changed_notices.begin(), changed_notices.end(),
                         "eml_export.calendar_timezone_metadata") != changed_notices.end());
    weekly.raw.messages[0].values.back().bytes.pop_back();
    TEST_CHECK(!msg::serialize_eml(weekly, sink).ok());
    weekly.raw.messages[0].values.pop_back();
    auto& invalid_weekly = fixtures.copy(weekly);
    invalid_weekly.raw.messages[0].values.back().bytes.pop_back();
    TEST_CHECK(!msg::serialize_eml(invalid_weekly, sink).ok());
    auto& resolved_invite = fixtures.copy(invite);
    auto& rv = resolved_invite.raw.messages[0].values;
    std::erase_if(rv, [](const auto& v) { return v.prop_id == 0x5d02; });
    rv.push_back(text(0x64, u"EX"));
    rv.push_back(text(0x65, u"/o=Synthetic/ou=Unit/cn=Recipients/cn=Organizer"));
    auto unresolved = msg::serialize_eml(resolved_invite, sink);
    TEST_CHECK(!unresolved.ok() && unresolved.error().field == "eml_export.calendar_address");
    resolved_invite.resolved_addresses.push_back({"ex",
                                                  "/o=Synthetic/ou=Unit/cn=Recipients/cn=Organizer",
                                                  "organizer@example.invalid", 1234, 0x5d02});
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(resolved_invite, collect).ok());
    TEST_CHECK(serialized.find("X-OPENMAILSTUDIO-Resolved-Address:") != serialized.npos);
    fixture("resolved.eml");
    resolved_invite.resolved_addresses[0].original += "Other";
    TEST_CHECK(!msg::serialize_eml(resolved_invite, sink).ok());
    auto& ole = fixtures.create();
    auto& inline_duplicate = fixtures.create();
    inline_duplicate.raw.messages[0].values.push_back(
        text(0x1013, u"<img src='cid:synthetic-image-002'>"));
    const std::vector<uint8_t> png = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 0};
    for (auto cid : {u"synthetic-image-001", u"synthetic-image-002"}) {
        msg::SubsetAttachment a;
        a.pc_read = a.payload_read = true;
        a.values = {value(0x3705, 3, {1, 0, 0, 0}), text(0x3707, u"synthetic.png"),
                    text(0x370e, u"application/octet-stream"), text(0x3712, cid),
                    value(0x3701, 0x102, png)};
        inline_duplicate.raw.messages[0].attachments.push_back(std::move(a));
    }
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(inline_duplicate, collect).ok());
    TEST_CHECK(serialized.find("X-OPENMAILSTUDIO-Inline-Resource-Alias:") != serialized.npos);
    TEST_CHECK(serialized.find("Content-Type: image/png") != serialized.npos);
    fixture("inline-duplicate.eml");
    auto& distinct_image = fixtures.copy(inline_duplicate);
    distinct_image.raw.messages[0].attachments[0].values.back().bytes.back() = 1;
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(distinct_image, collect).ok());
    TEST_CHECK(serialized.find("X-OPENMAILSTUDIO-Inline-Resource-Alias:") == serialized.npos);
    TEST_CHECK(serialized.find("Content-Disposition: attachment") != serialized.npos);
    msg::SubsetAttachment object;
    object.pc_read = object.object_form = object.object_data_read = object.payload_read = true;
    object.values = {value(0x3705, 3, {6, 0, 0, 0}), text(0x3707, u"original-object.bin")};
    object.object_data = {0xd0, 0xcf, 0x11, 0xe0, 0xa1, 0xb1, 0x1a, 0xe1, 1, 2, 3};
    ole.raw.messages[0].attachments.push_back(std::move(object));
    TEST_CHECK(msg::serialize_eml(ole, sink).ok());
    auto& missing_resource = fixtures.create();
    missing_resource.raw.messages[0].values.push_back(
        text(0x1013, u"<img src='cid:source-image-not-stored'>"));
    std::vector<std::string> missing_notices;
    TEST_CHECK(msg::serialize_eml(missing_resource, sink, {}, &missing_notices).ok());
    TEST_CHECK(std::find(missing_notices.begin(), missing_notices.end(),
                         "eml_export.source_resource_missing") != missing_notices.end());
    auto& automatic_template = fixtures.create();
    automatic_template.raw.messages[0].values[0] =
        text(0x1a, u"IPM.Note.Rules.OofTemplate.Microsoft");
    TEST_CHECK(msg::serialize_eml(automatic_template, sink).ok());
    auto& id_list = fixtures.create();
    id_list.raw.messages[0].values.push_back(
        text(0x1039, u"<first@example.invalid>,\t<second@example.invalid>"));
    TEST_CHECK(msg::serialize_eml(id_list, sink).ok());
    auto& bare_id = fixtures.create();
    bare_id.raw.messages[0].values.push_back(text(0x1035, u"opaque-source-identifier"));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(bare_id, collect).ok());
    TEST_CHECK(serialized.find("X-OPENMAILSTUDIO-Original-message-id:") != serialized.npos);
    auto& dotted_field = fixtures.create();
    dotted_field.raw.messages[0].values.push_back(
        text(0x7d, u"Microsoft.Exchange.Synthetic: valid\r\n"));
    TEST_CHECK(msg::serialize_eml(dotted_field, sink).ok());
    auto& report = fixtures.create();
    auto& report_message = report.raw.messages[0];
    report_message.values[0] = text(0x1a, u"REPORT.IPM.Note.NDR");
    report_message.values.push_back(text(0x6820, u"synthetic.example.invalid"));
    msg::SubsetRecipient failed_recipient;
    failed_recipient.values = {
        value(0xc15, 3, {1, 0, 0, 0}), text(0x39fe, u"failed@example.invalid"),
        value(0xc20, 3, {0xfe, 1, 0, 0}), text(0xc1b, u"550 5.1.0 Synthetic failure")};
    report_message.recipients.push_back(failed_recipient);
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(report, collect).ok());
    TEST_CHECK(serialized.find("multipart/report; report-type=delivery-status") != serialized.npos);
    TEST_CHECK(serialized.find("Status: 5.1.0\r\n") != serialized.npos);
    fixture("report.eml");
    for (bool remote : {false, true}) {
        auto& mta = fixtures.copy(report);
        auto& message = mta.raw.messages.front();
        auto& field =
            remote ? message.recipients.front().values.emplace_back() : message.values.back();
        const uint16_t tag = remote ? 0x0c21 : 0x6820;
        const auto prefix = remote ? "Remote-MTA: dns; " : "Reporting-MTA: dns; ";
        const auto max = 998 - std::string_view(prefix).size();
        field = text(tag, std::u16string(max, u'a'));
        TEST_CHECK(msg::serialize_eml(mta, sink).ok());
        field = text(tag, std::u16string(max + 1, u'a'));
        auto result = msg::serialize_eml(mta, sink);
        TEST_CHECK(!result.ok() && result.error().field == "eml_export.delivery_report");
    }
    auto& protected_mail = fixtures.create();
    auto& protected_message = protected_mail.raw.messages[0];
    std::erase_if(protected_message.values, [](const auto& v) { return v.prop_id == 0x1000; });
    protected_message.values.push_back(text(0x7d, u"Content-Class: rpmsg.message\r\n"));
    msg::SubsetAttachment protected_payload;
    protected_payload.pc_read = protected_payload.payload_read = true;
    protected_payload.values = {
        value(0x3705, 3, {1, 0, 0, 0}), text(0x3707, u"message.rpmsg"),
        text(0x3712, u"protected@example.invalid"),
        text(0x370e, u"application/x-microsoft-rpmsg-message"),
        value(0x3701, 0x102, {0x76, 0xe8, 4, 0x60, 0xc4, 0x11, 0xe3, 0x86, 0xa0, 0xf, 0,
                              0,    1,    0, 0,    0,    1,    0,    0,    0,    0x42})};
    protected_message.attachments.push_back(protected_payload);
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(protected_mail, collect).ok());
    fixture("protected.eml");
    id_list.raw.messages[0].values.push_back(
        text(0x1035, u"<" + std::u16string(260, u'a') + u"@example.invalid>"));
    TEST_CHECK(msg::serialize_eml(id_list, sink).ok());
    auto& nested = fixtures.create();
    msg::SubsetAttachment nested_file;
    nested_file.pc_read = nested_file.object_form = nested_file.embedded_read = true;
    nested_file.values = {value(0x3705, 0x0003, {5, 0, 0, 0}), text(0x3707, u"forwarded.eml")};
    nested_file.embedded = std::move(mail().raw.messages[0]);
    nested.raw.messages[0].attachments.push_back(std::move(nested_file));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(nested, collect).ok());
    TEST_CHECK(serialized.find("Content-Type: message/rfc822\r\nContent-Transfer-Encoding: 7bit") !=
               serialized.npos);
    auto& embedded_name = nested.raw.messages[0].attachments[0].values.back();
    embedded_name = text(0x3707, u"x.EML");
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(nested, collect).ok());
    TEST_CHECK(serialized.find("filename*0*=utf-8''%78%2E%45%4D%4C\r\n") != serialized.npos);
    embedded_name = text(0x3707, u"x.msg");
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(nested, collect).ok());
    TEST_CHECK(serialized.find("filename*0*=utf-8''%78%2E%6D%73%67%2E%65%6D%6C\r\n") !=
               serialized.npos);
    auto& undated_nested = fixtures.copy(nested);
    std::erase_if(undated_nested.raw.messages[0].attachments[0].embedded.values,
                  [](const auto& v) { return v.prop_id == 0x39; });
    TEST_CHECK(msg::serialize_eml(undated_nested, sink).ok());
    auto& opaque_cid = fixtures.create();
    attachment(opaque_cid, small);
    opaque_cid.raw.messages[0].attachments[0].values.push_back(text(0x3712, u"opaque-id"));
    opaque_cid.raw.messages[0].values.push_back(
        text(0x1013, u"<img alt='cid:not-a-resource' src='cid:opaque%2Did'>"
                     u"<!-- <img src='cid:comment'> --><script>let x='cid:literal';</script>"
                     u"<p>cid:literal</p><img src='c&#105;d:opaque-id'>"));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(opaque_cid, collect).ok());
    TEST_CHECK(serialized.find("Content-ID: <openmailstudio-1@cid.invalid>") != serialized.npos);
    TEST_CHECK(serialized.find("X-OPENMAILSTUDIO-Original-Content-ID:") != serialized.npos);
    auto& exchange = fixtures.create();
    auto& exchange_values = exchange.raw.messages[0].values;
    std::erase_if(exchange_values, [](const auto& v) { return v.prop_id == 0x5d01; });
    exchange_values.push_back(text(0x0c1a, u"Source Author"));
    exchange_values.push_back(text(0x0c1e, u"EX"));
    exchange_values.push_back(text(0x0c1f, u"/o=Synthetic/ou=Offline/cn=Author"));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(exchange, collect).ok());
    TEST_CHECK(serialized.find("From: \"Source Author\" :;") != serialized.npos);
    TEST_CHECK(serialized.find("X-OPENMAILSTUDIO-Source-Address:") != serialized.npos);
    auto& long_group = fixtures.copy(exchange);
    for (auto& v : long_group.raw.messages[0].values)
        if (v.prop_id == 0x0c1a)
            v = text(0x0c1a, std::u16string(1200, u'A'));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(long_group, collect).ok());
    for (size_t at = 0; at < serialized.size();) {
        const auto line_end = serialized.find("\r\n", at);
        if (line_end == serialized.npos)
            break;
        TEST_CHECK(line_end - at <= 998);
        at = line_end + 2;
    }
    auto& rtf_only = fixtures.create();
    auto& rtf_values = rtf_only.raw.messages[0].values;
    std::erase_if(rtf_values, [](const auto& v) { return v.prop_id == 0x1000; });
    const std::string rtf = "{\\rtf1\\ansi Synthetic body}";
    std::vector<uint8_t> packed;
    for (uint32_t n : {uint32_t(rtf.size() + 12), uint32_t(rtf.size()), 0x414c454du, 0u})
        for (unsigned i = 0; i < 4; ++i)
            packed.push_back(uint8_t(n >> (8 * i)));
    packed.insert(packed.end(), rtf.begin(), rtf.end());
    rtf_values.push_back(value(0x1009, 0x0102, std::move(packed)));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(rtf_only, collect).ok());
    TEST_CHECK(serialized.find("Content-Type: application/rtf") != serialized.npos);
    TEST_CHECK(serialized.find("Content-Type: multipart/alternative") != serialized.npos);
    TEST_CHECK(serialized.find("Content-Type: text/plain; charset=utf-8") != serialized.npos);
    TEST_CHECK(serialized.find("Content-Type: application/ms-tnef") == serialized.npos);
    fixture("plain-rtf-only.eml");
    auto& html_rtf_only = fixtures.copy(rtf_only);
    const std::string html_rtf =
        "{\\rtf1\\ansi\\ansicpg1252\\fromhtml1 {\\*\\htmltag <html><head>"
        "<meta charset=\"windows-1252\"></head><body><p>caf\\'e9 &amp; tea</p>"
        "</body></html>}}";
    std::vector<uint8_t> html_packed;
    for (uint32_t n : {uint32_t(html_rtf.size() + 12), uint32_t(html_rtf.size()), 0x414c454du, 0u})
        for (unsigned i = 0; i < 4; ++i)
            html_packed.push_back(uint8_t(n >> (8 * i)));
    html_packed.insert(html_packed.end(), html_rtf.begin(), html_rtf.end());
    html_rtf_only.raw.messages[0].values.back() = value(0x1009, 0x0102, std::move(html_packed));
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(html_rtf_only, collect).ok());
    TEST_CHECK(serialized.find("Content-Type: multipart/alternative") != serialized.npos);
    TEST_CHECK(serialized.find("Content-Type: application/rtf") != serialized.npos);
    TEST_CHECK(serialized.find("Content-Type: text/html; charset=utf-8") != serialized.npos);
    fixture("html-rtf-only.eml");
    const auto with_rtf = [&](std::string_view raw) {
        auto& view = fixtures.copy(rtf_only);
        std::vector<uint8_t> data;
        for (uint32_t n : {uint32_t(raw.size() + 12), uint32_t(raw.size()), 0x414c454du, 0u})
            for (unsigned i = 0; i < 4; ++i)
                data.push_back(uint8_t(n >> (8 * i)));
        data.insert(data.end(), raw.begin(), raw.end());
        view.raw.messages[0].values.back() = value(0x1009, 0x0102, std::move(data));
        return view;
    };
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(
                   with_rtf("{\\rtf1\\ansi\\ansicpg1252 \\par A\\par\\par B\\tab C\\u20013?\\par}"),
                   collect)
                   .ok());
    TEST_CHECK(serialized.find("Content-Type: text/plain; charset=utf-8") != serialized.npos);
    fixture("paragraph-rtf-only.eml");
    const std::string empty_fromtext =
        "{\\rtf1\\ansi\\fbidis\\ansicpg1252\\deff0\\deftab720\\fromtext"
        "{\\fonttbl{\\f0\\fnil\\fcharset0 Arial;}}{\\*\\bkmkstart Marker}\\pard\\plain\\f0 }";
    auto& empty_cancel = fixtures.copy(canceled);
    auto& cancel_fields = empty_cancel.raw.messages[0].values;
    std::erase_if(cancel_fields,
                  [](const auto& v) { return v.prop_id == 0x1000 || v.prop_id == 0x1013; });
    cancel_fields.push_back(with_rtf(empty_fromtext).raw.messages[0].values.back());
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(empty_cancel, collect).ok());
    TEST_CHECK(serialized.find("Content-Type: text/plain; charset=utf-8") != serialized.npos);
    fixture("empty-fromtext-cancel.eml");
    serialized.clear();
    TEST_CHECK(
        msg::serialize_eml(with_rtf("{\\rtf1\\ansi\\fbidis\\fromtext A\\par\\u233?}"), collect)
            .ok());
    fixture("fromtext-message.eml");
    for (auto raw : {"{\\rtf1\\ansi X\\fromtext Y}", "{\\rtf1\\fromtext1 X}",
                     "{\\rtf1\\fromtext{\\*\\htmltag <b>}}", "{\\rtf1\\fromtext\\fromhtml1 X}",
                     "{\\rtf1\\fromtext\\unknown77 X}", "{\\rtf1\\fbidis1\\fromtext X}",
                     "{\\rtf1\\fromtext{\\pict 1234}}", "{\\rtf1\\fromtext\\bin2 AB}"}) {
        serialized.clear();
        TEST_CHECK(msg::serialize_eml(with_rtf(raw), collect).ok());
        TEST_CHECK(serialized.find("Content-Type: text/plain") == serialized.npos);
    }
    serialized.clear();
    TEST_CHECK(
        msg::serialize_eml(with_rtf("{\\rtf1\\ansi\\ansicpg1252\\fromhtml1\\deff0"
                                    "{\\fonttbl{\\f0\\fnil\\fcharset2 Symbol;}}"
                                    "{\\*\\htmltag <html><body><span style=\"font-family:Symbol\">}"
                                    "\\f0\\'b7{\\*\\htmltag </span></body></html>}}"),
                           collect)
            .ok());
    fixture("symbol-html-rtf-only.eml");
    const auto wingdings_rtf = [](std::string_view font, std::string_view bytes) {
        return std::string("{\\rtf1\\ansi\\ansicpg936\\fromhtml1\\deff0"
                           "{\\fonttbl{\\f0\\fcharset134 Arial;}{\\f1\\fcharset2 ") +
               std::string(font) +
               ";}}{\\*\\htmltag <span style=\"font-family:" + std::string(font) +
               "\">}\\htmlrtf\\f1\\htmlrtf0 " + std::string(bytes) + "{\\*\\htmltag </span>}}";
    };
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(with_rtf(wingdings_rtf("Wingdings", "l\\'e0")), collect).ok());
    fixture("wingdings-html-rtf.eml");
    for (auto raw : {wingdings_rtf("Wingdings 2", "l\\'e0"), wingdings_rtf("Wingdings", "\\'81")}) {
        serialized.clear();
        TEST_CHECK(msg::serialize_eml(with_rtf(raw), collect).ok());
        TEST_CHECK(serialized.find("Content-Type: text/html") == serialized.npos);
        TEST_CHECK(serialized.find("Content-Type: application/rtf") != serialized.npos);
    }
    serialized.clear();
    TEST_CHECK(
        msg::serialize_eml(with_rtf("{\\rtf1\\ansi\\ansicpg936\\fromhtml1\\deff0"
                                    "{\\fonttbl{\\f0\\fcharset134 Arial;}{\\f1\\fcharset0 Arial;}"
                                    "{\\f2\\fcharset1 Arial;}}{\\*\\htmltag <html><body>}"
                                    "\\htmlrtf\\f1\\htmlrtf0 G\\'f6tt\\'a0\\'a0"
                                    "\\htmlrtf\\f2\\htmlrtf0 \\'d6\\'d0"
                                    "{\\*\\htmltag \\'d6\\'d0</body></html>}}"),
                           collect)
            .ok());
    fixture("mixed-font-charset.eml");
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(with_rtf("{\\rtf1\\ansi\\ansicpg936\\deff0"
                                           "{\\fonttbl{\\f0\\fcharset0 Arial;}}\\f0 caf\\'e9}"),
                                  collect)
                   .ok());
    fixture("ansi-font-plain.eml");
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(with_rtf("{\\rtf1\\ansi A\\unsupported42 B}"), collect).ok());
    TEST_CHECK(serialized.find("Content-Type: application/rtf") != serialized.npos);
    TEST_CHECK(serialized.find("Content-Type: text/plain") == serialized.npos);
    TEST_CHECK(serialized.find("Content-Type: application/ms-tnef") != serialized.npos);
    fixture("opaque-rtf-only.eml");
    auto opaque_template = with_rtf("{\\rtf1\\ansi A\\unsupported42 B}");
    opaque_template.raw.messages[0].values[0] =
        text(0x001a, u"IPM.Note.Rules.OofTemplate.Microsoft");
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(opaque_template, collect).ok());
    TEST_CHECK(serialized.find("Content-Type: application/ms-tnef") == serialized.npos);
    auto& network = fixtures.create();
    network.raw.messages[0].values = {text(0x001a, u"IPM.Network"),
                                      value(0x0039, 0x0040, std::vector<uint8_t>(8)),
                                      value(0x3007, 0x0040, {0, 128, 206, 73, 148, 133, 216, 1})};
    network.raw.messages[0].recipient_table = network.raw.messages[0].recipient_table_read = false;
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(network, collect).ok());
    TEST_CHECK(serialized.find("X-OPENMAILSTUDIO-Source-Record: IPM.Network") != serialized.npos);
    TEST_CHECK(serialized.find("Content-Type: application/json") != serialized.npos);
    auto& fractional_date = fixtures.create();
    fractional_date.raw.messages[0].values[3].bytes[0] = 1;
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(fractional_date, collect).ok());
    TEST_CHECK(serialized.find("X-OPENMAILSTUDIO-Date-FileTime: 133000000000000001") != serialized.npos);
    legacy_html = mail();
    std::string western = "<meta charset=windows-1252><p>caf\xe9</p>";
    legacy_html.raw.messages[0].values.push_back(
        value(0x1013, 0x0102, {western.begin(), western.end()}));
    legacy_html.raw.messages[0].values.push_back(value(0x3fde, 0x0003, {0xe4, 4, 0, 0}));
    TEST_CHECK(msg::serialize_eml(legacy_html, sink).ok());
    auto& v = fixtures.create();
    // ASCII alone does not identify the desired MIME charset. Only retain Latin-1 when
    // the binary property's code page and every actual meta declaration agree.
    auto latin_body = [&](std::string html, bool retain) {
        auto& view = fixtures.create();
        auto& values = view.raw.messages.front().values;
        values.pop_back(); // sole HTML body
        values.push_back(value(0x1013, 0x0102, {html.begin(), html.end()}));
        values.push_back(value(0x3fde, 0x0003, {0xaf, 0x6f, 0, 0})); // 28591
        serialized.clear();
        TEST_CHECK(msg::serialize_eml(view, collect).ok());
        TEST_CHECK(serialized.find(retain ? "text/html; charset=iso-8859-1"
                                          : "text/html; charset=utf-8") != serialized.npos);
    };
    latin_body("<meta http-equiv='Content-Type' content='text/html; charset=iso-8859-1'>"
               "<a href='https://example.invalid/'>link</a>",
               true);
    latin_body("<meta charset=iso-8859-1><meta charset=utf-8><p>mixed</p>", false);
    latin_body("<!-- <meta charset=iso-8859-1> --><p>no charset</p>", false);
    latin_body("<meta charset=iso-8859-1><p>caf\xe9</p>", false);
    auto source = std::make_shared<Pattern>();
    attachment(v, source);
    uint64_t emitted = 0;
    auto result = msg::serialize_eml(v, [&](util::ByteView b) {
        emitted += b.size();
        return util::Status{};
    });
    TEST_CHECK(result.ok());
    TEST_CHECK(emitted > 128 * 1024 * 1024);
    TEST_CHECK(source->largest <= 57 * 1024);
    source->fail_at = 1024 * 1024;
    result = msg::serialize_eml(v, sink);
    TEST_CHECK(!result.ok());
    TEST_CHECK(result.error().field == "synthetic.read");
    source->fail_at = UINT64_MAX;
    uint64_t written = 0;
    result = msg::serialize_eml(v, [&](util::ByteView b) -> util::Status {
        written += b.size();
        if (written > 1024 * 1024)
            return util::make_error(util::ErrorKind::kIo, "synthetic.disk_full", 0);
        return {};
    });
    TEST_CHECK(!result.ok());
    TEST_CHECK(result.error().field == "synthetic.disk_full");
    written = 0;
    result = msg::serialize_eml(
        v,
        [&](util::ByteView b) {
            written += b.size();
            return util::Status{};
        },
        [&] { return written > 1024 * 1024; });
    TEST_CHECK(!result.ok());
    TEST_CHECK(result.error().field == "browse.canceled");
    auto refused = [&](msg::MessageExportView view, const char* expected) {
        size_t output = 0;
        auto status = msg::serialize_eml(view, [&](util::ByteView b) {
            output += b.size();
            return util::Status{};
        });
        TEST_CHECK(!status.ok());
        TEST_CHECK(status.error().field == expected);
        TEST_CHECK(output == 0);
    };
    auto& invalid = fixtures.create();
    invalid.raw.messages[0].values.back().bytes = {'a', 0, 0, 0, 'b', 0};
    refused(std::move(invalid), "eml_export.text_value");
    invalid = mail();
    invalid.raw.messages[0].values.back().prop_type = 0x7777;
    refused(std::move(invalid), "eml_export.property_type");
    invalid = mail();
    invalid.raw.messages[0].values.back().absent = true;
    refused(std::move(invalid), "eml_export.missing_value");
    invalid = mail();
    invalid.raw.messages[0].values.back().bytes = {0x00, 0xd8};
    refused(std::move(invalid), "eml_export.utf16");
    invalid = mail();
    auto large = std::make_shared<Pattern>();
    large->length = msg::kExportTextBytes + 1;
    invalid.raw.messages[0].values.back().source = large;
    refused(std::move(invalid), "eml_export.value_limit");
    invalid = mail();
    invalid.raw.messages[0].values.back().bytes.clear();
    TEST_CHECK(msg::serialize_eml(invalid, sink).ok()); // known empty differs from absent
    invalid = mail();
    invalid.raw.messages[0].recipient_table_read = false;
    refused(std::move(invalid), "eml_export.recipients");
    invalid = mail();
    invalid.raw.messages[0].values.push_back(text(0x007d, u"Content-Type: text/plain\r\nInjected"));
    refused(std::move(invalid), "eml_export.transport_headers");
    invalid = mail();
    invalid.raw.messages[0].values.push_back(text(
        0x007d, u"Reply-To: First <first@example.invalid>, Second <second@example.invalid>\r\n"));
    refused(std::move(invalid), "eml_export.reply_to");
    invalid = mail();
    invalid.raw.messages[0].values.push_back(
        text(0x007d, u"Reply-To: \"Synthetic, \\\"Shipping\\\"\" <reply@example.invalid>\r\n"));
    TEST_CHECK(msg::serialize_eml(invalid, sink).ok());
    invalid = mail();
    invalid.raw.messages[0].values.push_back(
        text(0x007d, u"X-Overlong: " + std::u16string(999, u'x')));
    refused(std::move(invalid), "eml_export.transport_headers");
    invalid = mail();
    invalid.raw.messages[0].values.push_back(text(0x1013, u"<meta charset=unknown><p>data</p>"));
    TEST_CHECK(msg::serialize_eml(invalid, sink).ok()); // Unicode proves the encoding already
    invalid = mail();
    invalid.raw.messages[0].values.push_back(text(0x1013, u"<meta charset='utf-8-invalid'>"));
    TEST_CHECK(msg::serialize_eml(invalid, sink).ok());
    invalid = mail();
    invalid.raw.messages[0].values.push_back(text(0x1013, u"<meta charset='unterminated>"));
    refused(std::move(invalid), "eml_export.html_markup");
    invalid = mail();
    invalid.raw.messages[0].values.push_back(text(0x1013, u"<meta charset=utf-8 charset=gbk>"));
    refused(std::move(invalid), "eml_export.html_markup");
    invalid = mail();
    invalid.raw.messages[0].values.push_back(value(0x3fde, 0x0003, {0xff, 0xff, 0, 0}));
    invalid.raw.messages[0].values.push_back(value(0x1013, 0x0102, {'<', 'p', '>', 'x'}));
    refused(std::move(invalid), "eml_export.charset");
    invalid = mail();
    invalid.raw.messages[0].values.push_back(
        text(0x1013, u"<img src='cid:missing@example.invalid'>"));
    TEST_CHECK(msg::serialize_eml(invalid, sink).ok());
    invalid = mail();
    attachment(invalid, std::make_shared<Pattern>());
    invalid.raw.messages[0].attachments[0].values[0].bytes[0] = 2;
    refused(std::move(invalid), "eml_export.attachment_method");
    auto& wrapped = fixtures.create();
    msg::SubsetAttachment attached_wire_message;
    attached_wire_message.pc_read = attached_wire_message.payload_read = true;
    std::string wire = "Subject: attached\r\n\r\noriginal body\r\n";
    attached_wire_message.values = {value(0x3705, 3, {1, 0, 0, 0}), text(0x3707, u"attached.eml"),
                                    text(0x370e, u"message/rfc822"),
                                    value(0x3701, 0x102, {wire.begin(), wire.end()})};
    wrapped.raw.messages.front().attachments.push_back(attached_wire_message);
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(wrapped, collect).ok() &&
               serialized.find(wire) != serialized.npos);
    wire += "--=_openmailstudio-1\r\n";
    wrapped.raw.messages.front().attachments.front().values.back().bytes.assign(wire.begin(),
                                                                                wire.end());
    refused(std::move(wrapped), "eml_export.rfc822_boundary");
    auto& contact = fixtures.create();
    contact.raw.messages.front().values.front() = text(0x001a, u"IPM.Contact");
    serialized.clear();
    TEST_CHECK(msg::serialize_eml(contact, collect).ok() &&
               serialized.find("Content-Type: application/ms-tnef") != serialized.npos);
    contact.raw.messages.front().values.push_back(
        named(value(0x8001, 0x1102, {1, 0, 0, 0, 40, 0, 0, 0}), 42));
    refused(std::move(contact), "eml_export.object_tnef");
    return openmailstudio::test::finish("eml_export_unit_test");
}
