#include <cstdio>
#include <string_view>

#include "msg_comparison.h"

int wmain(int argc, wchar_t** argv) {
    const bool partial = argc == 6 && std::wstring_view(argv[1]) == L"--diagnostic-partial";
    if ((argc != 5 && !partial) || (argc == 5 && std::wstring_view(argv[1]).starts_with(L"--"))) {
        std::fprintf(stderr, "usage: openmailstudio-msg-candidate [--diagnostic-partial] snapshot-sha256 "
                             "decimal-NID frozen.ost new-output.msg\n");
        return 1;
    }
    auto a = argv + (partial ? 2 : 1);
    return openmailstudio::cli::run_msg_comparison(a[0], a[1], a[2], a[3], partial);
}
