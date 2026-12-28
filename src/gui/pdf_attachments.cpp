#include "pdf_attachments.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <format>
#include <numeric>

#include "openmailstudio/util/file_suggestion.h"

namespace openmailstudio::gui::ws {
namespace {
// PDF 1.7 reference §§3.4.3–3.4.5. Accept only the single classic xref section
// produced by WebView2/Skia, never search page or font streams for object markers.
bool seek(HANDLE file, uint64_t offset) {
    LARGE_INTEGER pos{};
    pos.QuadPart = static_cast<LONGLONG>(offset);
    return SetFilePointerEx(file, pos, nullptr, FILE_BEGIN);
}
std::string readAt(HANDLE file, uint64_t offset, DWORD count) {
    std::string data(count, '\0');
    DWORD n = 0;
    if (!seek(file, offset) || !ReadFile(file, data.data(), count, &n, nullptr) || n != count)
        return {};
    return data;
}
bool number(std::string_view text, std::string_view key, uint64_t& value, std::string_view suffix) {
    auto at = text.find(key);
    if (at == text.npos)
        return false;
    text.remove_prefix(at + key.size());
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    return ec == std::errc{} &&
           std::string_view(end, text.data() + text.size()).starts_with(suffix);
}

// A successful IStream::Read can report EOF after only a prefix of the print job.
// Require the terminal startxref/%%EOF pair even when there are no files to embed.
bool printTrailer(std::string_view tail, uint64_t size, uint64_t& offset) {
    constexpr std::string_view spaces = " \t\r\n\f";
    constexpr std::string_view marker = "startxref";
    constexpr std::string_view eof = "%%EOF";
    const auto start = tail.rfind(marker);
    if (start == tail.npos)
        return false;
    const auto position = size - tail.size() + start;
    tail.remove_prefix(start + marker.size());
    auto skip = [&] {
        auto end = tail.find_first_not_of(spaces);
        if (!end || end == tail.npos)
            return false;
        tail.remove_prefix(end);
        return true;
    };
    if (!skip())
        return false;
    const auto [end, error] = std::from_chars(tail.data(), tail.data() + tail.size(), offset);
    if (error != std::errc{} || !offset || offset >= position)
        return false;
    tail.remove_prefix(end - tail.data());
    return skip() && tail.starts_with(eof) && tail.find_first_not_of(spaces, eof.size()) == tail.npos;
}

// PDF 1.7 §§3.8.1, 3.10.2. Hex strings cannot inject PDF syntax. /UF
// preserves the complete Windows filename, including UTF-16 surrogate pairs.
std::string filename(std::wstring_view name, bool unicode) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string result = unicode ? "<FEFF" : "<";
    for (unsigned c : name) {
        if (unicode) {
            result += hex[c >> 12];
            result += hex[(c >> 8) & 15];
        } else if (c > 126)
            c = '_';
        result += hex[(c >> 4) & 15];
        result += hex[c & 15];
    }
    return result + ">";
}
} // namespace

std::wstring PdfAttachments::add(uint64_t message, uint64_t child, std::wstring name) {
    name = util::file_suggestion(std::move(name));
    auto [it, fresh] = suffixes.emplace(name, 1);
    if (!fresh) {
        const std::filesystem::path path(name);
        do {
            name = path.stem().wstring() + L" (" + std::to_wstring(++it->second) + L")" +
                   path.extension().wstring();
        } while (!suffixes.emplace(name, 1).second);
    }
    files.push_back({message, child, name});
    return name;
}

// Keep only possible link object locations while copying the print stream. A match
// inside arbitrary binary content cannot be edited unless the xref confirms it.
void PdfAttachments::observe(std::string_view chunk) {
    const auto base = observed - overlap.size();
    observed += chunk.size();
    overlap.append(chunk);
    constexpr std::string_view marker = " 0 obj\n<</Type /Annot\n/Subtype /Link\n";
    for (auto at = overlap.find(marker); at != overlap.npos; at = overlap.find(marker, at + 1)) {
        auto start = overlap.rfind('\n', at);
        if (start == overlap.npos)
            continue;
        ++start;
        uint64_t id = 0;
        if (number(std::string_view(overlap).substr(start), "", id, marker))
            links.emplace(base + start, id);
    }
    if (overlap.size() > 64)
        overlap.erase(0, overlap.size() - 64);
}

