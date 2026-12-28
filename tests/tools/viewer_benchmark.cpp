// Manual synthetic measurement harness; not a performance assertion in CTest.
#define NOMINMAX
// clang-format off
#include <windows.h>
#include <commctrl.h>
#include <psapi.h>
#include <tlhelp32.h>
// clang-format on
#include <algorithm>
#include <filesystem>
#include <functional>
#include <iostream>
#include <set>

#include "../../src/gui/viewer.h"
#include "../browse_fixture.h"

namespace gui = openmailstudio::gui;
namespace fs = std::filesystem;
namespace {
struct Memory {
    uint64_t private_resident = 0, private_commit = 0;
    unsigned processes = 0, missing = 0;
};
class Sampler {
    std::vector<ULONG_PTR> buffer_{std::vector<ULONG_PTR>(128 * 1024)};
    ULONGLONG last_ = 0;
    DWORD page_size_ = 0;

  public:
    uint64_t peak_private_resident = 0, peak_private_commit = 0;
    unsigned peak_processes = 0, complete_samples = 0, incomplete_samples = 0;
    Sampler() {
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        page_size_ = system.dwPageSize;
    }
    Memory sample() {
        last_ = GetTickCount64();
        Memory result;
        auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) {
            result.missing = 1;
            ++incomplete_samples;
            return result;
        }
        PROCESSENTRY32W entry{sizeof(entry)};
        std::vector<std::pair<DWORD, DWORD>> parents;
        if (Process32FirstW(snapshot, &entry))
            do {
                parents.emplace_back(entry.th32ProcessID, entry.th32ParentProcessID);
            } while (Process32NextW(snapshot, &entry));
        else
            result.missing = 1;
        CloseHandle(snapshot);
        std::set<DWORD> owned{GetCurrentProcessId()};
        size_t before = 0;
        while (before != owned.size()) {
            before = owned.size();
            for (const auto& [pid, parent] : parents)
                if (owned.contains(parent))
                    owned.insert(pid);
        }
        result.processes = static_cast<unsigned>(owned.size());
        for (auto pid : owned) {
            auto process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
            if (!process) {
                ++result.missing;
                continue;
            }
            PROCESS_MEMORY_COUNTERS_EX counters{};
            counters.cb = sizeof(counters);
            bool commit_ok =
                GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                     sizeof(counters)) != FALSE;
            // QueryWorkingSet/PSAPI_WORKING_SET_BLOCK (Microsoft Learn): ERROR_BAD_LENGTH
            // returns the required NumberOfEntries; Shared==0 denotes non-shareable pages.
            bool resident_ok = false;
            for (unsigned attempt = 0; attempt < 4; ++attempt) {
                if (QueryWorkingSet(process, buffer_.data(),
                                    static_cast<DWORD>(buffer_.size() * sizeof(ULONG_PTR)))) {
                    resident_ok = true;
                    break;
                }
                if (GetLastError() != ERROR_BAD_LENGTH || buffer_[0] >= 2 * 1024 * 1024)
                    break;
                buffer_.resize(std::max(buffer_.size() * 2, static_cast<size_t>(buffer_[0] + 1)));
            }
            if (!commit_ok || !resident_ok)
                ++result.missing;
            if (commit_ok)
                result.private_commit += counters.PrivateUsage;
            if (resident_ok) {
                auto working =
                    reinterpret_cast<const PSAPI_WORKING_SET_INFORMATION*>(buffer_.data());
                for (ULONG_PTR n = 0; n < working->NumberOfEntries; ++n)
                    if (!working->WorkingSetInfo[n].Shared)
                        result.private_resident += page_size_;
            }
            CloseHandle(process);
        }
        if (!result.missing) {
            ++complete_samples;
            peak_private_resident = std::max(peak_private_resident, result.private_resident);
            peak_private_commit = std::max(peak_private_commit, result.private_commit);
            peak_processes = std::max(peak_processes, result.processes);
        } else
            ++incomplete_samples;
        return result;
    }
    void tick() {
        if (GetTickCount64() - last_ >= 250)
            sample();
    }
    void phase(const char* name, uint64_t elapsed = 0) {
        auto memory = sample();
        std::cout << "{\"phase\":\"" << name << "\",\"elapsed_ms\":" << elapsed
                  << ",\"processes\":" << memory.processes << ",\"missing\":" << memory.missing
                  << ",\"private_resident_bytes\":" << memory.private_resident
                  << ",\"private_commit_bytes\":" << memory.private_commit << "}\n";
    }
};
void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        if (message.message != WM_QUIT) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
}
bool until(Sampler& sampler, const std::function<bool()>& done) {
    auto end = GetTickCount64() + 30000;
    do {
        pump();
        sampler.tick();
        if (done())
            return true;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
    } while (GetTickCount64() < end);
    return false;
}
std::wstring text(HWND window) {
    std::wstring result(static_cast<size_t>(GetWindowTextLengthW(window)) + 1, L'\0');
    result.resize(GetWindowTextW(window, result.data(), static_cast<int>(result.size())));
    return result;
}
void select(HWND list, int row) {
    ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(list, row, FALSE);
}
void click(HWND window, int control) {
    SendMessageW(GetDlgItem(window, control), BM_CLICK, 0, 0);
}
} // namespace
int wmain(int argc, wchar_t** argv) try {
    if (argc != 4 || (std::wstring(argv[3]) != L"text" && std::wstring(argv[3]) != L"html"))
        return 2;
    const bool rich = std::wstring(argv[3]) == L"html";
    if (rich && !gui::OfflinePreview::supported())
        return 2;
    if (!fs::create_directory(argv[2]))
        return 2; // Never overwrite an earlier measurement.
    const auto source = fs::path(argv[2]) / L"synthetic-performance.ost";
    if (!browse_fixture::write(source, false, false, true))
        return 1;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 1;
    int result = 0;
    {
        Sampler sampler;
        gui::Viewer viewer([](const std::wstring&) {}, gui::Strings({L"zh-Hans"}), argv[1]);
        if (!viewer.create(nullptr))
            return 1;
        auto window = viewer.window(), list = GetDlgItem(window, gui::kViewerList),
             body = GetDlgItem(window, gui::kViewerBody);
        auto list_ready = [&] {
            wchar_t label[256]{};
            ListView_GetItemText(list, 0, 0, label, 256);
            return ListView_GetItemCount(list) == 70 && *label &&
                   label != gui::Strings({L"zh-Hans"}).get(gui::Text::viewer_loading);
        };
        auto require = [&](bool ok) {
            if (!ok) {
                std::cerr << "benchmark phase failed\n";
                result = 1;
            }
            return ok;
        };
        auto started = GetTickCount64();
        viewer.open(source.wstring());
        if (!require(until(sampler, list_ready)))
            return 1;
        sampler.phase("first_list", GetTickCount64() - started);
        click(window, gui::kViewerCloseMailbox);
        started = GetTickCount64();
        viewer.open(source.wstring());
        if (!require(until(sampler, list_ready)))
            return 1;
        sampler.phase("reopen_list", GetTickCount64() - started);
        auto native_before = text(body);
        select(list, 2);
        if (!require(until(sampler, [&] {
                return text(body).find(L"Synthetic body ") != std::wstring::npos &&
                       text(body) != native_before;
            })))
            return 1;
        auto initial_text = text(body);
        started = GetTickCount64();
        select(list, 0);
        if (!require(until(sampler, [&] {
                return text(body).find(L"Synthetic body ") != std::wstring::npos &&
                       text(body) != initial_text;
            })))
            return 1;
        if (rich) {
            click(window, gui::kViewerFormatted);
            if (!require(until(sampler, [&] {
                    auto state = viewer.preview_state();
                    return state.phase == gui::PreviewPhase::shown && state.images == 1 &&
                           !state.incomplete;
                }))) {
                auto state = viewer.preview_state();
                std::cerr << "first_html_phase=" << static_cast<int>(state.phase)
                          << " failure=" << state.failure << '\n';
                return 1;
            }
        }
        sampler.phase(rich ? "first_html" : "first_text", GetTickCount64() - started);
        std::set<std::wstring> identities;
        started = GetTickCount64();
        for (int row = 1; row <= 50; ++row) {
            auto prior = viewer.preview_state();
            auto previous_text = text(body);
            select(list, row);
            if (!require(until(sampler, [&] {
                    auto state = viewer.preview_state();
                    return text(body).find(L"Synthetic body ") != std::wstring::npos &&
                           text(body) != previous_text &&
                           (!rich || (state.phase == gui::PreviewPhase::shown &&
                                      state.token != prior.token &&
                                      state.images == prior.images + 1 && !state.incomplete));
                }))) {
                auto state = viewer.preview_state();
                std::cerr << "switch_row=" << row << " phase=" << static_cast<int>(state.phase)
                          << " token=" << state.token << " prior_token=" << prior.token
                          << " images=" << state.images << " prior_images=" << prior.images
                          << " incomplete=" << state.incomplete << " failure=" << state.failure
                          << " native_changed=" << (text(body) != previous_text) << '\n';
                return 1;
            }
            // Fixture subjects intentionally repeat, and the UI rounds dates to minutes.
            // Each benchmark body carries its distinct synthetic message number instead.
            identities.insert(text(body));
        }
        if (!require(identities.size() == 50))
            return 1;
        sampler.phase("distinct_switches_50", GetTickCount64() - started);
        std::vector<std::wstring> profiles;
        if (rich)
            profiles.push_back(viewer.preview_state().profile);
        std::set<HWND> reading_windows;
        for (unsigned n = 0; n < 4; ++n) {
            NMHDR activated{list, gui::kViewerList, NM_DBLCLK};
            SendMessageW(window, WM_NOTIFY, gui::kViewerList, reinterpret_cast<LPARAM>(&activated));
            HWND reading = nullptr;
            if (!require(until(sampler, [&] {
                    HWND candidate = nullptr;
                    while ((candidate = FindWindowExW(nullptr, candidate,
                                                      L"OpenMailStudio.ReadOnlyMessage", nullptr)))
                        if (GetWindow(candidate, GW_OWNER) == window &&
                            !reading_windows.contains(candidate))
                            reading = candidate;
                    return reading && viewer.reading_window_count() == n + 1;
                })))
                return 1;
            reading_windows.insert(reading);
            auto child = viewer.reading_window(reading);
            if (!require(child != nullptr))
                return 1;
            if (rich) {
                click(reading, gui::kViewerFormatted);
                if (!require(until(sampler, [&] {
                        auto state = child->preview_state();
                        return state.phase == gui::PreviewPhase::shown && state.images == 1 &&
                               !state.incomplete;
                    })))
                    return 1;
                profiles.push_back(child->preview_state().profile);
            }
        }
        sampler.phase("independent_windows_4");
        click(window, gui::kViewerCloseMailbox);
        if (!require(until(sampler, [&] {
                return std::all_of(profiles.begin(), profiles.end(),
                                   [](const auto& path) { return !fs::exists(path); });
            })))
            return 1;
        sampler.phase("mailbox_closed");
        std::cout << "{\"sample_interval_ms\":250,\"complete_samples\":" << sampler.complete_samples
                  << ",\"incomplete_samples\":" << sampler.incomplete_samples
                  << ",\"sampled_peak_private_resident_bytes\":" << sampler.peak_private_resident
                  << ",\"sampled_peak_private_commit_bytes\":" << sampler.peak_private_commit
                  << ",\"sampled_peak_processes\":" << sampler.peak_processes << "}\n";
        SendMessageW(window, WM_CLOSE, 0, 0);
        pump();
    }
    CoUninitialize();
    return result;
} catch (const std::exception& error) {
    std::cerr << "benchmark exception: " << error.what() << '\n';
    return 1;
}
