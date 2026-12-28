#include <filesystem>

#include "openmailstudio/msg/browse.h"
#include "openmailstudio/writer/content.h"

#include "test_support.h"

namespace msg = openmailstudio::msg;
namespace writer = openmailstudio::writer;
std::vector<uint8_t> units(std::u16string s) {
    std::vector<uint8_t> out;
    for (auto c : s) {
        out.push_back(uint8_t(c));
        out.push_back(uint8_t(c >> 8));
    }
    return out;
}
void resolution_case(bool conflict, bool ordinary = false) {
    writer::StoreRequest request;
    writer::ContentFolder folder;
    folder.name = u"Resolution";
    const auto legacy = units(u"/o=Synthetic/ou=Unit/cn=Recipients/cn=Organizer");
    writer::ContentMessage invite;
    invite.properties = {
        {0x1a, 0x1f, units(ordinary ? u"IPM.Note" : u"IPM.Schedule.Meeting.Request")},
        {0x37, 0x1f, units(u"Calendar")},
        {0x1000, 0x1f, units(u"body")},
        {0x64, 0x1f, units(u"EX")},
        {0x65, 0x1f, legacy}};
    if (ordinary) {
        invite.properties.push_back({0xc1e, 0x1f, units(u"EX")});
        invite.properties.push_back({0xc1f, 0x1f, legacy});
        uint64_t date = 133000000000000000;
        std::vector<uint8_t> time(8);
        for (unsigned i = 0; i < 8; ++i)
            time[i] = uint8_t(date >> (i * 8));
        invite.properties.push_back({0x39, 0x40, time});
        invite.recipients.columns = {{0x0c150003}, {0x3002001f}, {0x3003001f}};
        invite.recipients.rows = {
            {1, {{0x0c150003, {1, 0, 0, 0}}, {0x3002001f, units(u"EX")}, {0x3003001f, legacy}}}};
    }
    folder.messages.push_back(std::move(invite));
    for (unsigned i = 0; i < 2; ++i) {
        writer::ContentMessage source;
        source.properties = {{0x1a, 0x1f, units(u"IPM.Note")},
                             {0x37, 0x1f, units(u"Authority")},
                             {0x1000, 0x1f, units(u"body")},
                             {0x64, 0x1f, units(u"EX")},
                             {0x65, 0x1f, legacy},
                             {0x5d02, 0x1f,
                              units(i == 0     ? u"Organizer@example.invalid"
                                    : conflict ? u"other@example.invalid"
                                               : u"organizer@example.invalid")}};
        folder.messages.push_back(std::move(source));
    }
    request.folders.push_back(std::move(folder));
    auto store = writer::build_store(request);
    TEST_OK(store, "resolution fixture");
    if (!store.ok())
        return;
    auto path = std::filesystem::path(openmailstudio::test::fixture_path(
        conflict ? "eml-address-conflict.ost" : "eml-address-resolve.ost"));
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(store.value().image.bytes.data()),
                  std::streamsize(store.value().image.bytes.size()));
    }
    {
        auto opened = msg::BrowseSession::open(path.wstring());
        TEST_OK(opened, "resolution session");
        if (opened.ok()) {
            auto session = opened.take();
            unsigned checked = 0;
            for (const auto& f : session->folders())
                if (f.normal) {
                    auto page = session->page(f.nid, 0, 3);
                    TEST_OK(page, "resolution page");
                    if (!page.ok())
                        continue;
                    for (const auto& item : page.value().items)
                        if (item.subject == "Calendar") {
                            openmailstudio::util::ValueSpool spool(path.parent_path().wstring(),
                                                            4 * 1024 * 1024, 64 * 1024);
                            auto view = session->export_view(item.nid, spool);
                            TEST_OK(view, "resolved export view");
                            if (view.ok()) {
                                TEST_EQ(view.value().resolved_addresses.size(), conflict ? 0 : 1,
                                        "unambiguous source mapping only");
                                if (!conflict && !view.value().resolved_addresses.empty()) {
                                    const auto& address = view.value().resolved_addresses.front();
                                    TEST_CHECK(address.smtp == "Organizer@example.invalid");
                                    TEST_CHECK(address.source_nid != item.nid &&
                                               address.source_property == 0x5d02);
                                }
                                for (const auto& v : view.value().raw.messages.front().values)
                                    TEST_CHECK(v.prop_id !=
                                               0x5d02); // never changes the source item
                                if (ordinary) {
                                    std::string wire;
                                    std::vector<std::string> notices;
                                    auto exported = msg::serialize_eml(
                                        view.value(),
                                        [&](openmailstudio::util::ByteView bytes) {
                                            wire.append(reinterpret_cast<const char*>(bytes.data()),
                                                        bytes.size());
                                            return openmailstudio::util::Status{};
                                        },
                                        {}, &notices);
                                    TEST_OK(exported, "ordinary mail address export");
                                    TEST_EQ(notices.empty(), !conflict,
                                            "only unresolved identities need address notices");
                                    if (!conflict) {
                                        TEST_CHECK(
                                            wire.find("From: Organizer@example.invalid\r\n") !=
                                            wire.npos);
                                        TEST_CHECK(wire.find("To: Organizer@example.invalid\r\n") !=
                                                   wire.npos);
                                        TEST_CHECK(wire.find("X-OPENMAILSTUDIO-Resolved-Address:") !=
                                                   wire.npos);
                                    }
                                }
                            }
                            ++checked;
                        }
                }
            TEST_EQ(checked, 1, "selected calendar checked");
        }
    }
    std::filesystem::remove(path);
}
int main() {
    writer::StoreRequest request;
    std::vector<uint8_t> guid = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    request.named_properties = {{u"Export synthetic name", true, 0, guid}};
    writer::ContentMessage message;
    auto body = units(std::u16string(100000, u'文'));
    message.properties = {{0x001a, 0x001f, units(u"IPM.Note")},
                          {0x1000, 0x001f, body},
                          {0x66ab, 0x001f, {}, true},
                          {0x8000, 0x0102, {0, 1, 2, 3}}};
    message.properties.back().named = true;
    message.properties.back().named_index = 0;
    message.recipients.columns = {{0x3001001f}, {0x0c150003}};
    message.recipients.rows = {
        {3, {{0x3001001f, units(u"recipient")}, {0x0c150003, {1, 0, 0, 0}}}}};
    writer::ContentAttachment a;
    a.has_embedded = true;
    a.properties = {{0x3705, 0x0003, {5, 0, 0, 0}}, {0x3707, 0x001f, units(u"embedded")}};
    a.embedded.properties = {{0x001a, 0x001f, units(u"IPM.Note")},
                             {0x1000, 0x001f, units(u"nested body")}};
    message.attachment_objects.push_back(a);
    message.attachments.rows.push_back({});
    writer::ContentAttachment ole;
    ole.has_object_payload = true;
    ole.payload.resize(128 * 1024, 0x5a);
    ole.properties = {{0x3705, 0x0003, {6, 0, 0, 0}}, {0x3707, 0x001f, units(u"file.ole")}};
    message.attachment_objects.push_back(ole);
    message.attachments.rows.push_back({});
    writer::ContentFolder folder;
    folder.name = u"Synthetic export";
    folder.messages.push_back(std::move(message));
    request.folders.push_back(std::move(folder));
    auto store = writer::build_store(request);
    TEST_OK(store, "synthetic export store");
    if (!store.ok())
        return 1;
    auto path = std::filesystem::path(openmailstudio::test::fixture_path("eml-view-synthetic.ost"));
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(store.value().image.bytes.data()),
                  std::streamsize(store.value().image.bytes.size()));
        TEST_CHECK(bool(out));
    }
    auto opened = msg::BrowseSession::open(path.wstring());
    TEST_OK(opened, "export session");
    if (opened.ok()) {
        auto session = opened.take();
        uint32_t nid = 0;
        for (const auto& f : session->folders())
            if (f.normal) {
                auto page = session->page(f.nid, 0, 1);
                TEST_OK(page, "source page");
                if (page.ok() && !page.value().items.empty()) {
                    nid = page.value().items[0].nid;
                    break;
                }
            }
        TEST_CHECK(nid);
        openmailstudio::util::ValueSpool spool(path.parent_path().wstring(), 4 * 1024 * 1024, 64 * 1024);
        auto view = session->export_view(nid, spool);
        TEST_OK(view, "full export view");
        if (view.ok()) {
            const auto& m = view.value().raw.messages[0];
            bool found_body = false, found_named = false, found_absent = false;
            for (const auto& value : m.values) {
                if (value.prop_id == 0x1000) {
                    TEST_EQ(value.byte_count(), body.size(), "full body size");
                    TEST_CHECK(value.readable && value.source);
                    std::vector<uint8_t> actual(body.size());
                    TEST_OK(value.source->read_at(0, actual.data(), actual.size()),
                            "spooled body read");
                    TEST_CHECK(actual == body);
                    found_body = true;
                }
                if (value.named) {
                    TEST_CHECK(value.name_resolved && value.name == u"Export synthetic name");
                    TEST_CHECK(value.guid_resolved && value.guid == guid);
                    TEST_CHECK(value.prop_type == 0x0102);
                    found_named = true;
                }
                if (value.prop_id == 0x66ab) {
                    TEST_CHECK(value.absent && !value.readable);
                    found_absent = true;
                }
            }
            TEST_CHECK(found_body && found_named && found_absent);
            TEST_EQ(m.recipients.size(), 1, "raw recipient rows");
            TEST_EQ(m.attachments.size(), 2, "raw attachment objects");
            TEST_CHECK(view.value().logical_bytes >= body.size() + ole.payload.size());
            if (m.attachments.size() == 2)
                TEST_CHECK(m.attachments[1].object_data_read && m.attachments[1].object_source);
            TEST_CHECK(m.attachments[0].embedded_read && m.attachments[0].object_form);
            TEST_EQ(m.attachments[0].embedded.embedded_depth, 1, "raw nested relationship");
        }
    }
    std::filesystem::remove(path);
    resolution_case(false);
    resolution_case(true);
    resolution_case(false, true);
    resolution_case(true, true);
    return openmailstudio::test::finish("eml_export_view_test");
}
