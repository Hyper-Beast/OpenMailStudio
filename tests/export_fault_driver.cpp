// Only this test executable supplies fault behavior. No switches in the application.
#include <cstdlib>
#include <filesystem>

#define NOMINMAX
#include "../src/cli/export_storage.h"
#include "../src/gui/mcp/export.h"
#include "../src/gui/workspace_roles.h"

namespace {
using namespace openmailstudio;
using namespace gui::mcp;

int checkErrors(const fs::path& directory) {
    if (outputFailure(ERROR_DISK_FULL).code != "disk_full" ||
        outputFailure(ERROR_HANDLE_DISK_FULL).code != "disk_full" ||
        outputFailure(ERROR_WRITE_FAULT).code != "write_failed" ||
        failure("space").string_at("action") != failure("disk_full").string_at("action") ||
        !bool_at(failure("space"), "retryable"))
        return 1;

    // Force an actual write failure without filling a drive or touching a mailbox.
    util::PendingOutput scratch;
    if (!scratch.open(directory))
        return 2;
    Handle readOnly;
    if (!DuplicateHandle(GetCurrentProcess(), scratch.h, GetCurrentProcess(), &readOnly.h,
                         GENERIC_READ, FALSE, 0))
        return 3;
    for (int op = 0; op < 3; ++op) {
        auto bytes = Microsoft::WRL::Make<cli::ExportStorageBytes>(readOnly.h, msg::ExportCancel{});
        if (!bytes || bytes->write_error())
            return 4;
        ULONG done = 0;
        auto hr = op == 0   ? bytes->WriteAt({}, "x", 1, &done)
                  : op == 1 ? bytes->SetSize({})
                            : bytes->Flush();
        if (SUCCEEDED(hr) || !bytes->write_error())
            return 5;
        auto error = bytes->write_error();
        STATSTG info{};
        if (FAILED(bytes->Stat(&info, 0)) || bytes->write_error() != error)
            return 6;
    }
    return 0;
}

int diskFull(const W& source, const W& directory, bool mail) {
    Exporter exporter;
    Job search(mail ? "search_messages" : "search_attachments",
               obj({{"sources", arr({str(utf(source))})}}));
    auto selection = exporter.query(search);
    int attempts = 0;
    exporter.publish = [&]() {
        if (++attempts == 2)
            throw Error{"disk_full"};
    };
    Job save(mail ? "export_messages" : "export_attachments",
             obj({{"resultId", at(selection, "resultId")}, {"directory", str(utf(directory))}}));
    if (mail)
        save.args.object["format"] = str("eml");
    auto report = mail ? exporter.save(save) : exporter.attachments(save);
    if (attempts != 2 || save.progress != 2 || num(report, "saved") != 1 ||
        num(report, "writeFailed") != 1 || num(report, "readFailed") != 0 ||
        num(report, "remaining") != save.total - 2 || report.at("cancelled") ||
        report.string_at("exportError") != "disk_full" || save.outputPaths.size() != 1)
        return 7;
    return 0;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && W(argv[1]) == L"--mcp")
        return gui::mcp::serve(argc, argv, false, true);
    if (argc == 2 && W(argv[1]) == L"--browse-worker") {
        if (!gui::ws::private_browse_pipe())
            return 5;
        return cli::run_browse_worker([] {
            // The next command after a prepared export is the commit. Exit
            // before acknowledging it, leaving the parent unable to infer success.
            wchar_t path[1024]{};
            auto n = GetEnvironmentVariableW(L"OPENMAILSTUDIO_TEST_PENDING_DIR", path, 1024);
            if (n && n < 1024)
                for (const auto& entry : fs::directory_iterator(path))
                    if (entry.path().filename().native().starts_with(L".openmailstudio-export-"))
                        std::_Exit(91);
        });
    }
    if (argc == 3 && W(argv[1]) == L"--errors")
        return checkErrors(argv[2]);
    if (argc == 4 && (W(argv[1]) == L"--mail" || W(argv[1]) == L"--files"))
        return diskFull(argv[2], argv[3], W(argv[1]) == L"--mail");
    return 2;
}