// PDF 1.7 §8.4.5, table 8.35. Keep Skia's page reference, rectangle and
// structure parent. Replace the temporary URI action in the private output
// with a reference to the same Filespec used by the document's name tree.
const char* PdfAttachments::bindLinks(uint64_t table) {
    constexpr std::string_view marker = "/URI (https://mail.invalid/pdf-attachment/";
    for (const auto& [start, id] : links) {
        if (!id || id >= first || start >= previous)
            continue;
        uint64_t offset = 0;
        auto entry = readAt(out, table + 20 * id, 20);
        if (!number(entry, "", offset, " 00000 n") || offset != start)
            continue;
        auto obj =
            readAt(out, start, static_cast<DWORD>(std::min<uint64_t>(1024, previous - start)));
        auto end = obj.find("\nendobj");
        if (end == obj.npos)
            return "pdf.invalid";
        obj.resize(end);
        const auto action = obj.find("/A <<");
        const auto uri = obj.find(marker);
        const auto type = obj.find("/Subtype /Link");
        uint64_t index1 = 0;
        if (uri == obj.npos || action >= uri || type >= action ||
            !number(obj, marker, index1, ")>>") || !index1 || index1 > files.size())
            return "pdf.invalid";
        auto replacement = std::format("/FS {} 0 R /Name /Paperclip /AP <</N {} 0 R>>",
                                       first + 2 * index1 - 1, first + 2 * files.size());
        obj.replace(action, obj.find(")>>", uri) + 3 - action, replacement);
        obj.replace(type, std::string_view("/Subtype /Link").size(), "/Subtype /FileAttachment");
        if (obj.size() > end || !seek(out, start))
            return "pdf.invalid";
        obj.resize(end, ' '); // Preserve all original xref offsets.
        position = start;
        if (auto err = write(obj))
            return err;
    }
    return nullptr;
}

const char* PdfAttachments::begin(HANDLE output, uint64_t size) {
    out = output;
    position = size;
    auto tailSize = static_cast<DWORD>(std::min<uint64_t>(size, 4096));
    const auto tail = readAt(out, size - tailSize, tailSize);
    if (tail.size() != tailSize)
        return "pdf.read";
    if (!printTrailer(tail, size, previous))
        return "pdf.invalid";
    if (empty())
        return nullptr;
    auto trailer = tail.rfind("trailer\n");
    if (trailer == tail.npos)
        return "pdf.invalid";
    const auto dict = std::string_view(tail).substr(trailer);
    uint64_t root = 0, metadata = 0;
    if (!number(dict, "/Size ", first, "\n") || first > size / 20 ||
        !number(dict, "/Root ", root, " 0 R") || !root || root >= first ||
        dict.find("/Encrypt") != dict.npos || dict.find("/Prev") != dict.npos)
        return "pdf.invalid";
    if (number(dict, "/Info ", metadata, " 0 R"))
        info = std::format("/Info {} 0 R\n", metadata);
    auto header = std::format("xref\n0 {}\n", first);
    if (readAt(out, previous, static_cast<DWORD>(header.size())) != header)
        return "pdf.invalid";
    auto entry = readAt(out, previous + header.size() + 20 * root, 20);
    uint64_t start = 0;
    if (!number(entry, "", start, " 00000 n") || start >= previous)
        return "pdf.invalid";
    auto object =
        readAt(out, start, static_cast<DWORD>(std::min<uint64_t>(65536, previous - start)));
    auto prefix = std::format("{} 0 obj\n", root);
    auto end = object.find(">>\nendobj");
    if (!object.starts_with(prefix + "<</Type /Catalog") || end == object.npos)
        return "pdf.invalid";
    catalog = object.substr(prefix.size(), end - prefix.size());
    if (catalog.find("/Names") != catalog.npos)
        return "pdf.invalid";
    if (catalog.find("/PageMode") == catalog.npos)
        catalog += "\n/PageMode /UseAttachments";
    if (auto err = bindLinks(previous + header.size()))
        return err;
    if (!seek(out, size))
        return "pdf.write";
    position = size;
    if (catalog.find("/Version") == catalog.npos)
        catalog += "\n/Version /1.7"; // /UF was introduced in PDF 1.7.
    return write("\n");
}

