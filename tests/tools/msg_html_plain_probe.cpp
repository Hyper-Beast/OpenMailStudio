// Test driver for the comparison writer's UTF-8 HTML-to-text projection.
#include <array>
#include <charconv>
#include <cstdio>
#include <fcntl.h>
#include <io.h>

#include "openmailstudio/msg/body_text.h"

#include "msg_html_plain.h"
#include "msg_html_rtf.h"
#include "rtf_html.h"
int main(int argc, char** argv) {
    if (_setmode(_fileno(stdin), _O_BINARY) == -1 || _setmode(_fileno(stdout), _O_BINARY) == -1)
        return 2;
    std::array<char, 8192> block;
    std::string html;
    const bool encapsulate = argc == 3 && std::string_view(argv[1]) == "--encapsulate";
    const size_t input_limit = encapsulate ? openmailstudio::msg::kMsgEncapsulationInput : 128 * 1024;
    while (size_t n = std::fread(block.data(), 1, block.size(), stdin)) {
        if (n > input_limit - html.size())
            return 2;
        html.append(block.data(), n);
    }
    if (std::ferror(stdin))
        return 2;
    if (argc == 3 && (std::string_view(argv[1]) == "--rtf-plain" ||
                      std::string_view(argv[1]) == "--rtf-export")) {
        uint32_t cp = 0;
        std::string_view arg(argv[2]);
        auto parsed = std::from_chars(arg.data(), arg.data() + arg.size(), cp);
        if (parsed.ec != std::errc{} || parsed.ptr != arg.data() + arg.size())
            return 2;
        if (std::string_view(argv[1]) == "--rtf-export") {
            auto raw = openmailstudio::msg::decompress_rtf(
                {reinterpret_cast<const uint8_t*>(html.data()), html.size()});
            if (!raw.ok())
                return 1;
            auto plain = openmailstudio::msg::rtf_plain_alternative(
                {reinterpret_cast<const char*>(raw.value().data()), raw.value().size()}, cp, {});
            if (!plain.ok()) {
                std::fprintf(stderr, "error=%s\n", plain.error().field.c_str());
                return 1;
            }
            const auto& text = plain.value();
            return std::fwrite(text.data(), 1, text.size(), stdout) == text.size() ? 0 : 2;
        }
        auto plain = openmailstudio::msg::extract_body_text(
            openmailstudio::msg::BodyKind::rtf,
            {reinterpret_cast<const uint8_t*>(html.data()), html.size()}, cp);
        if (!plain.ok()) {
            std::fprintf(stderr, "error=%s\n", plain.error().field.c_str());
            return 1;
        }
        std::fprintf(stderr, "complete=%d gaps=0x%X\n", plain.value().complete, plain.value().gaps);
        const auto& text = plain.value().text;
        return std::fwrite(text.data(), 1, text.size(), stdout) == text.size() ? 0 : 2;
    }
    if (encapsulate) {
        std::string_view arg(argv[2]);
        uint32_t cp = 0;
        auto parsed = std::from_chars(arg.data(), arg.data() + arg.size(), cp);
        if (parsed.ec != std::errc{} || parsed.ptr != arg.data() + arg.size())
            return 2;
        openmailstudio::util::ByteView input(reinterpret_cast<const uint8_t*>(html.data()), html.size());
        auto decoded = openmailstudio::msg::decode_mail_text(input, cp);
        auto visible = openmailstudio::msg::extract_body_text(openmailstudio::msg::BodyKind::html, input, cp);
        std::fprintf(stderr, "decoded=%d visible=%d gaps=0x%X text_bytes=%zu\n", decoded.ok(),
                     visible.ok(), visible.ok() ? visible.value().gaps : 0,
                     visible.ok() ? visible.value().text.size() : 0);
        if (!decoded.ok())
            std::fprintf(stderr, "decode_error=%s\n", decoded.error().field.c_str());
        if (!visible.ok())
            std::fprintf(stderr, "visible_error=%s\n", visible.error().field.c_str());
        auto bodies = openmailstudio::msg::msg_encapsulate_html(
            {reinterpret_cast<const uint8_t*>(html.data()), html.size()}, cp);
        if (!bodies)
            return 1;
        return std::fwrite(bodies->rtf.data(), 1, bodies->rtf.size(), stdout) ==
                           bodies->rtf.size() &&
                       std::fflush(stdout) == 0
                   ? 0
                   : 2;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--rtf936") {
        auto utf = openmailstudio::msg::decode_mail_text(
            {reinterpret_cast<const uint8_t*>(html.data()), html.size()}, 936);
        if (!utf.ok() || !openmailstudio::msg::msg_html_plain(utf.value()))
            return 1;
        auto result = openmailstudio::msg::msg_html_rtf936(html, utf.value());
        if (!result)
            return 1;
        return std::fwrite(result->data(), 1, result->size(), stdout) == result->size() &&
                       std::fflush(stdout) == 0
                   ? 0
                   : 2;
    }
    if (argc != 1)
        return 2;
    auto plain = openmailstudio::msg::msg_html_plain(html);
    if (!plain)
        return 1;
    return std::fwrite(plain->data(), 1, plain->size(), stdout) == plain->size() &&
                   std::fflush(stdout) == 0
               ? 0
               : 2;
}
