#include "server.h"

// sddl.h needs the Windows base declarations first.
// clang-format off
#include "common.h"
#include <sddl.h>
// clang-format on

#include "archive.h"
#include "config.h"
#include "history.h"
#include "mcp-version.h"
#include "openmailstudio/util/sha256.h"
namespace openmailstudio::gui::mcp {
void QueuedPaths::capture(const J& args) {
    auto remember = [&](const S& raw) {
        if (raw.find(':') == S::npos || files.contains(raw))
            return; // Session references are validated against the catalog.
        auto& entry = files[raw];
        try {
            auto path = local(raw);
            if (mailbox(path))
                entry = SourceStamp::metadata(path.native());
        } catch (const Error&) {
            // Let the job retain its per-source diagnostics for invalid inputs.
        }
    };
    if (auto source = args.at("source"))
        remember(source->text);
    if (auto sources = args.at("sources"))
        for (auto& source : sources->array)
            remember(source.text);
    try {
        fs::path parent;
        destination = args.at("directory") || args.at("output");
        if (args.at("directory"))
            parent = local(args.string_at("directory"), true);
        else if (args.at("output"))
            parent = local(args.string_at("output"), true).parent_path();
        else if (args.at("path")) {
            parent = local(args.string_at("path"));
            if (!fs::is_directory(ioPath(parent))) {
                remember(args.string_at("path"));
                return;
            }
        } else
            return;
        while (!fs::exists(ioPath(parent))) {
            require(parent.has_relative_path(), "not_found");
            parent = parent.parent_path();
        }
        directory = util::DirectoryStamp::read(parent.native());
        require(directory.has_value(), "access_denied");
    } catch (const Error& e) {
        error = e.code;
    } catch (const fs::filesystem_error&) {
        error = "io";
    }
}
void QueuedPaths::checkDirectory() const {
    if (!error.empty())
        throw Error{error};
    require(!directory || directory->current(),
            destination ? "destination_changed" : "source_changed");
}
namespace {
const std::vector<Tool> tools = {
    {"convert_ost_to_pst",
     "OST to new PST. Uncertain matches require confirmedOnly.",
     true,
     {{"source!", "string"},
      {"output!", "string"},
      {"query", "string"},
      {"sender", "string"},
      {"from", "string"},
      {"until", "string"},
      {"folder", "string"},
      {"subfolders", "boolean"},
      {"includeBody", "boolean"},
      {"confirmedOnly", "boolean"},
      {"resume", "boolean"},
      {"requestId!", "string"}}},
    {"split_pst",
     "Split to new PSTs by year, month, range (from/until), folder or size (bytes). output is the "
     "base name.",
     true,
     {{"source!", "string"},
      {"output!", "string"},
      {"mode!", "string"},
      {"from", "string"},
      {"until", "string"},
      {"bytes", "integer"},
      {"requestId!", "string"},
      {"resume", "boolean"}}},
    {"merge_pst",
     "Merge PSTs in order to a new PST. Preserve folders and duplicates unless requested.",
     true,
     {{"sources!", "array"},
      {"output!", "string"},
      {"combine", "boolean"},
      {"deduplicate", "boolean"},
      {"requestId!", "string"},
      {"resume", "boolean"}}},
    {"check_pst", "Check PST structure without repair.", false, {{"source!", "string"}}},
    {"repair_pst",
     "Recover confirmed items to a new PST.",
     true,
     {{"source!", "string"}, {"output!", "string"}, {"requestId!", "string"}}},
    {"export_attachments",
     "Save all using search resultId without paging, or select attachments or messages. "
     "groupBy month or sender. Deduplicate only on request.",
     true,
     {{"attachments", "array"},
      {"messages", "array"},
      {"resultId", "string"},
      {"groupBy", "string"},
      {"waitMs", "integer"},
      {"deduplicate", "boolean"},
      {"allowPartial", "boolean"},
      {"directory!", "string"},
      {"requestId!", "string"}}},
    {"find_duplicate_attachments",
     "Group duplicate files by content from attachment resultId without changes. "
     "Join groups by firstGroupIndex across nextGroupMemberOffset pages.",
     false,
     {{"resultId!", "string"}, {"allowPartial", "boolean"}}},
    {"export_manifest",
     "Save all resultId metadata to CSV without bodies or paging.",
     true,
     {{"resultId!", "string"},
      {"directory!", "string"},
      {"requestId!", "string"},
      {"allowPartial", "boolean"}}},
    {"export_messages",
     "Save eml or msg. Use resultId for all matches without paging, or messages or folder.",
     true,
     {{"messages", "array"},
      {"resultId", "string"},
      {"folder", "string"},
      {"subfolders", "boolean"},
      {"allowPartial", "boolean"},
      {"format!", "string"},
      {"waitMs", "integer"},
      {"directory!", "string"},
      {"requestId!", "string"}}},
    {"get_mailbox_info",
     "Inspect a mailbox path or source reference.",
     false,
     {{"source!", "string"}}},
    {"list_folders",
     "List folder references and counts.",
     false,
     {{"source!", "string"}, {"pageSize", "integer"}}},
    {"search_messages",
     "Search paths or refs. Use view=count for totals or bulk export via resultId. "
     "Summary defaults to 5; set pageSize as needed. Inclusive local YYYY-MM-DD.",
     false,
     {{"sources!", "array"},
      {"query", "string"},
      {"subject", "string"},
      {"sender", "string"},
      {"recipient", "string"},
      {"includeBody", "boolean"},
      {"view", "string"},
      {"from", "string"},
      {"until", "string"},
      {"folder", "string"},
      {"subfolders", "boolean"},
      {"pageSize", "integer"}}},
    {"get_message",
     "Read metadata or selected fields (body, headers, attachments). UTF-16 defaults: 512 preview, "
     "4096 on nextOffset or nextHeaderOffset.",
     false,
     {{"message!", "string"}, {"fields", "array"}, {"offset", "integer"}, {"length", "integer"}}},
    {"search_attachments",
     "Metadata only. Wildcard name, types e.g. pdf/excel, inclusive local YYYY-MM-DD. "
     "Use view=count for totals or bulk export via resultId. Summary defaults to 5.",
     false,
     {{"sources!", "array"},
      {"name", "string"},
      {"types", "array"},
      {"view", "string"},
      {"minBytes", "integer"},
      {"maxBytes", "integer"},
      {"sender", "string"},
      {"subject", "string"},
      {"from", "string"},
      {"until", "string"},
      {"folder", "string"},
      {"subfolders", "boolean"},
      {"pageSize", "integer"}}},
    {"get_results",
     "Fetch a page by resultId. Omit cursor to start, else use nextCursor. view=detail for full "
     "rows.",
     false,
     {{"resultId!", "string"}, {"cursor", "string"}, {"pageSize", "integer"}, {"view", "string"}}},
    {"find_mailboxes",
     "List OST/PST at an absolute local path. Recurse only on request.",
     false,
     {{"path!", "string"}, {"recursive", "boolean"}, {"pageSize", "integer"}}},
    {"get_job_status",
     "Progress only. Use get_job_report for results.",
     false,
     {{"jobId!", "string"}}},
    {"cancel_job", "Cancel at a safe point.", true, {{"jobId!", "string"}}},
    {"get_job_report",
     "Only poll queued/running/cancelling. Partial is final; report failures. "
     "For more paths use outputOffset, for duplicate groups pass nextGroupMemberOffset as "
     "groupMemberOffset.",
     false,
     {{"jobId!", "string"},
      {"waitMs", "integer"},
      {"outputOffset", "integer"},
      {"groupMemberOffset", "integer"}}}};
struct Account {
    W sid;
    fs::path home;
    Handle gate;
    Account(bool store) {
        Handle token;
        require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token.h), "identity");
        BYTE data[1024];
        DWORD bytes;
        require(GetTokenInformation(token.h, TokenUser, data, sizeof data, &bytes), "identity");
        LPWSTR raw = nullptr;
        require(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data)->User.Sid, &raw),
                "identity");
        sid = raw;
        LocalFree(raw);
        PSECURITY_DESCRIPTOR sd = nullptr;
        require(ConvertStringSecurityDescriptorToSecurityDescriptorW(
                    (L"D:P(A;;GA;;;" + sid + L")").c_str(), SDDL_REVISION_1, &sd, nullptr),
                "identity");
        SECURITY_ATTRIBUTES sa{sizeof sa, sd, FALSE};
        gate.reset(CreateMutexW(&sa, FALSE, (L"Local\\OpenMailStudio.MCP." + sid).c_str()));
        LocalFree(sd);
        require(gate.valid(), "busy");
        home = registrationHome(fs::path(env(L"LOCALAPPDATA")), store);
        if (!store && !env(L"OPENMAILSTUDIO_MCP_TEST_HOME").empty())
            home = env(L"OPENMAILSTUDIO_MCP_TEST_HOME");
    }
};
struct Service : Archive {
    // Object keys are ordered by Json. Array order, field types and values
    // remain significant even when the original argument tree has been freed.
    static util::Sha256Digest fingerprint(const J& value) {
        auto bytes = encode(value);
        util::Sha256 hash;
        require(hash.update({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()}).ok(),
                "system");
        return hash.digest();
    }
    struct Write {
        std::shared_ptr<Job> job;
        util::Sha256Digest arguments;
    };
    std::map<S, Write> writes;
    // Only the runner publishes successful reads. Share their immutable data
    // after reading the live source, never as a substitute for a new read.
    std::map<util::Sha256Digest, std::shared_ptr<const J>> messageReports;
    std::shared_ptr<const J> shareRead(const J& value) {
        auto& stored = messageReports[fingerprint(value)];
        if (!stored)
            stored = std::make_shared<const J>(value);
        else if (*stored != value)
            return {};
        return stored;
    }
    std::map<S, std::weak_ptr<Job>> requests;
    Account account;
    History log;
    std::jthread monitor;
    S token, client = "local";
    bool valid() { return token.empty() || registration(account.home, token) == client; }
    std::map<S, std::shared_ptr<Job>> jobs;
    std::deque<std::shared_ptr<Job>> queue;
    std::mutex lock;
    std::condition_variable ready;
    bool closing = false;
    std::thread runner;
    explicit Service(bool packaged) : account(packaged), log(account.home) {
        publish = [this] { require(valid(), "revoked"); };
    }
    void finish(Job& job, J result, const S& status, const Catalog* catalog) {
        job.submitted = {};
        try {
            log.end(job, result, status, catalog);
        } catch (...) {
            result.object["historyError"] = boolean(true);
        }
        job.args = {};
        if (result.at("resultId") && job.restorePage) {
            result.object.erase("rows");
            result.object.erase("perSource");
            result.object.erase("skipped");
        }
        std::shared_ptr<const J> message, attachments;
        if (job.name == "get_message" && status == "succeeded") {
            try {
                // Body and header offsets change across pages of the same
                // message. Their attachment metadata stays identical.
                if (auto parts = result.at("attachments")) {
                    attachments = shareRead(*parts);
                    if (attachments)
                        result.object.erase("attachments");
                }
                message = shareRead(result);
            } catch (...) {
                // Sharing is optional. Publish the original result even if indexing failed.
            }
        }
        {
            std::lock_guard guard(job.lock);
            job.messageAttachments = std::move(attachments);
            if (message)
                job.messageReport = std::move(message);
            else
                job.report = std::move(result);
            job.status = status;
        }
        job.finished.notify_all();
    }
    void connected() {
        log.connect(client);
        monitor = std::jthread([this](std::stop_token stop) {
            auto retryAt = GetTickCount64() + 1000;
            while (!stop.stop_requested()) {
                Sleep(75);
                try {
                    std::vector<std::shared_ptr<Job>> active, withdrawn;
                    {
                        std::lock_guard guard(lock);
                        // Removing a queued job under the runner's lock gives the
                        // monitor sole ownership of its cancellation report.
                        std::erase_if(queue, [&](const auto& job) {
                            if (!job->cancel)
                                return false;
                            withdrawn.push_back(job);
                            return true;
                        });
                        for (auto& [_, job] : jobs) {
                            std::lock_guard hold(job->lock);
                            if (job->status == "queued" || job->status == "running" ||
                                job->status == "cancelling")
                                active.push_back(job);
                        }
                    }
                    for (auto& job : withdrawn)
                        finish(*job, obj(), "cancelled", nullptr);
                    bool revoke = !valid();
                    if (revoke || GetTickCount64() / 75 % 14 == 0)
                        log.releaseCleared(revoke);
                    for (auto& job : active) {
                        if (revoke)
                            job->view(false, true);
                        log.tick(*job);
                    }
                    if (GetTickCount64() >= retryAt) {
                        retryAt = GetTickCount64() + 1000;
                        log.retryCompletions();
                    }
                } catch (...) {
                }
            }
        });
    }
    ~Service() {
        monitor.request_stop();
        {
            std::lock_guard guard(lock);
            closing = true;
            for (auto& [k, j] : jobs)
                j->view(false, true);
        }
        ready.notify_one();
        if (runner.joinable())
            runner.join();
        if (monitor.joinable())
            monitor.join();
        try {
            if (state == 2)
                log.disconnect(log.session);
        } catch (...) {
        }
    }
    J discover(Job& job) {
        auto p = local(job.args.string_at("path"));
        job.submitted.checkSource(job.args.string_at("path"), p);
        FrozenRows rows;
        J skipped = array();
        NewSources sources(*this);
        auto add = [&](const fs::path& file) {
            auto stamp = SourceStamp::metadata(file.native());
            if (!stamp) {
                if (skipped.array.size() < 100)
                    skipped.array.push_back(str(utf(file.filename().native())));
                return;
            }
            auto key = sources.add(file);
            stamps.emplace(key, *stamp);
            rows.emplace_back(obj({{"source", str(key)},
                                   {"name", str(utf(file.filename().native()))},
                                   {"format", str(utf(lower(file.extension().native()).substr(1)))},
                                   {"bytes", number(fs::file_size(ioPath(file)))}}));
            ++job.progress;
        };
        if (fs::is_regular_file(ioPath(p))) {
            require(mailbox(p), "unsupported_format");
            add(p);
        } else {
            require(fs::is_directory(ioPath(p)), "not_directory");
            std::deque<fs::path> dirs{p};
            while (!dirs.empty() && !job.cancel) {
                auto next = dirs.front();
                dirs.pop_front();
                std::error_code ec;
                for (fs::directory_iterator it(ioPath(next), ec), end; !ec && it != end && !job.cancel;
                     it.increment(ec)) {
                    // Keep the validated DOS spelling in the catalog for later local() checks.
                    auto file = next / it->path().filename();
                    auto attr = GetFileAttributesW(ioPath(file).c_str());
                    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT) ||
                        !component(file.filename().native())) {
                        if (skipped.array.size() < 100)
                            skipped.array.push_back(str(utf(file.filename().native())));
                        continue;
                    }
                    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
                        if (bool_at(job.args, "recursive")) {
                            require(dirs.size() < 50000, "result_limit");
                            dirs.push_back(file);
                        }
                    } else if (mailbox(file))
                        add(file);
                }
                if (ec && skipped.array.size() < 100)
                    skipped.array.push_back(str(utf(next.filename().native())));
            }
        }
        job.submitted.checkDirectory();
        auto result =
            freeze(job, std::move(rows),
                   obj({{"skipped", skipped},
                        {"coverage", str(skipped.array.empty() ? "complete" : "partial")}}));
        sources.pending.clear();
        return result;
    }
    void run() {
        for (;;) {
            std::shared_ptr<Job> j;
            {
                std::unique_lock guard(lock);
                ready.wait(guard, [&] { return closing || !queue.empty(); });
                if (queue.empty())
                    return;
                j = queue.front();
                queue.pop_front();
            }
            J result;
            S status = "succeeded";
            bool held = false;
            try {
                while (!j->cancel) {
                    auto r = WaitForSingleObject(account.gate.h, 50);
                    if (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED) {
                        held = true;
                        break;
                    }
                    require(r == WAIT_TIMEOUT, "busy");
                }
                {
                    std::lock_guard guard(j->lock);
                    require(!j->cancel, "cancelled");
                    j->status = "running";
                }
                try {
                    log.tick(*j);
                } catch (const Error&) {
                    // Progress is best effort. The monitor retries on its next tick.
                }
                activeJob = j.get();
                require(valid(), "revoked");
                j->submitted.checkDirectory();
                result =
                    j->name.ends_with("_pst")      ? archive(*j)
                    : j->name == "find_mailboxes"  ? discover(*j)
                    : j->name == "export_messages" ? save(*j)
                    : j->name == "export_manifest" ? manifest(*j)
                    : j->name == "find_duplicate_attachments" || j->name == "export_attachments"
                        ? attachments(*j)
                        : query(*j);
                if (result.at("cancelled") || (j->cancel && !result.at("saved")))
                    status = "cancelled";
                else if (result.string_at("coverage") == "partial")
                    status = "partial";
            } catch (const Error& e) {
                status = e.code == "cancelled" ? "cancelled" : "failed";
                result = e.code == "cancelled" ? obj() : failure(e.code);
            } catch (...) {
                status = "failed";
                result = failure("io");
            }
            activeJob = nullptr;
            if (held)
                ReleaseMutex(account.gate.h);
            finish(*j, std::move(result), status, this);
        }
    }
    J report(const std::shared_ptr<Job>& job, uint64_t waitMs, std::optional<uint64_t> offset = {},
             std::optional<uint64_t> memberOffset = {}) {
        job->wait(waitMs);
        require(valid(), "revoked");
        return job->view(true, false, offset, memberOffset);
    }
    J call(const J& params, const S& rpc) {
        require(valid(), "revoked");
        auto op = params.string_at("name");
        auto it = std::find_if(tools.begin(), tools.end(), [&](auto& t) { return t.name == op; });
        require(it != tools.end(), "unknown_tool");
        auto args = params.at("arguments") ? *params.at("arguments") : obj();
        it->verify(args);
        if (args.at("jobId")) {
            auto job = jobs.find(args.string_at("jobId"));
            require(job != jobs.end(), "unknown_job");
            if (op == "get_job_report")
                return report(job->second, args.uint_at("waitMs").value_or(1000),
                              args.uint_at("outputOffset"), args.uint_at("groupMemberOffset"));
            return job->second->view(false, op == "cancel_job");
        }
        auto request = args.string_at("requestId");
        const auto waitMs = args.uint_at("waitMs").value_or(300);
        auto signature = request.empty() ? util::Sha256Digest{} : fingerprint(args);
        std::unique_lock guard(lock);
        if (!request.empty() && writes.contains(request)) {
            const auto& prior = writes.at(request);
            require(prior.job->name == op && prior.arguments == signature, "idempotency_conflict");
            guard.unlock();
            return report(prior.job, 0);
        }
        require(queue.size() < 32 && jobs.size() < 1024, "busy");
        auto j = std::make_shared<Job>(op, std::move(args));
        // The stdio dispatcher is the only submitter. Avoid holding the runner
        // and cancellation monitor's lock across filesystem I/O.
        guard.unlock();
        j->submitted.capture(j->args);
        guard.lock();
        log.start(*j);
        jobs.emplace(j->key, j);
        queue.push_back(j);
        if (!request.empty())
            writes.emplace(request, Write{j, signature});
        requests[rpc] = j;
        if (!runner.joinable())
            runner = std::thread([this] { run(); });
        guard.unlock();
        ready.notify_one();
        return report(j, waitMs);
    }
    int state = 0;
    S dispatch(std::string_view line) {
        auto msg = parse_json(line);
        J reply = obj({{"jsonrpc", str("2.0")}, {"id", J{}}});
        auto error = [&](int code, S text) {
            auto n = number(0);
            n.text = std::to_string(code);
            reply.object["error"] = obj({{"code", n}, {"message", str(text)}});
            return encode(reply);
        };
        if (!msg)
            return error(-32700, "Parse error");
        auto rid = msg->at("id");
        auto method = msg->string_at("method");
        if (msg->string_at("jsonrpc") != "2.0" || method.empty())
            return error(-32600, "Invalid request");
        if (!rid) {
            if (method == "notifications/cancelled" && msg->at("params")) {
                if (auto target = msg->at("params")->at("requestId")) {
                    auto it = requests.find(encode(*target));
                    if (it != requests.end())
                        if (auto job = it->second.lock())
                            job->view(false, true);
                }
            }
            if (method == "notifications/initialized" && state == 1) {
                connected();
                state = 2;
            }
            return {};
        }
        if (rid->kind != K::kString && rid->kind != K::kNumber)
            return error(-32600, "Invalid id");
        if (rid->text.size() > 256)
            return error(-32600, "Invalid id");
        reply.object["id"] = *rid;
        auto p = msg->at("params");
        J r = obj();
        if (method == "initialize" && !state) {
            if (!p || !p->at("protocolVersion") || p->at("protocolVersion")->kind != K::kString)
                return error(-32602, "Invalid protocol version");
            if (token.empty() && p->at("clientInfo")) {
                auto label = lower(wide(p->at("clientInfo")->string_at("name")));
                if (label.find(L"codex") != W::npos)
                    client = "codex";
                else if (label.find(L"claude") != W::npos)
                    client = "claude";
                else if (label.find(L"deepseek") != W::npos)
                    client = "deepseek";
            }
            S version = p->string_at("protocolVersion");
            if (version != "2024-11-05" && version != "2025-03-26" && version != "2025-06-18" &&
                version != "2025-11-25")
                version = "2025-11-25";
            r = obj(
                {{"protocolVersion", str(version)},
                 {"capabilities", obj({{"tools", obj()}})},
                 {"instructions",
                  str("OpenMailStudio reads local OST/PST files. "
                      "Check coverage. sourceIndex is zero-based in perSource. "
                      "Unique requestId per write. Poll get_job_report only while pending. "
                      "Partial is final; report counts without retrying.")},
                 {"serverInfo", obj({{"name", str("openmailstudio")},
                                     {"version", str(OPENMAILSTUDIO_MCP_VERSION)}})}});
            state = 1;
        } else if (method == "ping") {
        } else if (state != 2)
            return error(-32002, "Initialize first");
        else if (method == "tools/list") {
            auto list = array();
            for (auto& t : tools)
                list.array.push_back(t.describe());
            r.object["tools"] = list;
        } else if (method == "tools/call") {
            if (!p || p->kind != K::kObject)
                return error(-32602, "Invalid params");
            J value;
            try {
                value = call(*p, encode(*rid));
            } catch (const Error& e) {
                value = failure(e.code);
            } catch (...) {
                value = failure("io");
            }
            if (encode(value).size() > 480000)
                value = failure("result_limit");
            r = obj(
                {{"isError", boolean(value.at("error") != nullptr)},
                 {"content", arr({obj({{"type", str("text")}, {"text", str(encode(value))}})})}});
        } else
            return error(-32601, "Method not found");
        reply.object["result"] = std::move(r);
        return encode(reply);
    }
};
} // namespace
int serve(int argc, wchar_t** argv, bool packaged, bool development) {
    if (argc != 2 && argc != 3)
        return 2;
    if ((!development || packaged) && argc != 3)
        return 5;
    try {
        Service service(packaged);
        if (argc == 3) {
            service.token = utf(argv[2]);
            service.client = registration(service.account.home, service.token);
            if (service.client.empty())
                return 5;
        }
        HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
        S line;
        char buf[8192];
        DWORD got = 0;
        bool overflow = false;
        while (ReadFile(in, buf, sizeof buf, &got, nullptr) && got) {
            for (DWORD i = 0; i < got; ++i) {
                if (buf[i] != '\n') {
                    if (line.size() < 256 * 1024)
                        line += buf[i];
                    else
                        overflow = true;
                    continue;
                }
                S result = service.dispatch(overflow ? std::string_view{} : line);
                line.clear();
                overflow = false;
                if (result.empty())
                    continue;
                result += '\n';
                for (size_t pos = 0; pos < result.size();) {
                    DWORD wrote = 0;
                    if (!WriteFile(out, result.data() + pos, DWORD(result.size() - pos), &wrote,
                                   nullptr) ||
                        !wrote)
                        return 1;
                    pos += wrote;
                }
            }
        }
        return 0;
    } catch (...) {
        return 1;
    }
}
} // namespace openmailstudio::gui::mcp
