// Stop at an exact boundary without exposing fault injection in the product.
#include <cstdlib>
#include <string_view>
#include <windows.h>
#include "../src/cli/archive_worker.h"
#include "../src/gui/mcp/server.h"

int wmain(int argc, wchar_t** argv) {
    if (argc != 2)
        return 2;
    if (std::wstring_view(argv[1]) == L"--mcp")
        return openmailstudio::gui::mcp::serve(argc, argv, false, true);
    if (std::wstring_view(argv[1]) != L"--archive-worker")
        return 2;
    return openmailstudio::cli::archive_worker([](unsigned volume) {
        wchar_t boundary[16]{};
        auto n = GetEnvironmentVariableW(L"OPENMAILSTUDIO_TEST_INTERRUPT_WORKER", boundary, 16);
        if (!n || n >= 16)
            return;
        const auto stage = std::wstring_view(boundary);
        if ((stage == L"preview" && volume == 0) || (stage == L"first" && volume == 1) ||
            (stage == L"second" && volume == 2))
            std::_Exit(91);
    });
}
