// Headless evidence tool only: PR_RTF_COMPRESSED on stdin, decapsulated UTF-8 HTML on stdout.
// No rendering, HTML rewriting, Outlook or file access. See [MS-OXRTFEX] 2.2.3.
#include <array>
#include <cstdio>
#include <fcntl.h>
#include <io.h>

#include "rtf_html.h"

int main() {
    using namespace openmailstudio::msg;
    if (_setmode(_fileno(stdin), _O_BINARY) == -1 || _setmode(_fileno(stdout), _O_BINARY) == -1)
        return 2;
    constexpr size_t limit = 1024 * 1024; // developer fixture budget
    std::array<uint8_t, 8192> block;
    std::vector<uint8_t> packed;
    while (size_t n = std::fread(block.data(), 1, block.size(), stdin)) {
        if (n > limit - packed.size())
            return 2;
        packed.insert(packed.end(), block.begin(), block.begin() + n);
    }
    if (std::ferror(stdin) || packed.size() < 16)
        return 2;
    auto raw = decompress_rtf({packed.data(), packed.size()});
    if (!raw.ok())
        return 2;
    std::string_view rtf(reinterpret_cast<const char*>(raw.value().data()), raw.value().size());
    if (!is_html_rtf(rtf))
        return 2;
    bool private_glyphs = false;
    auto html = original_rtf_html(rtf, 0, {}, &private_glyphs);
    if (!html.ok() || private_glyphs || html.value().size() > limit)
        return 2;
    const auto& bytes = html.value();
    return std::fwrite(bytes.data(), 1, bytes.size(), stdout) == bytes.size() &&
                   std::fflush(stdout) == 0
               ? 0
               : 2;
}
