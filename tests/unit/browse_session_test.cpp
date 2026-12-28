#define NOMINMAX
#include <algorithm>
#include <filesystem>
#include <set>
#include <windows.h>

#include "openmailstudio/msg/browse.h"
#include "openmailstudio/util/sha256.h"

#include "../../src/cli/center_index.h"
#include "../browse_fixture.h"
#include "test_support.h"

int main() {
    {
        openmailstudio::cli::CenterIndex scratch;
        scratch.open(1024, 2048);
        openmailstudio::msg::CenterEntry entry;
        entry.file.name = std::string(1000, 'A');
        TEST_CHECK(scratch.append(entry));
        TEST_CHECK(scratch.disk() > 0 && scratch[0].file.name == entry.file.name);
        TEST_CHECK(!scratch.append(entry) && scratch.size() == 1);
        TEST_CHECK(scratch[0].file.name == entry.file.name);
    }
    namespace msg = openmailstudio::msg;
    namespace fixture = browse_fixture;
    auto path = std::filesystem::path(OPENMAILSTUDIO_FIXTURE_DIR) / "browse-session.ost";
    TEST_CHECK(fixture::write(path));
    auto before = openmailstudio::util::FileReader::open(path.wstring());
    TEST_CHECK(before.ok());
    auto hash = openmailstudio::util::sha256_file(before.value());
    TEST_CHECK(hash.ok());
    // Cancel in response to bytes actually hashed, not before the request starts.
    // The worker must not publish a snapshot of the prefix or start the index pass.
    uint64_t hashed = 0;
    bool started_index = false;
    auto stopped = msg::BrowseSession::open(
        path.wstring(), [&] { return hashed != 0; },
        [&](uint64_t bytes, uint64_t total) {
            if (total)
                hashed = bytes;
            else
                started_index = true;
        });
    TEST_CHECK(hashed > 0 && hashed < before.value().size() && !started_index);
    TEST_CHECK(!stopped.ok() && stopped.error().field == "browse.canceled");
    auto opened = msg::BrowseSession::open(path.wstring());
    TEST_CHECK(opened.ok());
    if (!opened.ok()) {
        std::printf("%s\n", openmailstudio::util::format_error(opened.error()).c_str());
        return 1;
    }
    auto session = opened.take();
    TEST_CHECK(session->snapshot() == openmailstudio::util::sha256_hex(hash.value()));
    TEST_CHECK(session->metrics().index_builds == 1 && session->metrics().body_reads == 0);
    // This SMTP address is present only in the recipient table, after row 1024.
    msg::SearchCriteria late_recipient;
    late_recipient.fields[msg::To] = "p1096@example.invalid";
    auto progress = session->search_begin(17, "", fixture::inbox, false, false, late_recipient);
    while (progress.ok() && !progress.value().finished)
        progress = session->search_step(17);
    TEST_CHECK(progress.ok() && progress.value().matches == 1 &&
               session->metrics().body_reads == 0);
    auto found = session->search_page(17, 0, 1);
    TEST_CHECK(found.ok() && found.value().items.size() == 1 &&
               found.value().items[0].nid == fixture::message(37));
    auto first = session->page(fixture::inbox, 0, 64);
    auto second = session->page(fixture::inbox, 64, 64);
    TEST_CHECK(first.ok() && second.ok());
    if (!first.ok() || !second.ok())
        return 1;
    TEST_CHECK(first.value().total == 70 && first.value().items.size() == 64 &&
               second.value().items.size() == 6);
    std::vector<msg::BrowseItem> all = first.value().items;
    all.insert(all.end(), second.value().items.begin(), second.value().items.end());
    std::set<uint32_t> ids;
    for (size_t i = 0; i < all.size(); ++i) {
        ids.insert(all[i].nid);
        TEST_CHECK(all[i].body.empty());
        if (i)
            TEST_CHECK(all[i - 1].date > all[i].date ||
                       (all[i - 1].date == all[i].date && all[i - 1].nid < all[i].nid));
    }
    TEST_CHECK(ids.size() == 70 && session->metrics().body_reads == 0 &&
               session->metrics().attachment_payload_reads == 0);
    for (unsigned i = 0; i < 5; ++i) {
        auto item = session->item(fixture::message(i));
        TEST_CHECK(item.ok());
    }
    auto plain = session->item(fixture::message(0));
    auto encoded = session->item(fixture::message(43));
    TEST_CHECK(encoded.ok() && encoded.value().state == "ok" && encoded.value().subject == "采购" &&
               encoded.value().body == "Synthetic body 43");
    TEST_CHECK(plain.ok() && plain.value().state == "ok" &&
               plain.value().body == "Synthetic body 0");
    TEST_CHECK(plain.value().cc == "Synthetic copy" && plain.value().attachments_state == "ok" &&
               plain.value().attachments.size() == 1);
    TEST_CHECK(plain.value().attachments.front().name == "synthetic.bin" &&
               plain.value().attachments.front().size_known &&
               plain.value().attachments.front().size == 12038 &&
               plain.value().attachments.front().state == "ok");
    auto short_name = session->item(fixture::message(5));
    // The writer declares payload plus attachment property bytes. Display that
    // declaration without reading the attachment payload.
    TEST_CHECK(short_name.ok() && short_name.value().attachments.front().name == "short.bin" &&
               short_name.value().attachments.front().size_known &&
               short_name.value().attachments.front().size == 12030);
    auto many = session->item(fixture::message(8));
    TEST_CHECK(many.ok() && many.value().attachments.size() == 65 &&
               many.value().attachments_state == "ok");
    auto bad_metadata = session->item(fixture::message(9));
    TEST_CHECK(bad_metadata.ok() && bad_metadata.value().body == "Synthetic body 9" &&
               bad_metadata.value().attachments.front().state == "unavailable");
    auto html = session->item(fixture::message(1));
    TEST_CHECK(html.ok() && html.value().body_state == "html-text" &&
               html.value().body.find("HTML") != std::string::npos);
    auto rtf = session->item(fixture::message(2));
    TEST_CHECK(rtf.ok() && rtf.value().body_state == "rtf-only");
    auto empty = session->item(fixture::message(3));
    TEST_CHECK(empty.ok() && empty.value().body_state == "empty");
    auto colored_html = session->item(fixture::message(10));
    TEST_CHECK(colored_html.ok() && colored_html.value().body_state == "html-text" &&
               colored_html.value().body == "采购合同\n");
    auto rtf_text = session->item(fixture::message(11));
    TEST_CHECK(rtf_text.ok() && rtf_text.value().body_state == "rtf-text" &&
               rtf_text.value().body == "采购 contract");
    auto gb_html = session->body(fixture::message(12));
    TEST_CHECK(gb_html.ok() && gb_html.value().complete && gb_html.value().kind == "html" &&
               gb_html.value().text == "采购\n");
    TEST_CHECK(!session->body(fixture::message(12), 0).ok());
    TEST_CHECK(!session->body(fixture::message(12), msg::kBodyInputBytes + 1).ok());
    TEST_CHECK(
        !session->body(fixture::message(12), msg::kBodyInputBytes, [] { return true; }).ok());
    auto long_body = session->item(fixture::message(4));
    TEST_CHECK(long_body.ok() && long_body.value().body_state == "truncated" &&
               long_body.value().state == "ok");
    auto whole = session->document(fixture::message(4), msg::kBodyInputBytes, {}, true);
    TEST_CHECK(whole.ok() && whole.value().kind == "plain" &&
               whole.value().bytes.size() == std::string("Synthetic body 4").size() + 300000);
    TEST_CHECK(!session->document(fixture::message(4), msg::kBrowseBodyBytes, {}, true).ok());
    TEST_CHECK(
        !session->document(
                    fixture::message(4), msg::kBodyInputBytes, [] { return true; }, true)
             .ok());
    TEST_CHECK(session->item(fixture::message(0)).ok());
    auto missing = session->item(fixture::message(6));
    TEST_CHECK(missing.ok() && missing.value().state == "missing");
    auto corrupt = session->item(fixture::message(7));
    TEST_CHECK(corrupt.ok() && corrupt.value().state == "corrupt");
    auto absent = session->item(fixture::message(1000));
    TEST_CHECK(!absent.ok());
    auto internal = session->page(fixture::inbox, 0, 64, true);
    TEST_CHECK(internal.ok() && internal.value().items.size() == 1 &&
               internal.value().items.front().associated);
    auto empty_folder = session->page(fixture::empty, 0, 64);
    TEST_CHECK(empty_folder.ok() && !empty_folder.value().total);
    TEST_CHECK(!session->page(fixture::inbox, 71, 64).ok());
    TEST_CHECK(!session->page(fixture::inbox, 0, 65).ok());
    auto canceled = session->page(fixture::other, 0, 64, false, [] { return true; });
    TEST_CHECK(!canceled.ok());
    auto resource = session->resource(fixture::message(0), 0x1000, 2, 6);
    TEST_CHECK(resource.ok() && resource.value().bytes.size() == 6 && resource.value().more);
    TEST_CHECK(!session->resource(fixture::message(0), 0x3701, 0, 4).ok());
    TEST_CHECK(!session->resource(fixture::message(0), 0x1000, 0, 4097).ok());
    TEST_CHECK(session->metrics().index_builds == 1 &&
               session->metrics().attachment_payload_reads == 0);
    // Interrupt a page after work has started. A retry must not silently skip
    // entries from the page that the caller never received.
    const auto initial_reads = session->metrics().pc_reads;
    auto interrupted =
        session->center_step(true, [&] { return session->metrics().pc_reads > initial_reads; });
    TEST_CHECK(!interrupted.ok() && interrupted.error().field == "browse.canceled");
    auto stale = session->center_step(false, {});
    TEST_CHECK(!stale.ok() && stale.error().field == "center.stale");
    auto scan = session->center_step(true, {});
    while (scan.ok() && !scan.value().done)
        scan = session->center_step(false, {});
    TEST_CHECK(scan.ok() && scan.value().scanned >= 70);
    session->center_release();
    auto released = session->center_step(false, {});
    TEST_CHECK(!released.ok() && released.error().field == "center.stale");
    HANDLE writable = CreateFileW(path.c_str(), GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
    TEST_CHECK(writable == INVALID_HANDLE_VALUE);
    if (writable != INVALID_HANDLE_VALUE)
        CloseHandle(writable);
    TEST_CHECK(session->check_source().ok());
    session.reset();
    auto after = openmailstudio::util::sha256_file(before.value());
    TEST_CHECK(after.ok() && after.value() == hash.value());
    before = openmailstudio::util::FileReader{};
    writable = CreateFileW(path.c_str(), GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    TEST_CHECK(writable != INVALID_HANDLE_VALUE);
    if (writable != INVALID_HANDLE_VALUE)
        CloseHandle(writable);
    TEST_CHECK(!msg::BrowseSession::open(path.wstring(), [] { return true; }).ok());
    std::filesystem::remove(path);
    return openmailstudio::test::finish("browse_session_test");
}
