#include "source_text.h"
#include <algorithm>
#include <cstring>
#define NOMINMAX
#include <windows.h>

namespace openmailstudio::msg {
namespace {
util::DataError invalid(const char* field) {
    return util::make_error(util::ErrorKind::kUnsupported, field, 0);
}
}
// Strict decoder from the r28 EML writer. Keep its codepage set, roundtrip and
// error codes: Windows default mappings are not proof of a recoverable source value.
util::Result<std::string> decode_source_bytes(std::span<const uint8_t> data, uint32_t cp) {
    if (data.empty()) return std::string{};
    if (data.size() > INT_MAX) return invalid("eml_export.value_limit");
    if (!cp) cp = CP_UTF8;
    std::wstring wide;
    if (cp == 1200) {
        if (data.size() % 2) return invalid("eml_export.utf16");
        wide.resize(data.size() / 2);
        for (size_t i=0; i<wide.size(); ++i)
            wide[i] = wchar_t(data[2*i] | unsigned(data[2*i+1]) << 8);
    } else {
        if (cp != 65001 && cp != 20127 && cp != 932 && cp != 936 && cp != 949 && cp != 950 &&
            cp != 28591 && cp != 50220 && cp != 54936 && !(cp >= 1250 && cp <= 1258))
            return invalid("eml_export.charset");
        if (cp == 20127 && std::any_of(data.begin(),data.end(),[](auto c){return c>=128;}))
            return invalid("eml_export.charset");
        auto src = reinterpret_cast<const char*>(data.data());
        const auto count = static_cast<int>(data.size());
        const DWORD flags = cp == 50220 ? 0 : MB_ERR_INVALID_CHARS;
        auto n = MultiByteToWideChar(cp, flags, src, count, nullptr, 0);
        if (!n) return invalid("eml_export.charset");
        if (cp == CP_UTF8 || cp == 20127) return std::string(src, data.size());
        wide.resize(n);
        if (MultiByteToWideChar(cp, flags, src, count, wide.data(), n) != n)
            return invalid("eml_export.charset");
        const DWORD out_flags = cp == 50220 ? 0 : cp == 54936 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
        BOOL used = FALSE;
        auto used_default = cp == 50220 || cp == 54936 ? nullptr : &used;
        const auto size = WideCharToMultiByte(cp,out_flags,wide.data(),n,nullptr,0,nullptr,used_default);
        if (size != count || used) return invalid("eml_export.charset");
        std::string round(size,'\0');
        if (WideCharToMultiByte(cp,out_flags,wide.data(),n,round.data(),size,nullptr,used_default) != size ||
            used || std::memcmp(round.data(),src,data.size()) != 0) return invalid("eml_export.charset");
    }
    const auto length = static_cast<int>(wide.size());
    auto n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),length,nullptr,0,nullptr,nullptr);
    if (!n) return invalid(cp==1200?"eml_export.utf16":"eml_export.charset");
    std::string out(n,'\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),length,out.data(),n,nullptr,nullptr)!=n)
        return invalid(cp==1200?"eml_export.utf16":"eml_export.charset");
    return out;
}
util::Result<std::string> decode_source_string(std::span<const uint8_t> bytes, uint16_t id,
                                               uint16_t type, uint32_t cp, size_t cap) {
    if (type!=0x001e && type!=0x001f) return invalid("eml_export.property_type");
    if (bytes.size()>cap) return invalid("eml_export.value_limit");
    // MS-PST 2.5.3.1.1.1: remove Subject prefix metadata, retaining the visible prefix.
    if (id==0x0037 && !bytes.empty() && bytes[0]==1 &&
        (type==0x001e || (bytes.size()>=2 && bytes[1]==0))) {
        const size_t prefix=type==0x001f?4:2;
        if (bytes.size()<prefix) return invalid("eml_export.subject_metadata");
        bytes=bytes.subspan(prefix);
    }
    auto decoded=decode_source_bytes(bytes,type==0x001f?1200:cp);
    if (!decoded.ok()) return decoded.error();
    auto text=decoded.take();
    if (!text.empty() && text.back()=='\0') text.pop_back();
    if (text.size()>cap*2 || text.find('\0')!=text.npos) return invalid("eml_export.text_value");
    return text;
}
void consume_html_bom(std::span<const uint8_t>& bytes, uint32_t& cp) {
    if (bytes.size()>=2 && bytes[0]==0xff && bytes[1]==0xfe) {
        bytes=bytes.subspan(2);cp=1200;
    } else if (bytes.size()>=3 && bytes[0]==0xef && bytes[1]==0xbb && bytes[2]==0xbf) {
        bytes=bytes.subspan(3);cp=65001;
    }
}
}
