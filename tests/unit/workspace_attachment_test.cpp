#include <filesystem>
#include <fstream>

#include "openmailstudio/msg/standalone_file.h"
#include "openmailstudio/util/workspace.h"

#include "../../src/cli/message_export.h"
#include "../../src/cli/recovery_tree.h"
#include "../../src/gui/preview_navigation.h"
#include "../../src/gui/workspace_attachment.h"
#include "../../src/gui/workspace_brand.h"
#include "../../src/gui/workspace_export_tree.h"
#include "../../src/gui/workspace_reader_style.h"
#include "../browse_fixture.h"
#include "test_support.h"
#ifdef TEST_ATTACHMENT_SHELL
#include "../../src/gui/workspace_shell_files.h"
static std::filesystem::path handed_off;
static std::vector<std::filesystem::path> copies;
static const char* inspect_copy(HWND, const std::wstring& path) {
    handed_off = path;
    copies.emplace_back(path);
    std::ifstream zone(std::filesystem::path(path + L":Zone.Identifier"), std::ios::binary);
    std::string mark{std::istreambuf_iterator<char>(zone), {}};
    TEST_CHECK(mark.find("ZoneId=3") != mark.npos);
    return "ok";
}
static const char* reject_copy(HWND owner, const std::wstring& path) {
    inspect_copy(owner, path);
    return "open_failed";
}
static const char* modify_copy(HWND owner, const std::wstring& path) {
    inspect_copy(owner, path);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << "external application changes";
    return "ok";
}
#endif
static std::vector<uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
namespace ws = openmailstudio::gui::ws;
int main() {
    {
        using openmailstudio::gui::allow_preview_navigation;
        const auto target = L"https://mail.invalid/42/document";
        bool pending = false;
        TEST_CHECK(allow_preview_navigation(L"about:blank", L"", true, pending));
        pending = true;
        TEST_CHECK(!allow_preview_navigation(L"about:blank", target, false, pending));
        TEST_CHECK(!allow_preview_navigation(L"https://mail.invalid/41/document", target, false,
                                             pending));
        TEST_CHECK(!allow_preview_navigation(L"https://example.invalid", target, false, pending));
        TEST_CHECK(allow_preview_navigation(target, target, false, pending));
        TEST_CHECK(!allow_preview_navigation(target, target, false, pending));
        TEST_CHECK(!allow_preview_navigation(L"https://example.invalid", target, false, pending));
    }
    {
        std::vector<openmailstudio::msg::BrowseFolder> src;
        auto add = [&](uint32_t id, uint32_t parent, bool mail) {
            auto& f = src.emplace_back();
            f.nid = id;
            f.parent = parent;
            f.normal = mail;
            f.name = "same";
        };
        add(40, 41, true);
        add(41, 40, true);
        add(42, 41, true);
        add(50, 999, true);
        uint32_t last = 1027;
        auto out = openmailstudio::cli::recovery_tree(src, last);
        TEST_CHECK(out.size() == 5);
        for (const auto& b : out)
            if (b.source) {
                TEST_CHECK(b.parent < out.size());
                if (b.source->nid == 42)
                    TEST_CHECK(out[b.parent].source && out[b.parent].source->nid == 41);
                else
                    TEST_CHECK(!out[b.parent].source);
            }
    }
    {
        std::vector<openmailstudio::msg::BrowseFolder> folders(2);
        folders[0].nid = 100;
        folders[0].ipm_root = true;
        folders[1].parent = 100;
        folders[1].nid = 101;
        folders[1].name = "Deleted Items";
        uint32_t last = 1027;
        auto out = openmailstudio::cli::recovery_tree(folders, last);
        TEST_CHECK(out.size() == 1 && out[0].source == &folders[1] &&
                   out[0].folder.name == u"Deleted Items (101)");
        folders[1].name = "已删除邮件";
        folders[1].wastebasket = true;
        TEST_CHECK(openmailstudio::cli::recovery_tree(folders, last).empty());
        folders[1].normal = 1;
        TEST_CHECK(openmailstudio::cli::recovery_tree(folders, last).size() == 1);
    }
    std::string prolog = "<!-- <head> --><!DOCTYPE html><HTML lang='en'><HEAD data-x='>'>";
    std::string markup = prolog + "</HEAD><body><plaintext>mail tail";
    std::vector<uint8_t> body(markup.begin(), markup.end());
    openmailstudio::gui::style_reader_copy(body);
    std::string styled(body.begin(), body.end());
    TEST_CHECK(styled.starts_with(prolog + "<style>") &&
               styled.ends_with("</style>" + markup.substr(prolog.size())));
    TEST_CHECK(ws::file_suggestion(L"..\\..\\校样数据.csv") == L"校样数据.csv");
    TEST_CHECK(ws::file_suggestion(L"COM1.txt") != L"COM1.txt");
    TEST_CHECK(ws::file_suggestion(L"company.pdf") == L"company.pdf");
    TEST_CHECK(ws::file_suggestion(std::wstring(175, L'x') + L"😀abc.pdf") ==
               std::wstring(175, L'x') + L".pdf");
    for (auto reserved : {L"COM¹.txt", L"con .txt", L"conin$.pdf", L"lpT0.eml"}) {
        TEST_CHECK(ws::file_suggestion(reserved) != reserved);
        TEST_CHECK(!openmailstudio::util::output_location(reserved).ok());
    }
    TEST_CHECK(ws::file_suggestion(L"a.pdf:side") == L"a.pdf_side");
    TEST_CHECK(ws::mail_file_suggestion(L"报价: A/B\\C<>\"|?* . ") == L"报价 ABC.eml");
    TEST_CHECK(ws::mail_file_suggestion(L"\x0001\x0005RE: 测试") == L"RE 测试.eml");
    TEST_CHECK(ws::mail_file_suggestion(L"<>:\"/\\|?* . ") == L"message.eml");
    TEST_CHECK(ws::mail_file_suggestion(L"CON") == L"message_CON.eml");
    TEST_CHECK(ws::readerTitle(L"example.msg") == L"example.msg");
    TEST_CHECK(ws::readerTitle(L"example\u202E.eml") == L"example .eml");
    TEST_CHECK(ws::readerTitle({}) == ws::productName);
    TEST_CHECK(ws::mail_file_suggestion(L"LPT1.txt") == L"message_LPT1.txt.eml");
    TEST_CHECK(ws::mail_file_suggestion(std::wstring(179, L'文') + L"😀").size() == 183);
    auto file = std::filesystem::temp_directory_path() /
                (L"openmailstudio-attachment-" + std::to_wstring(GetCurrentProcessId()) + L".bin");
    std::vector<uint8_t> original{0, 255, 'x', 0, 11};
    auto wsdir = std::make_shared<openmailstudio::util::Workspace>(file.parent_path().wstring(), 65536);
    openmailstudio::util::SpillBuffer payload(wsdir), other(wsdir);
    uint8_t three = 3;
    TEST_CHECK(payload.append({original.data(), original.size()}).ok() &&
               other.append({&three, 1}).ok());
    auto folder = file;
    folder += L".batch";
    TEST_CHECK(std::filesystem::create_directory(folder));
    if (std::filesystem::is_empty(folder)) {
        struct Interrupted final : openmailstudio::util::ByteSource {
            uint64_t size() const override { return 65536; }
            openmailstudio::util::Status read_at(uint64_t offset, uint8_t* out, size_t n) const override {
                if (offset)
                    return openmailstudio::util::make_error(openmailstudio::util::ErrorKind::kIo, "read", offset);
                std::fill_n(out, n, uint8_t{42});
                return {};
            }
        } interrupted;
        TEST_CHECK(std::string_view(ws::write_attachment((folder / L"未完成.bin").c_str(),
                                                         interrupted)) == "error");
        TEST_CHECK(std::filesystem::is_empty(folder));
        TEST_CHECK(!openmailstudio::util::output_location(L"\\\\?\\GLOBALROOT\\Device\\test.bin").ok());
        {
            auto parent = openmailstudio::util::DirectoryPin::open(folder.wstring());
            TEST_CHECK(parent.ok());
            if (parent.ok()) {
                auto extended = std::filesystem::path(parent.value().path());
                auto ordinary = folder;
                std::vector<std::filesystem::path> created;
                while (ordinary.wstring().size() < 290) {
                    auto component = std::wstring(64, L'长');
                    extended /= component;
                    ordinary /= component;
                    if (!CreateDirectoryW(extended.c_str(), nullptr)) break;
                    created.push_back(extended);
                }
                TEST_CHECK(ordinary.wstring().size() >= 290);
                auto result = ws::write_attachment((ordinary / L"文档😀.bin").c_str(), payload);
                TEST_CHECK(std::string_view(result) == "ok");
                auto saved = extended / L"文档😀.bin";
                TEST_CHECK(read_file(saved) == original);
                TEST_CHECK(DeleteFileW(saved.c_str()));
                for (auto it = created.rbegin(); it != created.rend(); ++it)
                    TEST_CHECK(RemoveDirectoryW(it->c_str()));
            }
        }
        const auto fixture = folder / L"synthetic.pst";
        TEST_CHECK(browse_fixture::write(fixture.wstring(), false, false, false, false, true));
        std::filesystem::path report;
        {
            auto session = openmailstudio::msg::BrowseSession::open(fixture.wstring());
            TEST_CHECK(session.ok());
            ws::FolderExportTree tree;
            TEST_CHECK(tree.begin(folder.wstring()));
            // Folder mail export hands the pinned directory's normalized path to
            // the worker, not to the separate attachment-saving helper.
            const auto save = [&](const wchar_t* leaf, const char* format) {
                if (!session.ok())
                    return false;
                auto job = openmailstudio::cli::PreparedMessageExport::prepare(
                    *session.value(), browse_fixture::message(10),
                    (tree.current() / leaf).wstring(), format);
                TEST_OK(job, "prepare file in pinned directory");
                if (!job.ok()) return false;
                auto committed = job.value()->commit(*session.value());
                TEST_OK(committed, "publish file in pinned directory");
                return committed.ok();
            };
            TEST_CHECK(tree.enter(0, 10, L"Parent") && tree.enter(1, 11, L"Same"));
            TEST_CHECK(save(L"one.eml", "eml"));
            TEST_CHECK(tree.enter(1, 12, L"Same") && save(L"two.msg", "msg"));
            TEST_CHECK(tree.record_failure(12, "subject\r\nwith tab\t", "candidate.class") &&
                       tree.finish_report());
            report = tree.failure_path();
            auto bytes = read_file(report);
            std::string log(bytes.begin(), bytes.end());
            TEST_CHECK(log.find("subject  with tab \t12\tcandidate.class\r\n") != log.npos);
            TEST_CHECK(tree.enter(1, 12, L"Same"));
            TEST_CHECK(tree.current().filename() == L"Same - 12 (2)");
            TEST_CHECK(std::filesystem::is_empty(tree.current()));
            TEST_CHECK(!tree.enter(3, 13, L"Bad depth"));
        }
        std::filesystem::remove(report);
        {
            auto eml = openmailstudio::msg::StandaloneFile::open(
                (folder / L"Parent" / L"Same" / L"one.eml").wstring(), false, {});
            auto msg = openmailstudio::msg::StandaloneFile::open(
                (folder / L"Parent" / L"Same - 12" / L"two.msg").wstring(), true, {});
            TEST_CHECK(eml.ok() && msg.ok() && !eml.value()->record.subject.empty() &&
                       eml.value()->record.subject == msg.value()->record.subject);
        }
        std::filesystem::remove(fixture);
        std::filesystem::remove_all(folder / L"Parent");
        {
            openmailstudio::util::OutputDirectory target;
            TEST_CHECK(target.open(folder.wstring(), true));
            TEST_CHECK(ws::save_batch_entry(target, L"records.csv", payload));
            TEST_CHECK(ws::save_batch_entry(target, L"..\\records.csv", other));
        }
        TEST_CHECK(read_file(folder / L"records.csv") == original);
        TEST_CHECK(read_file(folder / L"records (2).csv") == std::vector<uint8_t>{3});
        std::filesystem::remove(folder / L"records.csv");
        std::filesystem::remove(folder / L"records (2).csv");
        std::filesystem::remove(folder);
    }
#ifdef TEST_ATTACHMENT_SHELL
    TEST_CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    {
        ws::ShellFiles shell;
        const auto pdf = shell.icon(L"proof.pdf"), csv = shell.icon(L"校样数据.CSV");
        TEST_CHECK(pdf.starts_with("data:image/png;base64,iVBOR") &&
                   csv.starts_with("data:image/png;base64,iVBOR"));
        TEST_CHECK(pdf.find('\0') == pdf.npos && csv.find('\0') == csv.npos);
        TEST_CHECK(shell.icon(L"another.csv") == csv);
        for (auto unsafe : {L"link.url", L"document.pdf.EXE", L"photo.lnk", L"..\\a.pdf",
                            L"auto.cmd", L"a.txt:side"})
            TEST_CHECK(std::string_view(shell.open(nullptr, unsafe, payload, inspect_copy)) ==
                       "save_only");
        // Missing or busy readers must never fall back to the Windows association.
        for (auto name : {L"note.msg", L"note.eml"}) {
            TEST_CHECK(std::string_view(shell.open(nullptr, name, payload, inspect_copy)) ==
                       "save_only");
            auto busy = [](const std::wstring&, std::shared_ptr<void>) { return false; };
            TEST_CHECK(std::string_view(shell.open(nullptr, name, payload, inspect_copy, busy)) ==
                       "open_failed");
        }
        TEST_CHECK(handed_off.empty());
        TEST_CHECK(std::string_view(shell.open(nullptr, L"校样数据.csv", payload, inspect_copy)) ==
                   "ok");
        TEST_CHECK(handed_off.filename() == L"校样数据.csv" && read_file(handed_off) == original);
        TEST_CHECK(std::string_view(shell.open(nullptr, L"报价.XLS", payload, inspect_copy)) ==
                   "ok");
        TEST_CHECK(handed_off.filename() == L"报价.XLS" && read_file(handed_off) == original);
        // Formats outside the old document list reach the system handoff unchanged.
        for (auto name : {L"assembly.step", L"archive.zip", L"sample.openmailstudio-test-format"}) {
            TEST_CHECK(std::string_view(shell.open(nullptr, name, payload, inspect_copy)) == "ok");
            TEST_CHECK(handed_off.filename() == name && read_file(handed_off) == original);
        }
        // The receiving application can move or remove its copy. The shell
        // stays alive across mailboxes, so empty directories cannot wait for exit.
        DWORD before = 0, after = 0;
        TEST_CHECK(GetProcessHandleCount(GetCurrentProcess(), &before));
        auto first = copies.size();
        for (int i = 0; i < 64; ++i) {
            auto result = shell.open(nullptr, L"consumed.csv", payload, inspect_copy);
            TEST_CHECK(std::string_view(result) == "ok");
            if (std::string_view(result) != "ok")
                break;
            TEST_CHECK(std::filesystem::remove(handed_off));
        }
        TEST_CHECK(GetProcessHandleCount(GetCurrentProcess(), &after));
        std::printf("External copies consumed: 64, handles: %lu -> %lu\n", before, after);
        TEST_CHECK(after <= before + 12);
        TEST_CHECK(copies.size() == first + 64 &&
                   !std::filesystem::exists(copies[first].parent_path()));
        for (size_t i = 0; i < first; ++i)
            TEST_CHECK(read_file(copies[i]) == original);
    }
    TEST_CHECK(!handed_off.empty() && !std::filesystem::exists(handed_off));
    for (const auto& copy : copies) {
        TEST_CHECK(!std::filesystem::exists(copy));
        TEST_CHECK(!std::filesystem::exists(copy.parent_path()));
    }
    {
        ws::ShellFiles shell;
        TEST_CHECK(std::string_view(shell.open(nullptr, L"rejected.csv", payload, reject_copy)) ==
                   "open_failed");
        TEST_CHECK(!std::filesystem::exists(handed_off.parent_path()));
        TEST_CHECK(std::string_view(shell.open(nullptr, L"modified.csv", payload, modify_copy)) ==
                   "ok");
    }
    TEST_CHECK(std::filesystem::exists(handed_off));
    TEST_CHECK(read_file(handed_off) != original);
    std::filesystem::remove(handed_off);
    std::filesystem::remove(handed_off.parent_path());
    // A receiver may rename the input inside its private directory. Reaping
    // the old name must leave that directory and the new name untouched.
    std::filesystem::path moved;
    {
        ws::ShellFiles shell;
        auto result = shell.open(nullptr, L"input.csv", payload, inspect_copy);
        TEST_CHECK(std::string_view(result) == "ok");
        if (std::string_view(result) == "ok") {
            moved = handed_off.parent_path() / L"accepted.csv";
            std::filesystem::rename(handed_off, moved);
            TEST_CHECK(std::string_view(shell.open(nullptr, L"next.csv", payload, inspect_copy)) ==
                       "ok");
            TEST_CHECK(read_file(moved) == original);
        }
    }
    if (!moved.empty()) {
        TEST_CHECK(read_file(moved) == original);
        std::filesystem::remove(moved);
        std::filesystem::remove(moved.parent_path());
    }
    CoUninitialize();
#endif
    auto status = std::string(ws::write_attachment(file.c_str(), payload));
    TEST_CHECK(status == "ok");
    if (status == "ok") {
        TEST_CHECK(std::string(ws::write_attachment(file.c_str(), other)) == "exists");
        std::ifstream in(file, std::ios::binary);
        auto actual = std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
        TEST_CHECK(actual == original);
        in.close();
        std::filesystem::remove(file);
    }
    return openmailstudio::test::finish("workspace_attachment_test");
}
