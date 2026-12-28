#define NOMINMAX
#include <filesystem>
#include <objbase.h>
#include <windows.h>
#include <wrl/client.h>

#include "openmailstudio/msg/mail_document.h"
#include "openmailstudio/msg/standalone_file.h"

#include "test_support.h"

using Microsoft::WRL::ComPtr;
using openmailstudio::msg::StandaloneFile;
using Bytes = std::vector<uint8_t>;
constexpr auto create = STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE;
bool write(IStorage* s, const wchar_t* name, const Bytes& bytes) {
    ComPtr<IStream> stm;
    ULONG n = 0;
    return SUCCEEDED(s->CreateStream(name, create, 0, 0, &stm)) &&
           SUCCEEDED(stm->Write(bytes.data(), ULONG(bytes.size()), &n)) && n == bytes.size();
}
void prop(Bytes& b, uint32_t tag, uint32_t value) {
    for (auto n : {tag, 6u, value, 0u})
        for (int i = 0; i < 4; ++i)
            b.push_back(uint8_t(n >> (8 * i)));
}
int main() {
    wchar_t tmp[MAX_PATH]{}, name[MAX_PATH]{};
    TEST_CHECK(GetTempPathW(MAX_PATH, tmp) && GetTempFileNameW(tmp, L"s4m", 0, name));
    struct Cleanup {
        const wchar_t* name;
        ~Cleanup() { DeleteFileW(name); }
    } cleanup{name};
    {
        ComPtr<IStorage> s;
        TEST_CHECK(SUCCEEDED(StgCreateDocfile(name, create, 0, &s)));
        TEST_CHECK(write(s.Get(), L"Other", {1, 2, 3}));
    }
    TEST_CHECK(!StandaloneFile::open(name, true, {}).ok());
    {
        ComPtr<IStorage> s;
        TEST_CHECK(SUCCEEDED(StgCreateDocfile(name, create, 0, &s)));
        Bytes b(32);
        prop(b, 0x001a001e, 9);
        prop(b, 0x0037001e, 5);
        prop(b, 0x3ffd0003, 1252);
        // Unused bytes in the root property header are not an MSG signature.
        b[0] = 17;
        TEST_CHECK(write(s.Get(), L"__properties_version1.0", b));
        TEST_CHECK(
            write(s.Get(), L"__substg1.0_001A001E", {'I', 'P', 'M', '.', 'N', 'o', 't', 'e'}));
        TEST_CHECK(write(s.Get(), L"__substg1.0_0037001E", {'c', 'a', 'f', 0xe9}));
        // Orphan stream: the table has no body property.
        TEST_CHECK(write(s.Get(), L"__substg1.0_1000001E", {'x'}));
        TEST_CHECK(write(s.Get(), L"Other", Bytes(6000, 'a')));
    }
    {
        auto r = StandaloneFile::open(name, true, {});
        TEST_CHECK(r.ok());
        auto it = r.value()->item(0);
        TEST_CHECK(it.state == "ok" && it.subject == "café" && it.body_state == "absent" &&
                   !it.plain_available);
    }
    // Structured Storage may still expose every referenced stream when only
    // the end of the last sector is missing. Never report a complete file.
    std::filesystem::resize_file(name, std::filesystem::file_size(name) - 1);
    {
        auto r = StandaloneFile::open(name, true, {});
        if (r.ok()) {
            auto it = r.value()->item(0);
            TEST_CHECK(it.state == "corrupt" && it.subject == "café");
        }
    }
    const std::string plain = "start" + std::string(100 * 1024, 'a') + "tail";
    {
        ComPtr<IStorage> s, attachment;
        TEST_CHECK(SUCCEEDED(StgCreateDocfile(name, create, 0, &s)));
        const std::string cls = "IPM.Note.SMIME.MultipartSigned";
        Bytes root(32);
        root[20] = 1;
        prop(root, 0x001a001e, ULONG(cls.size() + 1));
        prop(root, 0x3ffd0003, 1252);
        TEST_CHECK(write(s.Get(), L"__properties_version1.0", root));
        TEST_CHECK(write(s.Get(), L"__substg1.0_001A001E", Bytes(cls.begin(), cls.end())));
        TEST_CHECK(SUCCEEDED(
            s->CreateStorage(L"__attach_version1.0_#00000000", create, 0, 0, &attachment)));
        const auto content = "Content-Type: multipart/signed; boundary=s\r\n\r\n--s\r\n"
                             "Content-Type: text/plain; charset=utf-8\r\n\r\n" +
                             plain +
                             "\r\n--s\r\nContent-Type: application/pkcs7-signature\r\n"
                             "\r\nsig\r\n--s--\r\n";
        Bytes props(8);
        prop(props, 0x37050003, 1);
        prop(props, 0x37010102, ULONG(content.size()));
        TEST_CHECK(write(attachment.Get(), L"__properties_version1.0", props));
        TEST_CHECK(write(attachment.Get(), L"__substg1.0_37010102",
                         Bytes(content.begin(), content.end())));
    }
    {
        auto opened = StandaloneFile::open(name, true, {});
        TEST_CHECK(opened.ok());
        const auto& mail = *opened.value();
        TEST_CHECK(mail.security == "unverified" && mail.record.body_state == "truncated");
        TEST_CHECK(mail.rich.kind == "plain" &&
                   mail.rich.bytes == Bytes(plain.begin(), plain.end()));
        bool simplified = false;
        auto markup = openmailstudio::msg::reader_markup(mail.rich, simplified);
        TEST_CHECK(markup.ok());
        if (markup.ok()) {
            auto preview = openmailstudio::msg::prepare_preview_html(markup.value(), 1);
            TEST_CHECK(preview.ok() && preview.value().html.find(plain) != std::string::npos);
        }
    }
    std::filesystem::resize_file(name, 511);
    TEST_CHECK(!StandaloneFile::open(name, true, {}).ok());
    return openmailstudio::test::finish("standalone_msg_test");
}
