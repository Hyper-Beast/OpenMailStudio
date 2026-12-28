#define NOMINMAX
#include "msg_account_supplement.h"

#include <algorithm>
#include <cstring>
#include <windows.h>

#include <wincrypt.h>

#include "openmailstudio/util/byte_view.h"
#include "openmailstudio/util/file_reader.h"

namespace openmailstudio::cli {
namespace {
constexpr std::string_view magic = "OPENMAILSTUDIO-ACCOUNT\x01";
constexpr size_t limit = 64 * 1024;
constexpr std::array<uint32_t, 6> tags{0x65e20102, 0x300b0102, 0x1035001f,
                                       0x00710102, 0x8580001f, 0x8581001f};
util::DataError bad(const char* field, size_t pos = 0) {
    return util::make_error(util::ErrorKind::kBadField, field, pos);
}
bool unicode(util::ByteView bytes) {
    if (bytes.size() % 2)
        return false;
    bool low = false;
    for (size_t i = 0; i < bytes.size(); i += 2) {
        auto ch = bytes.u16(i).value();
        if (!ch || ((ch >= 0xdc00 && ch <= 0xdfff) != low))
            return false;
        low = ch >= 0xd800 && ch <= 0xdbff;
    }
    return !low;
}
struct Plain {
    DATA_BLOB blob{};
    ~Plain() {
        if (blob.pbData) {
            SecureZeroMemory(blob.pbData, blob.cbData);
            LocalFree(blob.pbData);
        }
    }
};
} // namespace
util::Result<msg::MsgAccountValues> read_msg_account(const std::wstring& path,
                                                     const std::string& snapshot, uint32_t nid,
                                                     const msg::MessageExportView& view) {
    auto f = util::FileReader::open_stable(path);
    if (!f.ok())
        return f.error();
    if (f.value().size() <= magic.size() || f.value().size() > limit)
        return bad("candidate.account_envelope");
    std::vector<uint8_t> sealed(static_cast<size_t>(f.value().size()));
    auto got = f.value().read_at(0, sealed.data(), sealed.size());
    if (!got.ok())
        return got.error();
    if (!std::equal(magic.begin(), magic.end(), sealed.begin()))
        return bad("candidate.account_envelope");
    DATA_BLOB enc{static_cast<DWORD>(sealed.size() - magic.size()), sealed.data() + magic.size()};
    Plain plain;
    if (!CryptUnprotectData(&enc, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                            &plain.blob))
        return bad("candidate.account_protection");
    util::ByteView data(plain.blob.pbData, plain.blob.cbData);
    if (snapshot.size() != 64 || data.size() > limit || !data.in_range(0, magic.size() + 64 + 4) ||
        std::memcmp(data.data(), magic.data(), magic.size()))
        return bad("candidate.account_format");
    size_t pos = magic.size();
    if (std::memcmp(data.data() + pos, snapshot.data(), 64))
        return bad("candidate.account_snapshot", pos);
    pos += 64;
    if (!view.msg_source_ost || data.u32(pos).value() != nid || view.raw.messages.size() != 1 ||
        view.raw.messages[0].nid != nid || !view.raw.messages[0].pc_read)
        return bad("candidate.account_item", pos);
    pos += 4;
    msg::MsgAccountValues output;
    for (size_t i = 0; i < tags.size(); ++i) {
        auto tag = tags[i];
        if (!data.in_range(pos, 8) || data.u32(pos).value() != tag)
            return bad("candidate.account_field", pos);
        size_t n = data.u32(pos + 4).value();
        pos += 8;
        if (!n || n > 8192 || !data.in_range(pos, n) || (i == 0 && (n < 17 || n > 24)))
            return bad("candidate.account_length", pos);
        auto value = data.sub(pos, n).value();
        if (uint16_t(tag) == 31 && !unicode(value))
            return bad("candidate.account_unicode", pos);
        if (i >= 4) {
            output[i - 4].assign(value.data(), value.data() + n);
        } else {
            bool matched = false;
            for (const auto* fields : {&view.raw.messages[0].values, &view.contents_revisions}) {
                if (fields == &view.contents_revisions && i != 0)
                    continue;
                for (const auto& v : *fields) {
                    if (v.prop_id != tag >> 16)
                        continue;
                    if (v.tag != tag || v.absent || !v.readable || v.byte_count() != n)
                        return bad("candidate.account_identity", pos);
                    if (v.source) {
                        std::vector<uint8_t> raw(n);
                        auto rc = v.source->read_at(0, raw.data(), n);
                        if (!rc.ok())
                            return rc.error();
                        if (std::memcmp(raw.data(), value.data(), n))
                            return bad("candidate.account_identity", pos);
                    } else if (std::memcmp(v.bytes.data(), value.data(), n))
                        return bad("candidate.account_identity", pos);
                    matched = true;
                }
            }
            if (!matched)
                return bad("candidate.account_identity", pos);
        }
        pos += n;
    }
    if (pos != data.size())
        return bad("candidate.account_trailing", pos);
    return output;
}
} // namespace openmailstudio::cli
