#include <filesystem>
#include <set>

#include "openmailstudio/msg/browse.h"

#include "../browse_fixture.h"
#include "test_support.h"
namespace msg = openmailstudio::msg;
namespace fixture = browse_fixture;
int main() {
    auto continuous = msg::MailQuery::parse("采购合同");
    TEST_CHECK(continuous.ok());
    std::vector<bool> flags;
    continuous.value().field("采购", flags);
    continuous.value().field("合同", flags);
    TEST_CHECK(!continuous.value().matched(flags));
    auto words = msg::MailQuery::parse("采购　合同");
    TEST_CHECK(words.ok());
    flags.clear();
    words.value().field("合同已交采购部", flags);
    TEST_CHECK(words.value().matched(flags));
    TEST_CHECK(!msg::MailQuery::parse("　 \t\r\n").ok());
    TEST_CHECK(!msg::MailQuery::parse(std::string("a\0b", 3)).ok());
    TEST_CHECK(!msg::MailQuery::parse(std::string("\xff", 1)).ok());
    TEST_CHECK(!msg::MailQuery::parse(std::string("\xff\xfe", 2)).ok());
    TEST_CHECK(!msg::MailQuery::parse(std::string("\xff\xfe\x2d\x4e", 4)).ok());
    // The optimizer works on the original bytes; check every substring start
    // against the existing fold-then-find implementation, including overlapping words.
    const std::string sample="aAAaAaAbBaBaB 中文-é𠮷! abC";
    for(size_t i=0;i<sample.size();++i) for(size_t n=1;n<=sample.size()-i;++n) {
        auto q=msg::MailQuery::parse(sample.substr(i,n));
        if(!q.ok()) continue; // Includes intentionally cut UTF-8 sequences.
        for(size_t cut=0;cut<=sample.size();++cut) {
            auto suffix=std::string_view(sample).substr(cut);
            std::vector<bool> direct,reference;
            auto expected=q.value().folded_field(msg::MailQuery::folded(std::string(suffix)),reference);
            TEST_CHECK(q.value().field(suffix,direct)==expected && direct==reference);
        }
    }
    auto path = std::filesystem::path(OPENMAILSTUDIO_FIXTURE_DIR) / "mail-search.ost";
    TEST_CHECK(fixture::write(path, true));
    auto opened = msg::BrowseSession::open(path.wstring());
    TEST_CHECK(opened.ok());
    if (!opened.ok())
        return 1;
    auto session = opened.take();
    uint64_t token = 0;
    auto search = [&](const std::string& query, uint32_t folder, bool body) {
        std::set<uint32_t> ids;
        auto started = session->search_begin(++token, query, folder, body);
        TEST_CHECK(started.ok());
        if (!started.ok())
            return ids;
        auto progress = started.take();
        uint64_t prior = 0;
        while (!progress.finished) {
            auto next = session->search_step(token);
            TEST_CHECK(next.ok());
            if (!next.ok())
                break;
            progress = next.take();
            TEST_CHECK(progress.scanned > prior && progress.scanned <= progress.total &&
                       progress.matches <= progress.scanned &&
                       progress.incomplete <= progress.scanned);
            prior = progress.scanned;
        }
        for (uint64_t offset = 0; offset < progress.matches; offset += 64) {
            auto page = session->search_page(token, offset, 64);
            TEST_CHECK(page.ok());
            if (page.ok())
                for (const auto& item : page.value().items) {
                    TEST_CHECK(!item.associated && item.body.empty());
                    ids.insert(item.nid);
                }
        }
        TEST_CHECK(ids.size() == progress.matches);
        return ids;
    };
    auto expected = [](std::initializer_list<unsigned> indices) {
        std::set<uint32_t> out;
        for (auto i : indices)
            out.insert(fixture::message(i));
        return out;
    };
    TEST_CHECK(search("采购合同", fixture::inbox, false) == expected({13, 23}));
    TEST_CHECK(search("采购 合同", fixture::inbox, false) == expected({13, 14, 15, 23}));
    TEST_CHECK(search("采购 Alpha", fixture::inbox, false) == expected({13}));
    TEST_CHECK(search("BeyondPageNeedle", fixture::inbox, false) == expected({63}));
    TEST_CHECK(search("CASE.SENDER@EXAMPLE.INVALID", 0, false) == expected({17}));
    TEST_CHECK(search("BUYER.ADDRESS@EXAMPLE.INVALID", 0, false) == expected({17}));
    TEST_CHECK(search("recipientonly42", 0, false) == expected({24}));
    TEST_CHECK(search("AcrossFolderNeedle", fixture::inbox, false).empty());
    TEST_CHECK(search("AcrossFolderNeedle", 0, false) == expected({70}));
    TEST_CHECK(search("needlebody42", 0, false).empty());
    TEST_CHECK(search("attachmentonly42", 0, false).empty());
    TEST_CHECK(session->metrics().body_reads == 0 &&
               session->metrics().attachment_payload_reads == 0);
    TEST_CHECK(search("needlebody42", 0, true) == expected({18}));
    TEST_CHECK(search("HtmlOnlyNeedle 中文", 0, true) == expected({19}));
    TEST_CHECK(search("RtfOnlyNeedle", 0, true) == expected({20}));
    TEST_CHECK(search("LzfuOnlyNeedle", 0, true) == expected({35}));
    TEST_CHECK(search("UnsupportedHiddenNeedle", 0, true)==expected({36}));
    TEST_CHECK(search("LongBodyBoundaryNeedle", 0, true) == expected({22}));
    TEST_CHECK(search("attachmentonly42", 0, true).empty());
    TEST_CHECK(session->metrics().search_findings.count("search.body.body.rtf_header") != 0);
    TEST_CHECK(search("Synthetic body 72", 0, true).empty());
    auto next = session->search_begin(++token, "anything", 0, true);
    TEST_CHECK(next.ok());
    auto canceled = session->search_step(token, [] { return true; });
    TEST_CHECK(!canceled.ok() && canceled.error().field == "browse.canceled");
    TEST_CHECK(!session->search_step(token - 1).ok());
    TEST_CHECK(!session->search_page(token - 1, 0, 64).ok());
    auto body_reads = session->metrics().body_reads;
    auto cache_hits=session->metrics().body_cache_hits;
    TEST_CHECK(search("AcrossFolderNeedle", fixture::other, true) == expected({70}));
    TEST_CHECK(session->metrics().body_reads==body_reads && session->metrics().body_cache_hits==cache_hits+1);
    TEST_CHECK(session->metrics().attachment_payload_reads == 0 &&
               session->metrics().index_builds == 1);
    // Cancel after some rows have committed, including inside a later PC read. Resuming the
    // same token must retain each result once and preserve discovery order across pages.
    auto all = search("Synthetic", 0, false);
    TEST_CHECK(all.size() > 64);
    // Exercise cancellation inside a real cold property read; a warm header
    // search can now finish without reading a single PC.
    session.reset();
    auto cold=msg::BrowseSession::open(path.wstring());
    TEST_CHECK(cold.ok());
    if(!cold.ok()) return 1;
    session=cold.take();
    TEST_CHECK(session->search_begin(++token, "Synthetic", 0, false).ok());
    auto reads_before = session->metrics().pc_reads;
    auto cancel_after_reads=[&] { return session->metrics().pc_reads >= reads_before + 5; };
    auto interrupted = session->search_step(token,cancel_after_reads);
    while (interrupted.ok() && !interrupted.value().finished)
        interrupted=session->search_step(token,cancel_after_reads);
    TEST_CHECK(!interrupted.ok() && interrupted.error().field == "browse.canceled");
    auto partial = session->search_page(token, 0, 64);
    TEST_CHECK(partial.ok() && partial.value().total > 0 && partial.value().total < all.size());
    auto resumed = session->search_step(token);
    TEST_CHECK(resumed.ok());
    while (resumed.ok() && !resumed.value().finished)
        resumed = session->search_step(token);
    TEST_CHECK(resumed.ok() && resumed.value().matches == all.size());
    std::set<uint32_t> resumed_ids;
    uint32_t previous_nid = 0;
    for (uint64_t offset = 0; offset < all.size(); offset += 64) {
        auto page = session->search_page(token, offset, 64);
        TEST_CHECK(page.ok());
        if (page.ok())
            for (const auto& item : page.value().items) {
                TEST_CHECK(item.nid > previous_nid && resumed_ids.insert(item.nid).second);
                previous_nid = item.nid;
            }
    }
    TEST_CHECK(resumed_ids == all);
    TEST_CHECK(session->metrics().parallel_bodies==0);
    // Cancel with work actually submitted to the decoder, before it is
    // committed. Resume in NID order and compare coverage with a full run.
    TEST_CHECK(session->search_begin(++token,"OnlyNeedle",0,true).ok());
    auto stop_decoder=[&]{return session->metrics().parallel_bodies!=0;};
    auto decoding=session->search_step(token,stop_decoder);
    while(decoding.ok() && !decoding.value().finished)
        decoding=session->search_step(token,stop_decoder);
    TEST_CHECK(!decoding.ok() && decoding.error().field=="browse.canceled");
    auto progress=session->search_step(token);
    while(progress.ok() && !progress.value().finished)
        progress=session->search_step(token);
    TEST_CHECK(progress.ok());
    if(!progress.ok()) return 1;
    const auto incomplete=progress.value().incomplete;
    auto rows=session->search_page(token,0,64);
    TEST_CHECK(rows.ok());
    std::vector<uint32_t> order;
    if(rows.ok()) for(const auto& m:rows.value().items) order.push_back(m.nid);
    const std::vector<uint32_t> wanted{fixture::message(19),fixture::message(20),fixture::message(35)};
    TEST_CHECK(order==wanted);
    TEST_CHECK(session->metrics().parallel_peak_bytes>0 && session->metrics().parallel_peak_bytes<=16u*1024*1024);
    TEST_CHECK(session->metrics().attachment_payload_reads==0);
    session.reset();
    auto reference=msg::BrowseSession::open(path.wstring());
    TEST_CHECK(reference.ok());
    if(!reference.ok()) return 1;
    session=reference.take();
    auto clean=session->search_begin(++token,"OnlyNeedle",0,true);
    while(clean.ok() && !clean.value().finished) clean=session->search_step(token);
    TEST_CHECK(clean.ok() && clean.value().matches==wanted.size() && clean.value().incomplete==incomplete);
    session.reset();
    std::filesystem::remove(path);
    return openmailstudio::test::finish("mail_search_test");
}
