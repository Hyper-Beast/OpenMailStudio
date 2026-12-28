// External MTA client: never query our own GUI from its STA/UI thread.
#define NOMINMAX
#include <UIAutomation.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <windows.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
namespace {
std::wstring string(BSTR value) {
    std::wstring result = value ? std::wstring(value, SysStringLen(value)) : L"";
    SysFreeString(value);
    return result;
}
bool expected(const std::wstring& value) {
    return value.find(L"中文报价") != std::wstring::npos &&
           value.find(L"采购合同") != std::wstring::npos &&
           value.find(L"1280") != std::wstring::npos &&
           value.find(L"合成签名") != std::wstring::npos &&
           value.find(L"HIDDEN_SHOULD_NOT_SELECT") == std::wstring::npos &&
           value.find(L"SCRIPT_SHOULD_NOT_RUN") == std::wstring::npos;
}
int probe(HWND window, const std::filesystem::path& report) {
    HRESULT error = S_OK;
    unsigned documents = 0, characters = 0, selected_characters = 0;
    int selection_count = 0;
    bool text_matches = false, selected = false;
    bool hidden_absent = false, script_absent = false;
    auto save = [&] {
        std::ofstream out(report);
        out << "{\"documents\":" << documents << ",\"characters\":" << characters
            << ",\"expected_text\":" << (text_matches ? "true" : "false")
            << ",\"selection_matches\":" << (selected ? "true" : "false")
            << ",\"selected_characters\":" << selected_characters
            << ",\"selection_count\":" << selection_count
            << ",\"hidden_absent\":" << (hidden_absent ? "true" : "false")
            << ",\"script_absent\":" << (script_absent ? "true" : "false")
            << ",\"hresult\":" << static_cast<int32_t>(error) << "}\n";
        return bool(out);
    };
    auto check = [&](HRESULT hr) {
        error = hr;
        save(); // A terminated probe retains its last completed stage, without body text.
        return SUCCEEDED(hr);
    };
    ComPtr<IUIAutomation2> automation;
    if (!check(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&automation))) ||
        !check(automation->put_ConnectionTimeout(3000)) ||
        !check(automation->put_TransactionTimeout(3000)))
        return 1;
    ComPtr<IUIAutomationElement> root;
    if (!check(automation->ElementFromHandle(window, &root)))
        return 1;
    VARIANT type{};
    type.vt = VT_I4;
    type.lVal = UIA_DocumentControlTypeId;
    ComPtr<IUIAutomationCondition> condition;
    if (!check(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, type, &condition)))
        return 1;
    for (unsigned attempt = 0; attempt < 20; ++attempt) {
        ComPtr<IUIAutomationElementArray> elements;
        int length = 0;
        if (!check(root->FindAll(TreeScope_Descendants, condition.Get(), &elements)) ||
            !check(elements->get_Length(&length)) || length < 0 || length > 16)
            return 1;
        documents = static_cast<unsigned>(length);
        for (int i = 0; i < length; ++i) {
            ComPtr<IUIAutomationElement> element;
            ComPtr<IUIAutomationTextPattern> pattern;
            ComPtr<IUIAutomationTextRange> range;
            if (!check(elements->GetElement(i, &element)) ||
                FAILED(element->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern))) ||
                FAILED(pattern->get_DocumentRange(&range)))
                continue;
            BSTR raw = nullptr;
            if (!check(range->GetText(65536, &raw)))
                continue;
            auto text = string(raw);
            characters = static_cast<unsigned>(text.size());
            hidden_absent = text.find(L"HIDDEN_SHOULD_NOT_SELECT") == std::wstring::npos;
            script_absent = text.find(L"SCRIPT_SHOULD_NOT_RUN") == std::wstring::npos;
            if (!expected(text))
                continue;
            text_matches = true;
            if (!check(range->Select()))
                return 1;
            for (unsigned poll = 0; poll < 20 && !selected; ++poll) {
                ComPtr<IUIAutomationTextRangeArray> selection;
                if (!check(pattern->GetSelection(&selection)) ||
                    !check(selection->get_Length(&selection_count)))
                    return 1;
                if (selection_count != 1) {
                    save();
                    Sleep(50);
                    continue;
                }
                ComPtr<IUIAutomationTextRange> chosen;
                raw = nullptr;
                if (!check(selection->GetElement(0, &chosen)) ||
                    !check(chosen->GetText(65536, &raw)))
                    return 1;
                auto selected_text = string(raw);
                selected_characters = static_cast<unsigned>(selected_text.size());
                selected = expected(selected_text);
                if (!selected)
                    Sleep(50); // Wait for the provider's projection without reselecting.
            }
            return save() && selected ? 0 : 1;
        }
        save();
        Sleep(100); // Provider activation is asynchronous; parent keeps pumping its UI.
    }
    return 1;
}
} // namespace
int wmain(int argc, wchar_t** argv) try {
    if (argc != 4)
        return 2;
    size_t used = 0;
    auto handle = std::stoull(argv[1], &used);
    if (used != std::wstring(argv[1]).size())
        return 2;
    auto window = reinterpret_cast<HWND>(static_cast<uintptr_t>(handle));
    auto expected_pid = std::stoul(argv[2], &used);
    if (used != std::wstring(argv[2]).size() || !IsWindow(window))
        return 2;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid || pid != expected_pid)
        return 2;
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
        return 1;
    int result = probe(window, argv[3]);
    CoUninitialize();
    return result;
} catch (...) {
    return 1;
}
