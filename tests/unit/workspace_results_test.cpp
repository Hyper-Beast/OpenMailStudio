#include "../../src/gui/workspace_results.h"

using namespace openmailstudio::gui;

int main() {
    ws::WorkspaceResults db;
    for (auto sort : {"date", "title", "sender"}) {
        for (bool descending : {false, true}) {
            db.reset(sort, descending);
            for (auto src : {2u, 1u}) {
                std::vector<ws::WorkspaceResults::Entry> page;
                for (unsigned key = 71; key > 0; --key) {
                    const bool unknown = key == 71;
                    page.push_back({key, 3, key, 1, unknown ? 0 : UINT64_MAX, unknown ? "" : "Same",
                                    unknown ? "" : "Sender", browse::object()});
                }
                db.insertPage(src, std::move(page));
            }
            uint64_t seen = 0;
            while (seen < 142) {
                auto page = db.page(seen);
                if (page.array.size() != (seen == 0 ? 100 : 42))
                    return 1;
                for (auto& row : page.array) {
                    const auto hit = db.find(db.decimal(row.string_at("ref")));
                    const bool unknown = seen >= 140;
                    const auto source = unknown ? seen - 139 : 1 + seen / 70;
                    if (hit.src != source || hit.message != (unknown ? 71 : 1 + seen % 70) ||
                        db.decimal(row.string_at("date")) != (unknown ? 0 : UINT64_MAX))
                        return 2;
                    ++seen;
                }
            }
            if (seen != 142 || !db.page(seen).array.empty() || !db.select(0, true))
                return 3;
            db.hide({1});
            if (db.chosen() != 71 || db.count() != 71 || db.chosen(1) || db.nextSelected(1, 0) ||
                db.page(0).array.size() != 71 || !db.select(0, false) || db.chosen())
                return 10;
            db.hide({});
            if (db.chosen() != 71 || db.chosen(1) != 71 || !db.select(0, true))
                return 11;
            db.erase(1);
            if (db.chosen() != 71 || db.count() != 71 || db.chosen(1) != 0)
                return 4;
        }
    }
    db.reset("size", false);
    for (auto source : {1u, 2u, 3u}) {
        auto info = browse::object();
        if (source != 2)
            info.object["size"] = browse::string(source == 1 ? "100" : "9");
        db.insertPage(source, {{1, 1, 1, 1, 0, "", "", info}});
    }
    auto order = [&] {
        std::string ids;
        auto page = db.page(0);
        for (auto& row : page.array)
            ids += row.string_at("source");
        return ids;
    };
    if (order() != "312" || !db.select(0, true))
        return 6;
    db.arrange("size", true);
    if (order() != "132")
        return 7;
    db.arrange("source", true);
    if (order() != "321")
        return 8;
    db.arrange("source", false);
    if (order() != "123" || db.chosen() != 3)
        return 9;
    // A duplicate late in a page must roll back just that page. The earlier
    // selection survives, and an unknown size must not inherit a bound value.
    auto smallInfo = browse::object();
    smallInfo.object["size"] = browse::string("1");
    try {
        db.insertPage(4, {{1, 1, 2, 1, 0, "", "", smallInfo}, {1, 1, 3, 1, 0, "", "", smallInfo}});
        return 12;
    } catch (const std::runtime_error&) {
        if (db.count() != 3 || db.chosen() != 3)
            return 13;
    }
    db.insertPage(4,
                  {{1, 1, 2, 1, 0, "", "", smallInfo}, {2, 1, 3, 1, 0, "", "", browse::object()}});
    db.arrange("size", false);
    if (order() != "43124" || db.chosen() != 3)
        return 14;
    db.clear();
    if (db.bytes() || db.count() || db.chosen())
        return 5;
    return 0;
}
