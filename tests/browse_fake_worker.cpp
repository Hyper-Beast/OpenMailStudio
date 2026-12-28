#define NOMINMAX
#include <filesystem>
#include <iostream>
#include <vector>
#include <windows.h>

#include "../src/gui/browse_protocol.h"
namespace wire = openmailstudio::gui::browse;
using openmailstudio::gui::Json;
void emit(const Json& j) {
    std::cout << wire::encode(j) << '\n' << std::flush;
}
Json item(uint64_t nid) {
    auto data = wire::object();
    data.object = {{"nid", wire::number(nid)},
                   {"folder", wire::number(10)},
                   {"date", wire::number(0)},
                   {"subject", wire::string("fake")},
                   {"sender", wire::string("")},
                   {"recipients", wire::string("")},
                   {"cc", wire::string("")},
                   {"attachments_state", wire::string("ok")},
                   {"attachments", wire::array()},
                   {"state", wire::string("ok")},
                   {"body", wire::string(std::to_string(nid))},
                   {"body_state", wire::string("plain")},
                   {"associated", wire::boolean(false)},
                   {"attachment", wire::boolean(false)},
                   {"truncated", wire::boolean(false)}};
    return data;
}
int wmain() {
    std::vector<wchar_t> path(32768);
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size())
        return 1;
    auto mode = std::filesystem::path(path.data()).stem().wstring();
    std::string line;
    if (!std::getline(std::cin, line))
        return 1;
    auto hello = wire::decode_request(line);
    if (!hello)
        return 1;
    if (mode == L"timeout") {
        Sleep(INFINITE);
        return 1;
    }
    if (mode == L"exit")
        return 1;
    if (mode == L"truncated") {
        std::cout << "{partial" << std::flush;
        return 0;
    }
    if (mode == L"oversize") {
        std::cout << std::string(1024 * 1024 + 1, 'x') << '\n' << std::flush;
        Sleep(INFINITE);
        return 0;
    }
    if (mode == L"stderr")
        std::cerr << std::string(2 * 1024 * 1024, 'x') << std::flush;
    void* committed = mode == L"memory" ? VirtualAlloc(nullptr, 450ull * 1024 * 1024,
                                                       MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)
                                        : nullptr;
    if (mode == L"memory" && !committed)
        return 1;
    auto data = wire::object();
    data.object = {{"version", wire::number(mode == L"version" ? 2 : 1)},
                   {"page_size", wire::number(64)},
                   {"body_bytes", wire::number(96 * 1024)},
                   {"resource_bytes", wire::number(4096)},
                   {"readonly", wire::boolean(true)}};
    if (mode == L"mismatch")
        ++hello->id;
    emit(wire::response(*hello, 0, "", "ok", data));
    if (mode == L"serial" || mode == L"silent") {
        while (std::getline(std::cin, line)) {
            auto r = wire::decode_request(line);
            if (!r || r->op != "item")
                return 1;
            if (mode == L"silent") {
                // A reply prefix must not prevent the outstanding request timing out.
                std::cout << "{partial" << std::flush;
                Sleep(INFINITE);
                return 1;
            }
            emit(wire::response(*r, r->generation, r->snapshot, "ok", item(r->nid)));
        }
        return 0;
    }
    if (mode == L"full") {
        std::vector<wire::Request> requests;
        for (size_t i = 0; i < wire::kPending; ++i) {
            if (!std::getline(std::cin, line))
                return 1;
            auto r = wire::decode_request(line);
            if (!r || r->op != "item")
                return 1;
            requests.push_back(*r);
        }
        // Do not free the first slot until the parent has submitted both cleanups.
        const auto event = L"Local\\BrowseHostFull-" + std::to_wstring(requests.front().nid);
        HANDLE ready = OpenEventW(SYNCHRONIZE, FALSE, event.c_str());
        if (!ready || WaitForSingleObject(ready, 5000) != WAIT_OBJECT_0)
            return 1;
        CloseHandle(ready);
        for (const auto& r : requests)
            emit(wire::response(r, r.generation, r.snapshot, "ok", item(r.nid)));
        for (int i = 0; i < 2; ++i) {
            if (!std::getline(std::cin, line))
                return 1;
            auto close = wire::decode_request(line);
            if (!close || close->op != "render_close")
                return 1;
            auto ack = wire::object();
            ack.object["token"] = wire::number(close->token);
            emit(wire::response(*close, close->generation, close->snapshot, "ok", ack));
        }
    }
    if (mode == L"idleexit") {
        Sleep(500);
        return 0;
    }
    if (mode == L"reorder") {
        if (!std::getline(std::cin, line))
            return 1;
        auto one = wire::decode_request(line);
        if (!std::getline(std::cin, line))
            return 1;
        auto two = wire::decode_request(line);
        if (!one || !two)
            return 1;
        Sleep(50);
        emit(wire::response(*two, two->generation, two->snapshot, "ok", item(two->nid)));
        emit(wire::response(*one, one->generation, one->snapshot, "ok", item(one->nid)));
    }
    while (std::getline(std::cin, line)) {
    }
    if (committed)
        VirtualFree(committed, 0, MEM_RELEASE);
    return 0;
}
