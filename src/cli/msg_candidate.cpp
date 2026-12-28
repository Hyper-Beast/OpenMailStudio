// Development experiment only. Optional protected account data is bound to one frozen item.
#define NOMINMAX
#include "openmailstudio/msg/msg_candidate.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <objbase.h>
#include <windows.h>
#include <wrl/client.h>

#include "openmailstudio/msg/browse.h"
#include "openmailstudio/util/directory_pin.h"
#include "openmailstudio/util/file_writer.h"

#include "msg_account_supplement.h"
#include "msg_comparison.h"

namespace {
using namespace openmailstudio;
struct Temp {
    std::wstring path;
    bool owned = false;
    ~Temp() {
        if (owned)
            DeleteFileW(path.c_str());
    }
};
int error(const util::DataError& e) {
    std::fprintf(stderr, "%s\n", util::format_error(e).c_str());
    return e.kind == util::ErrorKind::kUnsupported ? 2 : 1;
}
int run(const wchar_t* snapshot, const wchar_t* decimal_nid, const wchar_t* source,
        const wchar_t* destination, bool partial, bool outlook_layout, bool omit_sent_folder,
        const wchar_t* supplement) {
    const std::wstring hash = snapshot, digits = decimal_nid, dest = destination;
    if (hash.size() != 64 || hash.find_first_not_of(L"0123456789abcdef") != hash.npos ||
        digits.empty() || digits.find_first_not_of(L"0123456789") != digits.npos ||
        (partial && !dest.ends_with(L".partial.msg")))
        return 1;
    auto ascii = [](const std::wstring& src) {
        std::string out;
        for (auto ch : src)
            out.push_back(static_cast<char>(ch));
        return out;
    };
    auto number = ascii(digits);
    uint32_t nid = 0;
    auto parsed = std::from_chars(number.data(), number.data() + number.size(), nid);
    if (!nid || parsed.ec != std::errc{} || parsed.ptr != number.data() + number.size())
        return 1;
    auto where = util::output_location(dest);
    if (!where.ok())
        return error(where.error());
    auto absent = util::require_absent(where.value().path);
    if (!absent.ok())
        return error(absent.error());
    auto opened = msg::BrowseSession::open(source);
    if (!opened.ok())
        return error(opened.error());
    auto session = opened.take();
    if (session->snapshot() != ascii(hash))
        return error(
            util::make_error(util::ErrorKind::kUnsupported, "candidate.snapshot_mismatch", 0));
    session->decode_threads(1);
    auto dir = where.value().parent.path();
    util::ValueSpool spool(dir, 4 * 1024 * 1024, 64 * 1024);
    auto view = session->raw_export_view(nid, spool);
    if (!view.ok())
        return error(view.error());
    std::optional<msg::MsgAccountValues> account;
    if (supplement) {
        if (!outlook_layout)
            return 1;
        auto bound = cli::read_msg_account(supplement, session->snapshot(), nid, view.value());
        if (!bound.ok())
            return error(bound.error());
        account = bound.take();
    }
    GUID guid{};
    wchar_t guidtext[40];
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, guidtext, 40))
        return 1;
    Temp tmp{(std::filesystem::path(dir) / (std::wstring(L".msg-candidate-") + guidtext + L".tmp"))
                 .wstring()};
    std::vector<std::string> omitted, journal;
    {
        Microsoft::WRL::ComPtr<IStorage> storage;
        // One root transaction reproduces the directory/FAT allocation observed on
        // independently saved synthetic Outlook MSGs. Let IStorage allocate all SIDs.
        const DWORD mode = STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_FAILIFTHERE |
                           (outlook_layout ? STGM_TRANSACTED : STGM_DIRECT);
        HRESULT hr = StgCreateDocfile(tmp.path.c_str(), mode, 0, &storage);
        if (FAILED(hr))
            return error(
                util::make_error(util::ErrorKind::kIo, "candidate.create_storage", 0, ULONG(hr)));
        tmp.owned = true;
        auto rc = msg::write_msg_candidate(view.value(), storage.Get(), partial, omitted,
                                           outlook_layout ? &journal : nullptr, omit_sent_folder,
                                           account ? &*account : nullptr);
        if (!rc.ok())
            return error(rc.error());
    }
    auto stable = session->check_source();
    if (!stable.ok())
        return error(stable.error());
    {
        auto stage = util::FileWriter::open_private_existing(tmp.path);
        if (!stage.ok())
            return error(stage.error());
        auto flushed = stage.take();
        auto flush = flushed.flush();
        if (!flush.ok())
            return error(flush.error());
        auto close = flushed.close();
        if (!close.ok())
            return error(close.error());
    }
    auto pub = util::publish_no_replace(tmp.path, where.value().path);
    if (!pub.ok())
        return error(pub.error());
    tmp.owned = false;
    for (const auto& s : omitted)
        std::fprintf(stderr, "candidate.absent_omitted %s\n", s.c_str());
    for (const auto& s : journal)
        std::fprintf(stderr, "candidate.outlook_representation %s\n", s.c_str());
    std::printf("candidate=%s; content_acceptance=NOT_VERIFIED\n",
                omitted.empty() ? "unverified" : "partial");
    return omitted.empty() ? 0 : 2;
}
} // namespace
int openmailstudio::cli::run_msg_comparison(const wchar_t* snapshot, const wchar_t* decimal_nid,
                                     const wchar_t* source, const wchar_t* destination,
                                     bool partial, bool outlook_layout, bool omit_sent_folder,
                                     const wchar_t* account_supplement) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
        return 1;
    struct Uninitialize {
        ~Uninitialize() { CoUninitialize(); }
    } cleanup;
    return run(snapshot, decimal_nid, source, destination, partial, outlook_layout,
               omit_sent_folder, account_supplement);
}
