#include "message_export.h"

#include <array>
#include <filesystem>

#include "openmailstudio/util/output_directory.h"
#include "openmailstudio/util/pending_output.h"
#define NOMINMAX
#include <windows.h>
// bcrypt.h requires the Windows type declarations above.
#include <bcrypt.h>

#include "openmailstudio/msg/msg_candidate.h"

#include "export_storage.h"

namespace openmailstudio::cli {
namespace {
util::DataError io(const char* field) {
    return util::make_error(util::ErrorKind::kIo, field, 0, GetLastError());
}
util::DataError refused(const char* field) {
    return util::make_error(util::ErrorKind::kUnsupported, field, 0);
}
} // namespace
struct PreparedMessageExport::Impl {
    util::OutputLocation output;
    std::wstring requested;
    util::PendingOutput pending;
    HANDLE& file = pending.h;
    uint64_t bytes = 0;
    std::string snapshot;
    std::string format;
    std::vector<std::string> notices;
    bool published = false;
    util::Status write(util::ByteView view, const msg::ExportCancel& cancel) {
        if (view.size() > 2 * msg::kExportContentBytes - bytes)
            return refused("export.output_limit");
        size_t pos = 0;
        while (pos < view.size()) {
            if (cancel && cancel())
                return refused("browse.canceled");
            DWORD written = 0;
            if (!WriteFile(file, view.data() + pos, DWORD(view.size() - pos), &written, nullptr))
                return io("export.write");
            if (!written)
                return util::make_error(util::ErrorKind::kIo, "export.write", 0, ERROR_WRITE_FAULT);
            pos += written;
            bytes += written;
        }
        return {};
    }
};
PreparedMessageExport::PreparedMessageExport(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
PreparedMessageExport::~PreparedMessageExport() = default;
const std::string& PreparedMessageExport::format() const {
    return impl_->format;
}
uint64_t PreparedMessageExport::size() const {
    return impl_->bytes;
}
const std::vector<std::string>& PreparedMessageExport::notices() const {
    return impl_->notices;
}
util::Result<std::unique_ptr<PreparedMessageExport>>
PreparedMessageExport::prepare(msg::BrowseSession& source, uint32_t nid,
                               const std::wstring& destination, const std::string& format,
                               msg::ExportCancel cancel, const RebuildProgress& progress,
                               bool allow_space_estimate) {
    const bool msg_file = format == "msg";
    const bool pst = format == "pst";
    if (pst && (nid || !source.recovery() ||
                _wcsicmp(std::filesystem::path(destination).extension().c_str(), L".pst")))
        return refused("recovery.session");
    if (msg_file && !source.can_export_msg())
        return refused("export.msg_not_verified");
    if (!pst && !msg_file && format != "eml")
        return refused("export.format");
    if (cancel && cancel())
        return refused("browse.canceled");
    auto location = util::output_location(destination);
    if (!location.ok())
        return location.error();
    auto state = std::make_unique<Impl>();
    state->output = location.take();
    state->requested = destination;
    state->snapshot = source.snapshot();
    state->format = format;
    auto absent = util::require_absent(state->output.path);
    if (!absent.ok())
        return absent.error();
    auto directory = state->output.parent.path();
    if (pst && !allow_space_estimate) {
        const auto& scan = *source.recovery();
        // Staged content coexists with the output. Use verified logical values rather
        // than the original file length (free pages and unconfirmed mail are omitted).
        // This is an estimate, not an allocation or a guarantee of success.
        const uint64_t estimate = scan.confirmed_bytes * 2 + scan.confirmed_bytes / 8 +
                                  scan.confirmed * 4096 + source.folders().size() * 16384ull +
                                  (2ull << 20);
        ULARGE_INTEGER available{};
        const auto volumeDirectory = (std::filesystem::path(directory) / L"").wstring();
        if (!GetDiskFreeSpaceExW(volumeDirectory.c_str(), &available, nullptr, nullptr))
            return io("recovery.space_query");
        if (available.QuadPart < estimate)
            return util::make_error(util::ErrorKind::kUnsupported, "recovery.low_space", estimate,
                                    available.QuadPart);
    }
    // Four MiB resident spool, then delete-on-close scratch. No whole-attachment vectors.
    util::ValueSpool spool(directory, 4 * 1024 * 1024, 64 * 1024);
    std::array<unsigned char, 16> random{};
    if (BCryptGenRandom(nullptr, random.data(), ULONG(random.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
        return io("export.random");
    std::wstring leaf = L".openmailstudio-export-";
    constexpr wchar_t hex[] = L"0123456789abcdef";
    for (auto c : random) {
        leaf += hex[c >> 4];
        leaf += hex[c & 15];
    }
    leaf += L".tmp";
    auto temporary = (std::filesystem::path(directory) / leaf).wstring();
    if (!state->pending.create(temporary))
        return io("export.create");
    if (pst) {
        auto data = util::FileWriter::create_temporary(temporary + L".data");
        if (!data.ok())
            return data.error();
        auto journal = util::FileWriter::create_temporary(temporary + L".journal");
        if (!journal.ok())
            return journal.error();
        // Assemble directly into the existing, delete-on-close publication file.
        auto image = util::FileWriter::duplicate_empty_output(state->file);
        if (!image.ok())
            return image.error();
        auto d = data.take(), j = journal.take(), i = image.take();
        auto built = rebuild_pst(source, d, j, i, directory, cancel, progress,
                                 [&] { return util::FileReader::duplicate_output(state->file); });
        if (!built.ok())
            return built.error();
        state->bytes = i.size();
    } else {
        auto view = msg_file ? source.raw_export_view(nid, spool, cancel)
                             : source.export_view(nid, spool, cancel);
        if (!view.ok())
            return view.error();
        if (msg_file) {
            auto init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            if (FAILED(init) && init != RPC_E_CHANGED_MODE)
                return util::make_error(util::ErrorKind::kIo, "export.com", 0, ULONG(init));
            struct Apartment {
                HRESULT hr;
                ~Apartment() { if (SUCCEEDED(hr)) CoUninitialize(); }
            } apartment{init};
            auto backing = Microsoft::WRL::Make<ExportStorageBytes>(state->file, cancel);
            Microsoft::WRL::ComPtr<IStorage> root;
            auto hr = backing ? StgCreateDocfileOnILockBytes(
                                    backing.Get(),
                                    STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &root)
                              : E_OUTOFMEMORY;
            if (backing && backing->write_error())
                return util::make_error(util::ErrorKind::kIo, "export.storage", 0,
                                        backing->write_error());
            if (FAILED(hr))
                return util::make_error(util::ErrorKind::kIo, "export.storage", 0, ULONG(hr));
            std::vector<std::string> omissions, representations;
            auto written = msg::write_msg_candidate(view.value(), root.Get(), false, omissions,
                                                    &representations);
            root.Reset();
            if (cancel && cancel())
                return refused("browse.canceled");
            if (auto error = backing->write_error())
                return util::make_error(util::ErrorKind::kIo, "export.storage", 0, error);
            if (!written.ok())
                return written.error();
            LARGE_INTEGER size;
            if (!GetFileSizeEx(state->file, &size))
                return io("export.size");
            state->bytes = size.QuadPart;
        } else {
            auto written = msg::serialize_eml(
                view.value(), [&](util::ByteView data) { return state->write(data, cancel); },
                cancel, &state->notices);
            if (!written.ok())
                return written.error();
        }
    }
    if (!pst && !FlushFileBuffers(state->file))
        return io("export.flush");
    auto stable = source.check_source();
    if (!stable.ok())
        return stable.error();
    if (cancel && cancel())
        return refused("browse.canceled");
    return std::unique_ptr<PreparedMessageExport>(new PreparedMessageExport(std::move(state)));
}
util::Status PreparedMessageExport::commit(msg::BrowseSession& source, msg::ExportCancel cancel) {
    if (impl_->published)
        return refused("export.already_published");
    auto stable = source.check_source();
    if (!stable.ok())
        return stable;
    if (source.snapshot() != impl_->snapshot)
        return refused("browse.stale_session");
    if (cancel && cancel())
        return refused("browse.canceled");
    const auto& path = impl_->output.path;
    if (!util::same_output(impl_->requested, path, impl_->output.parent))
        return util::make_error(util::ErrorKind::kIo, "export.destination_changed", 0);
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(impl_->file, &length) || uint64_t(length.QuadPart) != impl_->bytes)
        return util::make_error(util::ErrorKind::kIo, "export.size", 0);
    if (const auto error = impl_->pending.publish_to(path)) {
        SetLastError(error);
        return io(error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ? "output.exists"
                                                                              : "export.publish");
    }
    impl_->published = true;
    return {};
}
int run_message_export(int argc, wchar_t** argv) {
    if (argc != 7 || std::wstring_view(argv[3]) != L"--snapshot") {
        std::fprintf(stderr,
                     "usage: --export-eml|--export-msg NID --snapshot SHA256 input output\n");
        return 1;
    }
    std::wstring number = argv[2], digest = argv[4];
    wchar_t* end = nullptr;
    errno = 0;
    auto nid = std::wcstoull(number.c_str(), &end, 0);
    if (number.empty() || number[0] < L'0' || number[0] > L'9' || errno || !end || *end || !nid ||
        nid > UINT32_MAX || digest.size() != 64 ||
        !std::all_of(digest.begin(), digest.end(),
                     [](auto c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'); }))
        return 1;
    auto fail = [](const util::DataError& e) {
        std::fprintf(stderr, "%s\n", util::format_error(e).c_str());
        return e.kind == util::ErrorKind::kUnsupported ? 2 : e.kind == util::ErrorKind::kIo ? 1 : 3;
    };
    const char* format = std::wstring_view(argv[1]) == L"--export-msg" ? "msg" : "eml";
    auto opened = msg::BrowseSession::open(argv[5]);
    if (!opened.ok())
        return fail(opened.error());
    auto source = opened.take();
    std::string expected;
    for (auto c : digest)
        expected += static_cast<char>(c);
    if (source->snapshot() != expected)
        return fail(refused("browse.stale_session"));
    auto prepared = PreparedMessageExport::prepare(*source, uint32_t(nid), argv[6], format);
    if (!prepared.ok())
        return fail(prepared.error());
    auto file = prepared.take();
    auto committed = file->commit(*source);
    if (!committed.ok())
        return fail(committed.error());
    std::printf("exported %s bytes=%llu\n", format, static_cast<unsigned long long>(file->size()));
    for (const auto& notice : file->notices())
        std::printf("notice=%s\n", notice.c_str());
    return 0;
}
} // namespace openmailstudio::cli
