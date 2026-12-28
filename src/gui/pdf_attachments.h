#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>
#include <windows.h>

namespace openmailstudio::gui::ws {
// Only the host sees file bytes. The worker supplies one validated attachment_chunk at a time.
class PdfAttachments {
  public:
    struct File {
        uint64_t message, child;
        std::wstring name;
    };
    std::wstring add(uint64_t message, uint64_t child, std::wstring name);
    bool empty() const { return files.empty(); }
    size_t count() const { return files.size(); }
    void observe(std::string_view chunk);
    const File* next() const { return index < files.size() ? &files[index] : nullptr; }
    uint64_t offset() const { return consumed; }
    const char* begin(HANDLE output, uint64_t size);
    const char* append(uint64_t total, std::string_view bytes);
    const char* finish();

  private:
    std::vector<File> files;
    struct WindowsNameLess {
        bool operator()(const std::wstring& a, const std::wstring& b) const {
            return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
        }
    };
    std::map<std::wstring, size_t, WindowsNameLess> suffixes;
    std::string overlap;
    uint64_t observed = 0;
    std::map<uint64_t, uint64_t> links;
    const char* bindLinks(uint64_t table);
    HANDLE out = INVALID_HANDLE_VALUE; // borrowed from PendingOutput
    size_t index = 0;
    uint64_t position = 0, previous = 0, first = 0, length = 0, consumed = 0;
    std::string catalog, info;
    std::vector<uint64_t> offsets;
    const char* write(std::string_view bytes);
};
} // namespace openmailstudio::gui::ws
