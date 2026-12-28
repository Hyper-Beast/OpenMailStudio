#pragma once
#include <thread>

#include "../worker_startup.h"
#include "common.h"
namespace openmailstudio::gui::mcp {
inline thread_local Job* activeJob = nullptr;
// Never inherit the outer MCP transport or UI handles.
struct Child {
    Handle proc, send, receive, group;
    S pending;
    Child(const W& args) {
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        Handle input, output, err;
        // A complete request plus its cancellation byte must fit even before
        // the child starts reading. Otherwise sending the signal can itself hang.
        require(CreatePipe(&input.h, &send.h, &sa, DWORD(browse::kCommandBytes + 1)) &&
                    CreatePipe(&receive.h, &output.h, &sa, 0),
                "io");
        err.reset(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                              OPEN_EXISTING, 0, nullptr));
        WorkerStartup startup;
        require(err.valid() && startup.prepare(input.h, output.h, err.h), "io");
        auto exe = module();
        W command = quote_argument(exe) + L" " + args;
        require(startup.launch_owned(exe, std::move(command), proc.h, group.h), "launcher");
    }
    void write(S line) {
        line += '\n';
        DWORD n = 0;
        require(WriteFile(send.h, line.data(), DWORD(line.size()), &n, nullptr) && n == line.size(),
                "worker_failed");
    }
    S line() {
        for (;;) {
            auto end = pending.find('\n');
            if (end != S::npos) {
                auto data = pending.substr(0, end);
                pending.erase(0, end + 1);
                return data;
            }
            char buf[8192];
            DWORD n = 0;
            if (!ReadFile(receive.h, buf, sizeof buf, &n, nullptr) || !n)
                return {};
            pending.append(buf, n);
            require(pending.size() <= kMaxJsonBytes + sizeof buf, "worker_failed");
        }
    }
    DWORD finish() {
        send.reset();
        DWORD code = 1;
        require(WaitForSingleObject(proc.h, 30000) == WAIT_OBJECT_0 &&
                    GetExitCodeProcess(proc.h, &code),
                "worker_failed");
        return code;
    }
    ~Child() {
        send.reset();
        if (WaitForSingleObject(proc.h, 500) == WAIT_TIMEOUT)
            group.reset();
    }
};
inline uint64_t num(const J& v, const S& k) {
    return v.uint_at(k).value_or(0);
}
inline const J& at(const J& v, const S& k) {
    auto f = v.at(k);
    require(f != nullptr, "worker_failed");
    return *f;
}
struct Reader : Child {
    uint64_t seq = 0, generation = 0;
    S snapshot;
    Reader() : Child(L"--browse-worker") { call("hello"); }
    J call(const S& op, J data = obj()) {
        data.object["id"] = number(++seq);
        data.object["op"] = str(op);
        data.object["browse"] = number(1);
        if (op != "hello" && op != "open" && op != "close") {
            data.object["generation"] = number(generation);
            data.object["snapshot"] = str(snapshot);
        }
        auto wire = encode(data);
        require(browse::decode_request(wire).has_value(), "invalid_arguments");
        write(wire);
        const bool cooperative = op == "open" || op == "check_pst" || op == "search_step" ||
                                 op == "page" || op == "center" || op == "export_prepare";
        auto* interruptible = op == "export_commit" || op == "export_abort" ? nullptr : activeJob;
        bool stopped = false;
        std::jthread deadline;
        struct Clear {
            Job* j;
            ~Clear() {
                if (j) {
                    std::lock_guard guard(j->interruptLock);
                    j->interrupt = {};
                }
            }
        } clear{interruptible};
        if (interruptible) {
            std::lock_guard guard(interruptible->interruptLock);
            interruptible->interrupt = [&, this] {
                if (stopped)
                    return;
                stopped = true;
                // A stalled read must not hold the account queue forever. Only this
                // reader belongs to the job object. Leave publication and rollback alone.
                deadline = std::jthread([this](std::stop_token token) {
                    const auto end = GetTickCount64() + 2000;
                    while (!token.stop_requested()) {
                        if (WaitForSingleObject(proc.h, 25) != WAIT_TIMEOUT)
                            return;
                        if (GetTickCount64() >= end) {
                            group.reset();
                            return;
                        }
                    }
                });
                if (!cooperative)
                    return;
                try {
                    write(encode(obj({{"browse", number(1)},
                                      {"id", number(seq + 1)},
                                      {"op", str("cancel")},
                                      {"target", number(seq)}})));
                } catch (...) {
                }
            };
            if (interruptible->cancel)
                interruptible->interrupt();
        }
        auto reply = parse_json(line());
        if (interruptible) {
            std::lock_guard guard(interruptible->interruptLock);
            interruptible->interrupt = {};
            if (stopped)
                throw Error{"cancelled"};
        }
        require(reply && num(*reply, "id") == seq && reply->string_at("op") == op &&
                    bool_at(*reply, "done"),
                "worker_failed");
        auto out = at(*reply, "data");
        if (reply->string_at("status") != "ok") {
            auto code = out.string_at("code");
            if (code == "center.filter" || code == "search.query")
                throw Error{"invalid_arguments"};
            if (code == "output.exists")
                throw Error{"target_exists"};
            if (code == "export.destination_changed")
                throw Error{"destination_changed"};
            if (code.find("space") != S::npos || code.find("disk_full") != S::npos)
                throw Error{"disk_full"};
            if (code.find("unsupported") != S::npos || out.string_at("kind") == "unsupported")
                throw Error{"unsupported"};
            throw Error{op == "open"               ? "unreadable_source"
                        : op.starts_with("export") ? "write_failed"
                                                   : "read_failed"};
        }
        if (op == "open") {
            generation = num(*reply, "generation");
            snapshot = reply->string_at("snapshot");
            require(!snapshot.empty(), "worker_failed");
        }
        return out;
    }
    void commitExport(const J& prepared) {
        // Losing the pipe after sending a commit leaves publication uncertain.
        // The name may exist even though we never received the worker's receipt.
        const auto& token = at(prepared, "token");
        const auto& bytes = at(prepared, "bytes");
        try {
            auto receipt = call("export_commit", obj({{"token", token}}));
            require(at(receipt, "token") == token && at(receipt, "bytes") == bytes &&
                        receipt.string_at("format") == prepared.string_at("format"),
                    "reconcile_output");
        } catch (const Error& e) {
            if (e.code == "worker_failed")
                throw Error{"reconcile_output"};
            throw;
        }
    }
    J center(S action, J fields = obj()) {
        fields.object["action"] = str(action);
        return call("center", obj({{"args", fields}}));
    }
    // Search reports scanned rows. Exports reserve progress for resolved files.
    J scanCenter(Job& job, J fields = obj(), std::optional<size_t> progressBase = {}) {
        auto scan = center("start", std::move(fields));
        while (scan.string_at("state") == "running" && !job.cancel) {
            if (progressBase)
                job.progress = *progressBase + num(scan, "scanned");
            scan = center("step", obj({{"job", at(scan, "job")}}));
        }
        require(!job.cancel, "cancelled");
        require(scan.string_at("state") == "complete" || scan.string_at("state") == "partial",
                "read_failed");
        return scan;
    }
    bool nextCenterPage(const Job& job, J& scan) {
        require(!job.cancel, "cancelled");
        if (num(scan, "next") >= num(scan, "matches"))
            return false;
        require(num(scan, "next") > num(scan, "offset"), "read_failed");
        scan = center("page", obj({{"job", at(scan, "job")},
                                   {"revision", at(scan, "revision")},
                                   {"offset", at(scan, "next")}}));
        return true;
    }
};
inline S hexBytes(const S& encoded) {
    S bytes;
    bytes.reserve(encoded.size() / 2);
    require(encoded.size() % 2 == 0, "worker_failed");
    auto nibble = [](char c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        throw Error{"worker_failed"};
    };
    for (size_t i = 0; i < encoded.size(); i += 2)
        bytes += char(nibble(encoded[i]) * 16 + nibble(encoded[i + 1]));
    return bytes;
}
} // namespace openmailstudio::gui::mcp
