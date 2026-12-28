#pragma once
#include <winsqlite/winsqlite3.h>

#include "openmailstudio/util/sha256.h"

#include "query.h"
namespace openmailstudio::gui::mcp {
struct History {
    sqlite3* db = nullptr;
    std::recursive_mutex lock;
    static constexpr int timeoutMs = 3000;
    // Used under lock. A busy history database can defer progress and terminal
    // counts, but must not block cancellation for several seconds per job.
    struct BackgroundWrite {
        sqlite3* db;
        explicit BackgroundWrite(sqlite3* handle, int waitMs = 25) : db(handle) {
            sqlite3_busy_timeout(db, waitMs);
        }
        ~BackgroundWrite() { sqlite3_busy_timeout(db, timeoutMs); }
    };
    S session = id(), client;
    std::multimap<S, std::unique_ptr<Handle>> details;
    static uint64_t now() {
        FILETIME ft{};
        GetSystemTimeAsFileTime(&ft);
        return ((uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 10000 - 11644473600000ull;
    }
    static uint64_t born(HANDLE p) {
        FILETIME ft{}, end, k, u;
        if (!GetProcessTimes(p, &ft, &end, &k, &u))
            return 0;
        return (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    }
    void sql(const S& text) {
        require(sqlite3_exec(db, text.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK,
                "history_io");
    }
    struct Stmt {
        sqlite3_stmt* s = nullptr;
        Stmt(History& h, const char* text, std::initializer_list<S> values = {}) {
            require(sqlite3_prepare_v2(h.db, text, -1, &s, nullptr) == SQLITE_OK, "history_io");
            int i = 0;
            for (auto& v : values)
                sqlite3_bind_text(s, ++i, v.data(), int(v.size()), SQLITE_TRANSIENT);
        }
        bool step() {
            auto rc = sqlite3_step(s);
            require(rc == SQLITE_ROW || rc == SQLITE_DONE, "history_io");
            return rc == SQLITE_ROW;
        }
        S get(int i) {
            auto p = sqlite3_column_text(s, i);
            return p ? reinterpret_cast<const char*>(p) : "";
        }
        uint64_t n(int i) { return uint64_t(sqlite3_column_int64(s, i)); }
        ~Stmt() { sqlite3_finalize(s); }
    };
    void exec(const char* q, std::initializer_list<S> args) {
        Stmt x(*this, q, args);
        x.step();
    }
    explicit History(const fs::path& home) {
        fs::create_directories(home);
        auto path = local(utf((home / "activity.db").native()), true);
        try {
            require(sqlite3_open(utf(path.native()).c_str(), &db) == SQLITE_OK, "history_io");
            sqlite3_busy_timeout(db, timeoutMs);
            sql("PRAGMA trusted_schema=OFF;"
                "CREATE TABLE IF NOT EXISTS receipts(digest TEXT PRIMARY KEY);"
                "CREATE TABLE IF NOT EXISTS live(s TEXT PRIMARY KEY,c TEXT,p INTEGER,b INTEGER);"
                "CREATE TABLE IF NOT EXISTS activity(k TEXT PRIMARY KEY,s TEXT,c TEXT,op TEXT,t "
                "INTEGER,z INTEGER DEFAULT 0,state TEXT,n INTEGER DEFAULT 0,total INTEGER DEFAULT "
                "0,saved INTEGER DEFAULT 0,skipped INTEGER DEFAULT 0,failed INTEGER DEFAULT "
                "0,error TEXT DEFAULT '');"
                "CREATE INDEX IF NOT EXISTS finished ON activity(z);");
            recover();
        } catch (...) {
            sqlite3_close(db);
            db = nullptr;
            throw;
        }
    }
    ~History() { sqlite3_close(db); }
    void prune() {
        sql("DELETE FROM activity WHERE rowid IN (SELECT rowid FROM activity WHERE z>0 ORDER BY z "
            "DESC,rowid DESC LIMIT -1 OFFSET 500)");
    }
    void recover() {
        std::lock_guard guard(lock);
        Stmt rows(*this, "SELECT s,p,b FROM live");
        std::vector<S> stale;
        while (rows.step()) {
            Handle p(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                 DWORD(rows.n(1))));
            if (!p.valid() || born(p.h) != rows.n(2) || WaitForSingleObject(p.h, 0) != WAIT_TIMEOUT)
                stale.push_back(rows.get(0));
        }
        for (auto& s : stale)
            disconnect(s, true);
    }
    void connect(const S& name) {
        std::lock_guard guard(lock);
        client = name;
        sql("BEGIN IMMEDIATE");
        try {
            exec("INSERT INTO live VALUES(?,?,?,?)",
                 {session, client, std::to_string(GetCurrentProcessId()),
                  std::to_string(born(GetCurrentProcess()))});
            auto t = std::to_string(now());
            exec("INSERT INTO activity(k,s,c,op,t,z,state) VALUES(?,?,?,'connect',?,?,'connected')",
                 {id(), session, client, t, t});
            prune();
            sql("COMMIT");
        } catch (...) {
            sql("ROLLBACK");
            throw;
        }
    }
    void disconnect(const S& s, bool crash = false) {
        std::lock_guard guard(lock);
        auto t = std::to_string(now());
        sql("BEGIN IMMEDIATE");
        try {
            // Give the whole pending queue one normal lock timeout on EOF.
            // Recovery of a dead process cannot rely on its in-memory counts.
            if (s == session) {
                for (auto& row : pending) {
                    try {
                        writeCompletion(row);
                    } catch (const Error&) {
                        if (sqlite3_get_autocommit(db))
                            throw;
                    }
                }
            }
            exec("UPDATE activity SET state='interrupted',z=? WHERE s=? AND z=0", {t, s});
            exec("INSERT INTO activity(k,s,c,op,t,z,state) SELECT ?,s,c,'disconnect',?,?,? FROM "
                 "live WHERE s=?",
                 {id(), t, t, crash ? "interrupted" : "disconnected", s});
            exec("DELETE FROM live WHERE s=?", {s});
            prune();
            sql("COMMIT");
        } catch (...) {
            sql("ROLLBACK");
            throw;
        }
    }
    static W mapping(const S& key) { return L"Local\\OpenMailStudio.Detail." + wide(key); }
    // Publish immutable input and outcome separately. Only the UI reads these
    // session mappings. Never serialize either of them into SQLite or CSV.
    void remember(const Job& j, const J& view, bool outcome = false) {
        auto bytes = encode(view);
        if (bytes.size() >= 8192 || view.object.empty())
            return;
        auto h = std::make_unique<Handle>(CreateFileMappingW(
            INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 8192,
            mapping(outcome ? j.key + ".outcome" : j.key).c_str()));
        if (!h->valid() || GetLastError() == ERROR_ALREADY_EXISTS)
            return;
        if (auto ptr = MapViewOfFile(h->h, FILE_MAP_WRITE, 0, 0, 8192)) {
            memcpy(ptr, bytes.c_str(), bytes.size() + 1);
            UnmapViewOfFile(ptr);
            details.emplace(j.key, std::move(h));
        }
    }
    static S receiptPath(const S& text) {
        // Mirror local()'s component handling without touching the destination
        // or resolving traversal components before the worker validates them.
        fs::path path(wide(text));
        auto result = path.root_path();
        for (const auto& part : path.relative_path())
            if (!part.empty())
                result /= part;
        return utf(lower(result.make_preferred().native()));
    }
    static S receipt(const Job& j, const S& directory, const S& output) {
        auto input =
            encode(arr({str(j.name), j.args.object.at("requestId"), str(directory), str(output)}));
        util::Sha256 hash;
        require(hash.update({reinterpret_cast<const uint8_t*>(input.data()), input.size()}).ok(),
                "history_io");
        return util::sha256_hex(hash.digest());
    }
    void start(Job& j) {
        if (j.name == "get_results")
            return;
        std::lock_guard guard(lock);
        auto view =
            project(j.args, {"directory",   "output",      "query",    "name",      "from",
                             "until",       "subject",     "sender",   "recipient", "types",
                             "includeBody", "minBytes",    "maxBytes", "fields",    "format",
                             "groupBy",     "deduplicate", "mode",     "recursive", "subfolders"});
        if (j.args.at("folder"))
            view.object["folderOnly"] = boolean(true);
        if (j.name == "search_messages" && j.args.at("query"))
            view.object["includeBody"] = boolean(bool_at(j.args, "includeBody"));
        if (auto sources = j.args.at("sources"))
            view.object["sourceCount"] = number(sources->array.size());
        S digest, legacy;
        if (j.args.at("requestId")) {
            // Older receipts used the original spelling. Only digests survive restart.
            auto directory = j.args.string_at("directory"), output = j.args.string_at("output");
            digest = receipt(j, receiptPath(directory), receiptPath(output));
            legacy = receipt(j, directory, output);
        }
        // A rejected enqueue must not consume a request ID or evict an older receipt.
        sql("BEGIN IMMEDIATE");
        try {
            if (!digest.empty()) {
                exec("INSERT OR IGNORE INTO receipts SELECT ? WHERE NOT EXISTS "
                     "(SELECT 1 FROM receipts WHERE digest=?)",
                     {digest, legacy});
                require(sqlite3_changes(db) == 1, "reconcile_output");
                sql("DELETE FROM receipts WHERE rowid IN "
                    "(SELECT rowid FROM receipts ORDER BY rowid DESC LIMIT -1 OFFSET 500)");
            }
            exec("INSERT INTO activity(k,s,c,op,t,state) VALUES(?,?,?,?,?,'queued')",
                 {j.key, session, client, j.name, std::to_string(now())});
            remember(j, view);
            sql("COMMIT");
        } catch (...) {
            details.erase(j.key);
            sql("ROLLBACK");
            throw;
        }
    }
    void tick(Job& j) {
        if (j.name == "get_results")
            return;
        std::lock_guard guard(lock);
        BackgroundWrite timeout(db);
        auto state = j.view().string_at("status");
        if (state != "queued" && state != "running" && state != "cancelling")
            return;
        // Finish the read transaction before writing. Two processes upgrading
        // simultaneous shared locks would otherwise deadlock (SQLITE_BUSY).
        {
            Stmt row(*this, "SELECT state,n,total FROM activity WHERE k=? AND s=? AND z=0",
                     {j.key, session});
            if (!row.step())
                return;
            if (row.get(0) == "cancelling") {
                j.view(false, true);
                return;
            }
            if (state == row.get(0) && row.n(1) == j.progress && row.n(2) == j.total)
                return;
        }
        exec("UPDATE activity SET state=?,n=?,total=? WHERE k=? AND z=0 AND state!='cancelling'",
             {state, std::to_string(j.progress), std::to_string(j.total), j.key});
    }
    void releaseCleared(bool revoke) {
        std::lock_guard guard(lock);
        if (revoke)
            details.clear();
        if (details.empty())
            return;
        Stmt rows(*this, "SELECT k FROM activity WHERE s=?", {session});
        std::set<S> retained;
        while (rows.step())
            retained.insert(rows.get(0));
        std::erase_if(details, [&](auto& item) { return !retained.contains(item.first); });
    }
    // Retry only the final counters, never a completed job or its output operation.
    struct Completion {
        S key, status, processed, total, saved, skipped, failed, error, ended;
    };
    std::deque<Completion> pending;
    void writeCompletion(const Completion& row) {
        exec("UPDATE activity SET state=?,n=?,total=?,saved=?,skipped=?,failed=?,error=?,z=? "
             "WHERE k=? AND s=? AND z=0",
             {row.status, row.processed, row.total, row.saved, row.skipped, row.failed, row.error,
              row.ended, row.key, session});
    }
    void persist(const Completion& row) {
        // Once a write is deferred, try later rows without another lock wait.
        BackgroundWrite timeout(db, pending.empty() ? 25 : 0);
        sql("BEGIN IMMEDIATE");
        try {
            writeCompletion(row);
            prune();
            sql("COMMIT");
        } catch (...) {
            sql("ROLLBACK");
            throw;
        }
    }
    void retryCompletions() {
        std::lock_guard guard(lock);
        auto started = GetTickCount64();
        // Give each entry one turn. A row-specific error must not starve the
        // others, but do not multiply a database-wide lock timeout by queue size.
        for (auto left = pending.size(); left; --left) {
            try {
                persist(pending.front());
            } catch (const Error&) {
                pending.push_back(std::move(pending.front()));
                pending.pop_front();
                if (GetTickCount64() - started >= 75)
                    break;
                continue;
            }
            pending.pop_front();
        }
    }
    void end(Job& j, const J& data, const S& status, const Catalog* catalog) {
        if (j.name == "get_results")
            return;
        std::lock_guard guard(lock);
        // Catalog references belong to the worker. Resolve them here, never
        // on the thread that queues requests or in a later UI session.
        J outcome = obj(), names = array();
        uint64_t unknown = num(data, "unscannedMessages") + num(data, "uncertain") +
                           (data.at("unverifiedOutput") ? 1 : 0),
                 failedSources = 0;
        if (auto states = data.at("perSource")) {
            for (const auto& source : states->array) {
                unknown += num(source, "unknown");
                if (source.string_at("status") == "failed" || source.at("exportError"))
                    ++failedSources;
                if (auto name = source.at("name"); name && names.array.size() < 5)
                    names.array.push_back(*name);
            }
        }
        if (catalog && j.name == "get_message") {
            auto ref = catalog->refs.find(j.args.string_at("message"));
            if (ref != catalog->refs.end() && catalog->files.contains(ref->second.source))
                names.array.push_back(
                    str(utf(catalog->files.at(ref->second.source).filename().native())));
        }
        if (!names.array.empty())
            outcome.object["mailboxes"] = std::move(names);
        if (unknown)
            outcome.object["unknown"] = number(unknown);
        if (failedSources)
            outcome.object["failedSources"] = number(failedSources);
        remember(j, outcome, true);
        auto failed = num(data, "readFailed") + num(data, "writeFailed") + num(data, "unsupported");
        Completion row{j.key,
                       status,
                       std::to_string(data.uint_at("total").value_or(j.progress.load())),
                       std::to_string(j.total),
                       std::to_string(num(data, "saved")),
                       std::to_string(num(data, "duplicates")),
                       std::to_string(failed),
                       data.string_at(data.at("archiveError")  ? "archiveError"
                                      : data.at("exportError") ? "exportError"
                                                               : "error"),
                       std::to_string(now())};
        try {
            persist(row);
        } catch (...) {
            pending.push_back(std::move(row));
            throw;
        }
    }
    static J readMapping(const S& key) {
        Handle h(OpenFileMappingW(FILE_MAP_READ, FALSE, mapping(key).c_str()));
        if (!h.valid())
            return obj();
        auto p = static_cast<const char*>(MapViewOfFile(h.h, FILE_MAP_READ, 0, 0, 8192));
        if (!p)
            return obj();
        S data(p, strnlen_s(p, 8192));
        UnmapViewOfFile(p);
        return parse_json(data).value_or(obj());
    }
    static J sessionDetail(const S& key, bool finished) {
        auto result = readMapping(key);
        if (finished) {
            auto outcome = readMapping(key + ".outcome");
            result.object.insert(outcome.object.begin(), outcome.object.end());
        }
        return result;
    }
    J snapshot(size_t offset = 0, size_t limit = 500, bool forDisplay = false) {
        std::lock_guard guard(lock);
        recover();
        J online = obj(), rows = array(), sessions = array();
        Stmt connected(*this, "SELECT s,c FROM live");
        std::set<S> current;
        while (connected.step()) {
            current.insert(connected.get(0));
            auto name = connected.get(1);
            online.object[name] = number(num(online, name) + 1);
            sessions.array.push_back(
                obj({{"session", str(connected.get(0))}, {"client", str(name)}}));
        }
        // Filter before pagination. A new connection is visible in the live counters
        // immediately, but wait for a task or the grace period before showing its row.
        constexpr uint64_t briefMs = 2000;
        Stmt q(*this,
               "SELECT k,s,c,op,t,z,state,n,total,saved,skipped,failed,error FROM activity "
               "WHERE ?='all' OR s NOT IN ("
               " SELECT s FROM activity WHERE s IS NOT NULL GROUP BY s "
               " HAVING sum(op='connect')=1 AND ("
               "  (count(*)=1 AND max(t)>CAST(? AS INTEGER) AND s IN (SELECT s FROM live)) OR "
               "  (count(*)=2 AND sum(op='disconnect' AND state='disconnected')=1 "
               "   AND max(CASE WHEN op='disconnect' THEN t END) - "
               "       max(CASE WHEN op='connect' THEN t END) BETWEEN 0 AND CAST(? AS INTEGER))"
               " )) ORDER BY (z=0) DESC,t DESC,rowid DESC",
               {forDisplay ? "display" : "all", std::to_string(now() - briefMs),
                std::to_string(briefMs)});
        size_t history = 0;
        size_t budget = 192 * 1024;
        while (q.step()) {
            auto z = q.n(5);
            if (z) {
                if (history++ < offset || history > offset + limit)
                    continue;
            }
            auto t = q.n(4);
            auto until = z ? z : now();
            rows.array.push_back(obj({{"jobId", str(q.get(0))},
                                      {"session", str(q.get(1))},
                                      {"live", boolean(current.contains(q.get(1)))},
                                      {"client", str(q.get(2))},
                                      {"op", str(q.get(3))},
                                      {"time", number(t)},
                                      {"end", number(z)},
                                      {"duration", number(until >= t ? until - t : 0)},
                                      {"status", str(q.get(6))},
                                      {"processed", number(q.n(7))},
                                      {"total", number(q.n(8))},
                                      {"saved", number(q.n(9))},
                                      {"duplicates", number(q.n(10))},
                                      {"failed", number(q.n(11))},
                                      {"error", str(q.get(12))}}));
            if (forDisplay && budget && current.contains(q.get(1)) &&
                q.get(3) != "connect" && q.get(3) != "disconnect") {
                auto detail = sessionDetail(q.get(0), z != 0);
                detail.object.erase("directory");
                detail.object.erase("output");
                auto bytes = encode(detail).size();
                if (!detail.object.empty() && bytes <= budget) {
                    budget -= bytes;
                    rows.array.back().object["detail"] = std::move(detail);
                }
            }
        }
        return obj({{"online", online},
                    {"rows", rows},
                    {"sessions", sessions},
                    {"history", number(history)}});
    }
    J action(const S& op, const S& key) {
        if (op == "clear")
            sql("DELETE FROM activity WHERE z>0");
        else if (op == "cancel")
            exec("UPDATE activity SET state='cancelling' WHERE k=? AND z=0", {key});
        else if (op == "details") {
            Stmt q(*this, "SELECT z FROM activity JOIN live USING(s) WHERE k=?", {key});
            require(q.step(), "expired_reference");
            return sessionDetail(key, q.n(0) != 0);
        }
        return snapshot();
    }
};
} // namespace openmailstudio::gui::mcp