const char* PdfAttachments::write(std::string_view bytes) {
    // Classic xref offsets are ten decimal digits.
    if (bytes.size() > MAXDWORD || position + bytes.size() > 9999999999ULL)
        return "pdf.limit";
    DWORD written = 0;
    if (!WriteFile(out, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)) {
        auto error = GetLastError();
        return error == ERROR_DISK_FULL || error == ERROR_HANDLE_DISK_FULL ? "output.disk_full"
                                                                           : "pdf.write";
    }
    if (written != bytes.size())
        return "pdf.write";
    position += written;
    return nullptr;
}

const char* PdfAttachments::append(uint64_t total, std::string_view bytes) {
    const auto* file = next();
    if (!file || (consumed && total != length) || bytes.size() > total - consumed ||
        (total && bytes.empty()))
        return "pdf.attachment";
    const auto stream = first + 2 * index;
    if (!consumed) {
        length = total;
        offsets.push_back(position);
        if (auto err = write(std::format("{} 0 obj\n<</Type /EmbeddedFile /Length {} "
                                         "/Params <</Size {}>>>>\nstream\n",
                                         stream, total, total)))
            return err;
    }
    if (auto err = write(bytes))
        return err;
    consumed += bytes.size();
    if (consumed != length)
        return nullptr;
    if (auto err = write("\nendstream\nendobj\n"))
        return err;
    offsets.push_back(position);
    if (auto err = write(std::format("{} 0 obj\n<</Type /Filespec /F {} /UF {} "
                                     "/EF <</F {} 0 R /UF {} 0 R>>>>\nendobj\n",
                                     stream + 1, filename(file->name, false),
                                     filename(file->name, true), stream, stream)))
        return err;
    ++index;
    consumed = 0;
    return nullptr;
}

const char* PdfAttachments::finish() {
    if (next() || empty() || offsets.size() != 2 * files.size())
        return "pdf.attachment";
    if (!links.empty()) {
        // A transparent normal appearance leaves the printed filename visible
        // instead of drawing a large paperclip over the clickable rectangle.
        offsets.push_back(position);
        if (auto err = write(std::format("{} 0 obj\n<</Type /XObject /Subtype /Form "
                                         "/BBox [0 0 1 1] /Resources <<>> /Length 3>>\n"
                                         "stream\nq Q\nendstream\nendobj\n",
                                         first + 2 * files.size())))
            return err;
    }
    // Append a new catalog retaining the original page tree, tags and viewer preferences.
    // The name tree keys are sorted by UTF-16BE byte order (§§3.6.3, 3.8.5, 3.10.3).
    const auto root = first + offsets.size();
    offsets.push_back(position);
    std::string body =
        std::format("{} 0 obj\n{}\n/Names <</EmbeddedFiles <</Names [\n", root, catalog);
    // Windows extraction treats names differing only in case as collisions.
    // PDF name tree order is case-sensitive and independent of attachment order.
    std::vector<size_t> order(files.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::sort(order.begin(), order.end(),
              [&](size_t a, size_t b) { return files[a].name < files[b].name; });
    for (auto i : order) {
        body += std::format("{} {} 0 R\n", filename(files[i].name, true), first + 2 * i + 1);
        if (body.size() >= 65536) {
            if (auto err = write(body))
                return err;
            body.clear();
        }
    }
    body += "]>>>>>>\nendobj\n";
    const auto xref = position + body.size();
    body += std::format("xref\n0 1\n0000000000 65535 f \n{} {}\n", first, offsets.size());
    for (auto offset : offsets)
        body += std::format("{:010} 00000 n \n", offset);
    body += std::format("trailer\n<</Size {}\n/Root {} 0 R\n{}/Prev {}>>\nstartxref\n{}\n%%EOF\n",
                        root + 1, root, info, previous, xref);
    return write(body);
}
} // namespace openmailstudio::gui::ws
