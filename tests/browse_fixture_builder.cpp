#include "browse_fixture.h"
#include "scale_fixture.h"
int wmain(int argc, wchar_t** argv) {
    if (argc == 3 && std::wstring_view(argv[2]) == L"--msg-edges")
        return browse_fixture::write(argv[1], false, false, false, false, true, true) ? 0 : 1;
    if(argc==3 && std::wstring_view(argv[2])==L"--export")
        return browse_fixture::write(argv[1],false,false,false,false,true)?0:1;
    if (argc == 3 && std::wstring_view(argv[2]) == L"--budgets")
        return browse_fixture::write(argv[1], false, false, false, true) ? 0 : 1;
    if(argc==4 && std::wstring_view(argv[2])==L"--scale") {
        wchar_t* end=nullptr;
        auto n=std::wcstoul(argv[3],&end,10);
        return *argv[3] && !*end && n<=100000 && write_scale_fixture(argv[1],n)?0:1;
    }
    return (argc == 2 || (argc == 3 && (std::wstring(argv[2]) == L"--search" ||
                                        std::wstring(argv[2]) == L"--render"))) &&
                   browse_fixture::write(argv[1], argc == 3 && std::wstring(argv[2]) == L"--search",
                                         argc == 3 && std::wstring(argv[2]) == L"--render")
               ? 0
               : 1;
}
