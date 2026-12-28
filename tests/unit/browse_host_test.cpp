#include <filesystem>

#include "../../src/gui/browse_host.h"
#include "test_support.h"
int wmain(int argc, wchar_t** argv) {
    if (argc != 2)
        return 1;
    namespace gui = openmailstudio::gui;
    auto root = std::filesystem::path(OPENMAILSTUDIO_FIXTURE_DIR) / "browse-host";
    // Instrumented workers can have app-local runtime DLLs next to the test executables.
    const bool created = std::filesystem::create_directories(root);
    // Each workspace page depends on the preceding reply. Measure the actual
    // round trips separately from rendering, the mailbox and SQLite.
    for (const std::wstring mode : {L"serial", L"silent"}) {
        auto exe = root / (mode + L".exe");
        std::filesystem::copy_file(argv[1], exe, std::filesystem::copy_options::overwrite_existing);
        gui::BrowseHost host(mode == L"silent" ? 1000 : 15000);
        host.start(nullptr, exe.wstring());
        auto receive = [&] {
            const auto until = GetTickCount64() + 5000;
            gui::BrowseSnapshot state;
            do {
                state = host.snapshot();
                if (!state.running || !state.replies.empty())
                    break;
                SwitchToThread();
            } while (GetTickCount64() < until);
            return state;
        };
        auto hello = receive();
        TEST_CHECK(hello.running && hello.replies.size() == 1);
        gui::browse::Request r;
        r.op = "item";
        r.generation = 1;
        r.snapshot = std::string(64, 'a');
        auto start = GetTickCount64();
        for (unsigned i = 1; i <= 128; ++i) {
            r.nid = i;
            auto id = host.send(r);
            TEST_CHECK(id != 0);
            auto state = receive();
            if (mode == L"silent") {
                TEST_CHECK(!state.running && state.failure == "timeout" && state.replies.empty());
                break;
            }
            const bool ok = state.running && state.failure.empty() && state.replies.size() == 1 &&
                            state.replies.front().uint_at("id") == id &&
                            state.replies.front().at("data")->uint_at("nid") == i;
            TEST_CHECK(ok);
            if (!ok)
                break;
        }
        std::printf("mode=%ls elapsed_ms=%llu\n", mode.c_str(), GetTickCount64() - start);
        host.stop();
        TEST_CHECK(std::filesystem::remove(exe));
    }
    for (const auto& mode : {L"exit", L"truncated", L"oversize", L"version", L"mismatch",
                             L"timeout", L"stderr", L"reorder", L"memory", L"idleexit", L"full"}) {
        std::printf("mode=%ls\n", mode);
        auto exe = root / (std::wstring(mode) + L".exe");
        std::filesystem::copy_file(argv[1], exe, std::filesystem::copy_options::overwrite_existing);
        gui::BrowseHost host(std::wstring(mode) == L"timeout" ? 200 : 15000);
        host.memory_limit(1); // clamp before launch
        TEST_CHECK(host.usage().desired == 512ull * 1024 * 1024);
        host.start(nullptr, exe.wstring());
        bool hello = false, failed = false;
        auto until = GetTickCount64() + 20000;
        while (GetTickCount64() < until) {
            auto state = host.snapshot();
            if (!state.failure.empty()) {
                std::printf("observed=%s\n", state.failure.c_str());
                failed = true;
                break;
            }
            for (const auto& reply : state.replies)
                if (reply.string_at("op") == "hello")
                    hello = true;
            if (hello)
                break;
            Sleep(5);
        }
        bool good = std::wstring(mode) == L"full" || std::wstring(mode) == L"stderr" ||
                    std::wstring(mode) == L"reorder" || std::wstring(mode) == L"memory" ||
                    std::wstring(mode) == L"idleexit";
        TEST_CHECK(good ? hello && !failed : failed);
        if (good && hello) {
            TEST_CHECK(host.usage().committed > 0);
            host.memory_limit(4ull * 1024 * 1024 * 1024);
            TEST_CHECK(host.usage().limit == 1536ull * 1024 * 1024);
            host.memory_limit(512ull * 1024 * 1024);
            if (std::wstring(mode) == L"memory") {
                TEST_CHECK(host.usage().committed >= 450ull * 1024 * 1024);
                TEST_CHECK(host.usage().limit == 1536ull * 1024 * 1024 &&
                           host.usage().desired == 512ull * 1024 * 1024);
            } else
                TEST_CHECK(host.usage().limit == 512ull * 1024 * 1024);
        }
        if (std::wstring(mode) == L"full" && hello) {
            gui::browse::Request r;
            r.op = "item";
            r.nid = GetCurrentProcessId();
            const auto event = L"Local\\BrowseHostFull-" + std::to_wstring(r.nid);
            HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, event.c_str());
            TEST_CHECK(ready);
            r.generation = 1;
            r.snapshot = std::string(64, 'a');
            for (size_t i = 0; i < gui::browse::kPending; ++i)
                TEST_CHECK(host.send(r) != 0);
            TEST_CHECK(host.send(r) == 0);
            TEST_CHECK(!host.close_render(r.generation, r.snapshot, 0));
            TEST_CHECK(host.close_render(r.generation, r.snapshot, 2));
            TEST_CHECK(host.close_render(r.generation, r.snapshot, 3));
            TEST_CHECK(SetEvent(ready));
            std::vector<uint64_t> closed;
            until = GetTickCount64() + 3000;
            while (closed.size() < 2 && GetTickCount64() < until) {
                auto state = host.snapshot();
                TEST_CHECK(state.failure.empty());
                for (const auto& reply : state.replies)
                    if (reply.string_at("op") == "render_close")
                        closed.push_back(reply.at("data")->uint_at("token").value_or(0));
                Sleep(5);
            }
            CloseHandle(ready);
            TEST_CHECK(closed.size() == 2 && closed[0] == 2 && closed[1] == 3);
        }
        if (std::wstring(mode) == L"reorder" && hello) {
            gui::browse::Request r;
            r.op = "item";
            r.generation = 1;
            r.snapshot = std::string(64, 'a');
            r.nid = 100;
            auto one = host.send(r);
            r.nid = 200;
            auto two = host.send(r);
            std::vector<gui::Json> replies;
            until = GetTickCount64() + 5000;
            while (GetTickCount64() < until && replies.size() < 2) {
                auto state = host.snapshot();
                TEST_CHECK(state.failure.empty());
                for (auto& reply : state.replies)
                    replies.push_back(std::move(reply));
                Sleep(5);
            }
            TEST_CHECK(replies.size() == 2);
            if (replies.size() == 2) {
                TEST_CHECK(replies[0].uint_at("id") == two &&
                           replies[0].at("data")->uint_at("nid") == 200);
                TEST_CHECK(replies[1].uint_at("id") == one &&
                           replies[1].at("data")->uint_at("nid") == 100);
            }
        }
        if (std::wstring(mode) == L"idleexit" && hello) {
            // No further command wakes the pump. It must still observe the closed pipe.
            until = GetTickCount64() + 3000;
            gui::BrowseSnapshot state;
            do {
                Sleep(20);
                state = host.snapshot();
            } while (state.running && GetTickCount64() < until);
            TEST_CHECK(!state.running && state.failure == "exit");
        }
        auto start = GetTickCount64();
        host.stop();
        TEST_CHECK(GetTickCount64() - start < 2000);
        TEST_CHECK(std::filesystem::remove(exe)); // The joined host released the executable.
    }
    // Isolate the host from the shell picker and WebView. A live host keeps its worker's
    // process, job and pipes; after each stop, none should accumulate in the parent.
    gui::BrowseHost host;
    DWORD warm = 0;
    for (int i = 0; i < 21; ++i) {
        host.start(nullptr, argv[1]);
        auto until = GetTickCount64() + 3000;
        gui::BrowseSnapshot state;
        do {
            Sleep(5);
            state = host.snapshot();
        } while (state.running && state.replies.empty() && GetTickCount64() < until);
        TEST_CHECK(state.running && state.failure.empty() && state.replies.size() == 1);
        host.stop();
        DWORD count = 0;
        TEST_CHECK(GetProcessHandleCount(GetCurrentProcess(), &count));
        if (!i)
            warm = count;
        TEST_CHECK(count == warm);
        if (i == 20)
            std::printf("worker cycles: warm=%lu final=%lu\n", warm, count);
    }
    if (created)
        std::filesystem::remove(root);
    return openmailstudio::test::finish("browse_host_test");
}
