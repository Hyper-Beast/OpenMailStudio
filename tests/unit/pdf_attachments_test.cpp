#include <filesystem>
#include <format>
#include <fstream>
#include <string>

#include "openmailstudio/util/pending_output.h"

#include "../../src/gui/pdf_attachments.h"
#include "test_support.h"

using openmailstudio::gui::ws::PdfAttachments;

static std::string sample() {
    std::string s = "%PDF-1.4\n";
    auto catalog = s.size();
    s += "1 0 obj\n<</Type /Catalog\n/Pages 2 0 R\n/ViewerPreferences <</DisplayDocTitle "
         "true>>>>\nendobj\n";
    auto pages = s.size();
    s += "2 0 obj\n<</Type /Pages /Kids [] /Count 0>>\nendobj\n";
    auto link = s.size();
    s += "3 0 obj\n<</Type /Annot\n/Subtype /Link\n/F 4\n/Border [0 0 0]\n/Rect [10 20 30 40]\n"
         "/A <</Type /Action\n/S /URI\n/URI (https://mail.invalid/pdf-attachment/2)>>\n"
         "/StructParent 1>>\nendobj\n";
    return s +
           std::format(
               "xref\n0 4\n0000000000 65535 f \n{:010} 00000 n \n{:010} 00000 n \n{:010} 00000 n \n"
               "trailer\n<</Size 4\n/Root 1 0 R>>\nstartxref\n{}\n%%EOF\n",
               catalog, pages, link, s.size());
}

int main(int argc, char** argv) {
    auto base = sample();
    auto dir = std::filesystem::temp_directory_path();
    // Optionally exercise a real PrintToPdfStream sample for external reader checks.
    if (argc == 3) {
        std::ifstream in(argv[1], std::ios::binary);
        base.assign(std::istreambuf_iterator<char>(in), {});
        dir = std::filesystem::absolute(argv[2]).parent_path();
    }
    openmailstudio::util::PendingOutput out;
    TEST_CHECK(out.open(dir));
    DWORD n = 0;
    TEST_CHECK(WriteFile(out.h, base.data(), static_cast<DWORD>(base.size()), &n, nullptr));
    // A plain job must not publish a partial print stream just because it has a PDF header.
    PdfAttachments plain;
    TEST_CHECK(!plain.begin(out.h, n));
    TEST_CHECK(plain.begin(out.h, 8) != nullptr);
    TEST_CHECK(plain.begin(out.h, n - 3) != nullptr);
    TEST_CHECK(plain.begin(out.h, n - 64) != nullptr);
    PdfAttachments mixed;
    TEST_CHECK(mixed.add(1, 1, L"Report.pdf") == L"Report.pdf");
    TEST_CHECK(mixed.add(1, 2, L"report (2).PDF") == L"report (2).PDF");
    TEST_CHECK(mixed.add(2, 1, L"REPORT.PDF") == L"REPORT (3).PDF");
    TEST_CHECK(mixed.add(2, 2, L"report.pdf") == L"report (4).pdf");
    TEST_CHECK(mixed.add(2, 3, L"Été.txt") == L"Été.txt");
    TEST_CHECK(mixed.add(2, 4, L"été.TXT") == L"été (2).TXT");
    PdfAttachments files;
    TEST_CHECK(files.add(11, 1, L"../报价😀.txt") == L"报价😀.txt");
    TEST_CHECK(files.add(22, 1, L"报价😀.txt") == L"报价😀 (2).txt");
    TEST_CHECK(files.add(22, 2, L"a(b).bin") == L"a(b).bin");
    TEST_CHECK(files.begin(out.h, n - 10) != nullptr);
    for (size_t offset = 0; offset < base.size(); offset += 11)
        files.observe(std::string_view(base).substr(offset, 11));
    TEST_CHECK(!files.begin(out.h, n));
    TEST_CHECK(files.next()->message == 11);
    TEST_CHECK(!files.append(4, "ab"));
    TEST_CHECK(files.offset() == 2);
    TEST_CHECK(files.append(5, "cd") != nullptr);
    TEST_CHECK(!files.append(4, "cd"));
    TEST_CHECK(files.next()->message == 22 && files.offset() == 0);
    TEST_CHECK(!files.append(0, ""));
    TEST_CHECK(files.finish() != nullptr);
    TEST_CHECK(!files.append(3, std::string_view("\0\xff\n", 3)));
    TEST_CHECK(!files.next() && !files.finish());
    LARGE_INTEGER size{};
    TEST_CHECK(GetFileSizeEx(out.h, &size));
    std::string data(static_cast<size_t>(size.QuadPart), '\0');
    TEST_CHECK(SetFilePointerEx(out.h, {}, nullptr, FILE_BEGIN));
    TEST_CHECK(ReadFile(out.h, data.data(), static_cast<DWORD>(data.size()), &n, nullptr));
    TEST_CHECK(data.find("/PageMode /UseAttachments") != data.npos);
    if (argc != 3) {
        TEST_CHECK(data.find("/Subtype /FileAttachment") != data.npos);
        TEST_CHECK(data.find("/Rect [10 20 30 40]") != data.npos);
        TEST_CHECK(data.find("/FS 7 0 R") != data.npos);
        TEST_CHECK(data.find("https://mail.invalid/") == data.npos);
    }
    TEST_CHECK(data.find("stream\nabcd\nendstream") != data.npos);
    TEST_CHECK(data.find("/EmbeddedFiles") != data.npos);
    TEST_CHECK(data.find("/Prev " + std::to_string(base.rfind("\nxref\n") + 1)) != data.npos);
    auto xref = std::stoull(data.substr(data.rfind("startxref\n") + 10));
    TEST_CHECK(data.substr(xref).starts_with("xref\n"));
    if (argc == 3)
        TEST_CHECK(!out.publish_to(std::filesystem::absolute(argv[2]).wstring()));
    return openmailstudio::test::failure_count() ? 1 : 0;
}
