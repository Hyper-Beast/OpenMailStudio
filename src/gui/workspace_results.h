#pragma once
#include <charconv>
#include <set>
#include <stdexcept>
#include <vector>
#include <windows.h>
#include <winsqlite/winsqlite3.h>

#include "browse_protocol.h"

namespace openmailstudio::gui::ws {
// One private, delete-on-close SQLite temporary database per query. The sort
// index is populated a page at a time, so paging never needs a full sort.
class WorkspaceResults {
    sqlite3* db = nullptr;
    std::string order;
    std::set<uint64_t> hidden;
    // Only validated native source IDs are interpolated. Keep the ranked index intact.
    std::string visibility(const char* prefix) const {
        if (hidden.empty())
            return {};
        std::string sql(prefix);
        sql += "src NOT IN (";
        for (auto id : hidden)
            sql += std::to_string(id) + ",";
        sql.back() = ')';
        return sql;
    }
    uint64_t serial = 0;
    static void check(int rc) {
        if (rc != SQLITE_OK)
            throw std::runtime_error(rc == SQLITE_FULL || rc == SQLITE_IOERR ? "workspace.disk"
                                                                             : "workspace.index");
    }
    struct Statement {
        sqlite3_stmt* stmt = nullptr;
        Statement(sqlite3* db, const std::string& sql) {
            check(sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr));
        }
        ~Statement() { sqlite3_finalize(stmt); }
        void reset() {
            check(sqlite3_reset(stmt));
            check(sqlite3_clear_bindings(stmt));
        }
        void bind(int n, uint64_t value) {
            check(sqlite3_bind_int64(stmt, n, static_cast<sqlite3_int64>(value)));
        }
        void bind(int n, const std::string& s) {
            check(sqlite3_bind_text(stmt, n, s.c_str(), static_cast<int>(s.size()),
                                    SQLITE_TRANSIENT));
        }
        bool next() {
            int rc = sqlite3_step(stmt);
            if (rc == SQLITE_ROW)
                return true;
            if (rc != SQLITE_DONE)
                check(rc);
            return false;
        }
        uint64_t num(int n) const { return static_cast<uint64_t>(sqlite3_column_int64(stmt, n)); }
        std::string text(int n) const {
            auto p = reinterpret_cast<const char*>(sqlite3_column_text(stmt, n));
            if (!p)
                throw std::runtime_error("workspace.index");
            return {p, static_cast<size_t>(sqlite3_column_bytes(stmt, n))};
        }
    };
    void exec(const std::string& sql) {
        check(sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr));
    }
    template <class Write> void transaction(Write write) {
        checkSpace();
        exec("BEGIN");
        try {
            write();
            exec("COMMIT");
        } catch (...) {
            sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
            throw;
        }
    }
    uint64_t scalar(const std::string& sql) const {
        Statement s(db, sql);
        return s.next() ? s.num(0) : 0;
    }

  public:
    WorkspaceResults() = default;
    WorkspaceResults(const WorkspaceResults&) = delete;
    ~WorkspaceResults() { clear(); }
    void swap(WorkspaceResults& other) noexcept {
        std::swap(db, other.db);
        order.swap(other.order);
        hidden.swap(other.hidden);
        // Keep the monotonic reference counter across query replacements.
    }
    void clear() {
        hidden.clear();
        if (db)
            sqlite3_close_v2(std::exchange(db, nullptr));
    }
    static uint64_t decimal(const std::string& s) {
        uint64_t n = 0;
        auto end = s.data() + s.size();
        auto r = std::from_chars(s.data(), end, n);
        return r.ec == std::errc{} && r.ptr == end ? n : 0;
    }
    static void checkSpace() {
        std::wstring path(32768, L'\0');
        auto length = GetTempPathW(static_cast<DWORD>(path.size()), path.data());
        ULARGE_INTEGER free{};
        if (!length || length >= path.size() ||
            !GetDiskFreeSpaceExW(path.c_str(), &free, nullptr, nullptr) ||
            free.QuadPart < (4ull << 20))
            throw std::runtime_error("workspace.disk");
    }
    void reset(std::string sort, bool descending, uint64_t cap = 512ull << 20) {
        checkSpace();
        clear();
        check(sqlite3_open("", &db));
        exec("PRAGMA page_size=4096; PRAGMA cache_size=-2048; PRAGMA mmap_size=0;"
             "PRAGMA journal_mode=DELETE; PRAGMA synchronous=OFF; PRAGMA temp_store=FILE;"
             "PRAGMA max_page_count=" +
             std::to_string(cap / 4096));
        exec("CREATE TABLE hits(id INTEGER PRIMARY KEY,src INTEGER,k INTEGER,folder INTEGER,"
             "msg INTEGER,part INTEGER,stamp TEXT,title TEXT,sender TEXT,bytes INTEGER,info "
             "TEXT,chosen INTEGER "
             "DEFAULT 0,"
             "UNIQUE(src,k))");
        order.clear();
        arrange(sort, descending);
        exec("CREATE INDEX selected_hits ON hits(src,k) WHERE chosen=1");
    }
    // Change only the disposable sort index. References and selections are stable.
    void arrange(const std::string& sort, bool descending) {
        if (!db)
            return;
        std::string next = sort == "title"    ? "(title=''),title COLLATE NOCASE"
                           : sort == "sender" ? "(sender=''),sender COLLATE NOCASE"
                           : sort == "size"   ? "(bytes IS NULL),bytes"
                           : sort == "source" ? "src"
                                              : "(stamp=''),stamp";
        next += descending ? " DESC" : " ASC";
        next += ",src,folder,msg,part,k";
        if (next == order)
            return;
        transaction([&] {
            exec("DROP INDEX IF EXISTS ranked");
            exec("CREATE INDEX ranked ON hits(" + next + ")");
        });
        order.swap(next);
    }
    uint64_t bytes() const { return db ? scalar("PRAGMA page_count") * 4096 : 0; }
    void hide(std::set<uint64_t> ids) { hidden = std::move(ids); }
    bool visible(uint64_t src) const { return !hidden.contains(src); }
    uint64_t count() const {
        return db ? scalar("SELECT count(*) FROM hits" + visibility(" WHERE ")) : 0;
    }
    uint64_t chosen(uint64_t src = 0) const {
        if (!db || !visible(src))
            return 0;
        return scalar("SELECT count(*) FROM hits WHERE chosen=1" +
                      (src ? " AND src=" + std::to_string(src) : visibility(" AND ")));
    }
    void erase(uint64_t src) {
        if (db)
            exec("DELETE FROM hits WHERE src=" + std::to_string(src));
    }
    struct Entry {
        uint64_t key, folder, message, part, time;
        std::string title, sender;
        Json info;
    };
    // A worker page is bounded. Commit it as one unit before exposing its count,
    // without holding a transaction while waiting for another worker response.
    void insertPage(uint64_t src, std::vector<Entry> entries) {
        if (entries.empty())
            return;
        transaction([&] {
            Statement row(
                db, "INSERT INTO hits(id,src,k,folder,msg,part,stamp,title,sender,info,bytes) "
                    "VALUES(?,?,?,?,?,?,?,?,?,?,?)");
            for (auto& e : entries) {
                auto stamp = std::to_string(e.time);
                e.info.object["date"] = browse::string(stamp);
                e.info.object["source"] = browse::string(std::to_string(src));
                e.info.object["title"] = browse::string(e.title);
                e.info.object["sender"] = browse::string(e.sender);
                row.bind(1, ++serial);
                row.bind(2, src);
                row.bind(3, e.key);
                row.bind(4, e.folder);
                row.bind(5, e.message);
                row.bind(6, e.part);
                row.bind(7, e.time ? std::string(20 - stamp.size(), '0') + stamp : std::string{});
                row.bind(8, e.title);
                row.bind(9, e.sender);
                row.bind(10, browse::encode(e.info));
                if (e.info.at("size"))
                    row.bind(11, decimal(e.info.string_at("size")));
                row.next();
                row.reset();
            }
        });
    }
    struct Hit {
        uint64_t id, src, key, folder, message, part;
    };
    Hit find(uint64_t id) const {
        if (!db || !id)
            return {};
        Statement row(db, "SELECT src,k,folder,msg,part FROM hits WHERE id=?");
        row.bind(1, id);
        if (!row.next())
            return {};
        return {id, row.num(0), row.num(1), row.num(2), row.num(3), row.num(4)};
    }
    uint64_t nextSelected(uint64_t src, uint64_t after) const {
        if (!db || !visible(src))
            return 0;
        Statement row(db, "SELECT k FROM hits WHERE src=? AND k>? AND chosen=1 ORDER BY k LIMIT 1");
        row.bind(1, src);
        row.bind(2, after);
        return row.next() ? row.num(0) : 0;
    }
    bool same(uint64_t src, uint64_t key, uint64_t folder, uint64_t message, uint64_t part) const {
        Statement row(db, "SELECT folder,msg,part FROM hits WHERE src=? AND k=?");
        row.bind(1, src);
        row.bind(2, key);
        return row.next() && row.num(0) == folder && row.num(1) == message && row.num(2) == part;
    }
    bool select(uint64_t id, bool value) {
        checkSpace();
        auto hit = find(id);
        if (!db || (id && (!hit.id || !visible(hit.src))))
            return false;
        exec(std::string("UPDATE hits SET chosen=") + (value ? "1" : "0") +
             (id ? " WHERE id=" + std::to_string(id) : visibility(" WHERE ")));
        return true;
    }
    Json page(uint64_t offset) const {
        auto rows = browse::array();
        if (!db)
            return rows;
        Statement s(db, "SELECT id,info,chosen FROM hits INDEXED BY ranked" +
                            visibility(" WHERE ") + " ORDER BY " + order + " LIMIT 100 OFFSET ?");
        s.bind(1, offset);
        size_t bytes = 0;
        while (s.next()) {
            auto text = s.text(1);
            if ((bytes += text.size() + 100) > 768 * 1024)
                break;
            auto item = parse_json(text);
            if (!item)
                throw std::runtime_error("workspace.index");
            item->object["ref"] = browse::string(std::to_string(s.num(0)));
            item->object["selected"] = browse::boolean(s.num(2) != 0);
            rows.array.push_back(std::move(*item));
        }
        return rows;
    }
};
} // namespace openmailstudio::gui::ws
