#define NOMINMAX
#include <filesystem>
#include <windows.h>

// wincrypt.h requires the base Windows types above.
#include <wincrypt.h>

#include "../../src/cli/msg_account_supplement.h"
#include "test_support.h"

using namespace openmailstudio;
using Bytes = std::vector<uint8_t>;
int main() {
    wchar_t dir[MAX_PATH]{}, file[MAX_PATH]{};
    if (!GetTempPathW(MAX_PATH, dir) || !GetTempFileNameW(dir, L"acc", 0, file))
        return 1;
    struct Cleanup {
        const wchar_t* path;
        ~Cleanup() { DeleteFileW(path); }
    } cleanup{file};
    const std::string marker = "OPENMAILSTUDIO-ACCOUNT\x01", snapshot(64, 'a');
    constexpr uint32_t nid = 0x200024;
    const uint32_t tags[] = {0x65e20102, 0x300b0102, 0x1035001f,
                             0x00710102, 0x8580001f, 0x8581001f};
    std::array<Bytes, 6> data{Bytes(22, 7), Bytes(16, 3),  Bytes{'I', 0},
                              Bytes(22, 5), Bytes{'A', 0}, Bytes{'1', 0, 1, 0, 'B', 0}};
    msg::MessageExportView view;
    view.msg_source_ost = true;
    auto& m = view.raw.messages.emplace_back();
    m.nid = nid;
    m.pc_read = true;
    for (size_t i = 0; i < 4; ++i) {
        msg::SubsetValue v;
        v.tag = tags[i];
        v.prop_id = static_cast<uint16_t>(v.tag >> 16);
        v.prop_type = static_cast<uint16_t>(v.tag);
        v.readable = true;
        v.bytes = data[i];
        (i ? m.values : view.contents_revisions).push_back(v);
    }
    auto save = [&](bool tamper = false, bool trailing = false) {
        Bytes raw(marker.begin(), marker.end());
        raw.insert(raw.end(), snapshot.begin(), snapshot.end());
        auto word = [&](uint32_t v) {
            for (unsigned j = 0; j < 4; ++j)
                raw.push_back(uint8_t(v >> (j * 8)));
        };
        word(nid);
        for (size_t i = 0; i < data.size(); ++i) {
            word(tags[i]);
            word(static_cast<uint32_t>(data[i].size()));
            raw.insert(raw.end(), data[i].begin(), data[i].end());
        }
        if (trailing)
            raw.push_back(0);
        DATA_BLOB in{static_cast<DWORD>(raw.size()), raw.data()}, out{};
        if (!CryptProtectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                              &out))
            return false;
        if (tamper)
            out.pbData[out.cbData - 1] ^= 1;
        std::ofstream f(std::filesystem::path(file), std::ios::binary | std::ios::trunc);
        f.write(marker.data(), marker.size());
        f.write(reinterpret_cast<const char*>(out.pbData), out.cbData);
        LocalFree(out.pbData);
        f.close();
        return bool(f);
    };
    auto load = [&]() { return cli::read_msg_account(file, snapshot, nid, view); };
    TEST_CHECK(save());
    auto good = load();
    TEST_CHECK(good.ok() && good.value()[0] == data[4] && good.value()[1] == data[5]);
    TEST_CHECK(!cli::read_msg_account(file, std::string(64, 'b'), nid, view).ok());
    TEST_CHECK(!cli::read_msg_account(file, snapshot, nid + 32, view).ok());
    for (auto& v : m.values) {
        v.bytes.front() ^= 1;
        TEST_CHECK(!load().ok());
        v.bytes.front() ^= 1;
    }
    view.contents_revisions[0].bytes.front() ^= 1;
    TEST_CHECK(!load().ok());
    view.contents_revisions[0].bytes.front() ^= 1;
    TEST_CHECK(save(true) && !load().ok());
    TEST_CHECK(save(false, true) && !load().ok());
    data[4] = {0, 0xd8};
    TEST_CHECK(save() && !load().ok());
    return test::finish("msg_account_supplement_test");
}
