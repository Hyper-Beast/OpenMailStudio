#include "browse_impl.h"
#include "text_encoding.h"

namespace openmailstudio::msg::browse_detail {
// Some Outlook attachment properties escape the single @ separator. Normalize
// only this property spelling before counting duplicates, never HTML URLs or paths.
Result<std::string> attachment_cid(std::string value) {
    const auto slash = value.find('\\');
    if (slash != value.npos && slash > 0 && slash + 2 < value.size() && value[slash + 1] == '@' &&
        value.find('@') == slash + 1 && value.find_first_of("\\@/:", slash + 2) == value.npos &&
        value.find_first_of("/:") == value.npos)
        value.erase(slash, 1);
    return content_id(value);
}
util::DataError failure(const char* field, uint64_t value) {
    return util::make_error(ErrorKind::kBadField, field, 0, value);
}
bool canceled(const BrowseCancel& cancel) {
    return cancel && cancel();
}
Result<std::string> text_value(const std::vector<uint8_t>& bytes, uint16_t type, bool truncated) {
    std::string out;
    if (type == 0x001E) {
        // Codepage selection belongs to B. Never silently interpret non-ASCII String8 as UTF-8.
        for (auto c : bytes) {
            if (c >= 128)
                return util::make_error(ErrorKind::kUnsupported, "browse.codepage", 0, c);
            if (c)
                out += static_cast<char>(c);
        }
        return out;
    }
    if (type != 0x001F || bytes.size() % 2)
        return failure("browse.string_type", type);
    util::ByteView view(bytes.data(), bytes.size());
    for (size_t i = 0; i < bytes.size(); i += 2) {
        uint32_t c = view.u16(i).value();
        if (c >= 0xD800 && c <= 0xDBFF) {
            if (truncated && i + 2 == bytes.size())
                break;
            if (i + 4 > bytes.size())
                return failure("browse.utf16");
            auto low = view.u16(i + 2).value();
            if (low < 0xDC00 || low > 0xDFFF)
                return failure("browse.utf16");
            c = 0x10000 + ((c - 0xD800) << 10) + low - 0xDC00;
            i += 2;
        } else if (c >= 0xDC00 && c <= 0xDFFF)
            return failure("browse.utf16");
        if (c)
            text_encoding::append_utf8(out, c);
    }
    return out;
}
void limit_attachment_name(std::string& name, BrowseAttachment& attachment) {
    size_t end = 1536;
    if (name.size() <= end)
        return;
    while (end && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80)
        --end;
    name.resize(end);
    attachment.state = "truncated";
}

std::optional<uint64_t> date_ms(uint64_t filetime) {
    return filetime ? std::optional<uint64_t>(filetime / 10000) : std::nullopt;
}
uint16_t text_property(const std::string& by) {
    return by == "from"      ? 0x0c1a
           : by == "to"      ? 0x0e04
           : by == "subject" ? 0x0037
           : by == "type"    ? 0x001a
                             : 0;
}
// Generate the Windows locale's case-insensitive sort key once per message, not per comparison.
std::string collate(const std::string& utf8, bool subject) {
    if (utf8.empty())
        return {};
    std::wstring wide(utf8.size(), 0);
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), int(utf8.size()),
                                      wide.data(), int(wide.size()));
    const int start = subject && n >= 2 && wide[0] == 1 ? 2 : 0;
    if (n <= start)
        return {};
    constexpr DWORD flags = LCMAP_SORTKEY | NORM_IGNORECASE;
    const int length = LCMapStringEx(LOCALE_NAME_USER_DEFAULT, flags, wide.data() + start,
                                     n - start, nullptr, 0, nullptr, nullptr, 0);
    std::string key(length, 0);
    if (!length ||
        !LCMapStringEx(LOCALE_NAME_USER_DEFAULT, flags, wide.data() + start, n - start,
                       reinterpret_cast<LPWSTR>(key.data()), length, nullptr, nullptr, 0))
        return {};
    return key;
}
BrowseItem::Excerpt snippet(const std::string& t, size_t pos, size_t len, SearchField field,
                            bool possible) {
    size_t a = pos, b = pos + len;
    while (a && pos - a < 72 && t[a - 1] != '\0')
        --a;
    while (a < pos && (uint8_t(t[a]) & 0xc0) == 0x80)
        ++a;
    while (b < t.size() && b - (pos + len) < 72 && t[b] != '\0')
        ++b;
    while (b < t.size() && (uint8_t(t[b]) & 0xc0) == 0x80)
        ++b;
    return {t.substr(a, pos - a), t.substr(pos, len), t.substr(pos + len, b - pos - len), possible,
            field};
}
} // namespace openmailstudio::msg::browse_detail
