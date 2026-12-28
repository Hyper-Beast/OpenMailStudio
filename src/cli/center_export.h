#pragma once
#include <bcrypt.h>
#include <optional>
#include <windows.h>

#include "openmailstudio/msg/msg_candidate.h"
#include "openmailstudio/util/csv_field.h"
#include "openmailstudio/util/file_suggestion.h"
#include "openmailstudio/util/output_directory.h"
#include "openmailstudio/util/pending_output.h"
#include "openmailstudio/util/sha256.h"

#include "../gui/browse_protocol.h"
#include "center_filter.h"
#include "center_index.h"
#include "export_storage.h"

namespace openmailstudio::cli {
namespace center_io {
using Path = std::filesystem::path;
inline std::wstring wide(const std::string& s) {
    return Path(std::u8string(s.begin(), s.end())).wstring();
}
using util::csv_field;
inline std::string date(uint64_t value) {
    FILETIME ft{DWORD(value), DWORD(value >> 32)};
    SYSTEMTIME utc{}, local{};
    if (!value || !FileTimeToSystemTime(&ft, &utc) ||
        !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
        return "unknown";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u", local.wYear, local.wMonth, local.wDay);
    return buf;
}
inline std::wstring leaf(const msg::CenterEntry& e, std::string pattern) {
    if (pattern == "{subject}_{name}") {
        auto name = leaf(e, "{name}");
        if (e.subject.empty() || name.size() >= 179)
            return name;
        // Keep the entire safe attachment name. Only shorten the optional prefix.
        auto prefix = wide(e.subject);
        prefix.resize(std::min(prefix.size(), 179 - name.size()));
        if (!prefix.empty() && prefix.back() >= 0xd800 && prefix.back() <= 0xdbff)
            prefix.pop_back();
        for (auto& ch : prefix)
            if (ch == L'/' || ch == L'\\')
                ch = L'_';
        while (!prefix.empty() && (prefix.back() == L' ' || prefix.back() == L'.'))
            prefix.pop_back();
        if (prefix.empty())
            return name;
        auto safe = util::file_suggestion(prefix + L"_" + name);
        // A reserved device name before a dot may require an extra safety prefix.
        return safe.size() <= 180 ? safe : name;
    }
    if (pattern.empty())
        pattern = "{name}";
    std::string out;
    for (size_t i = 0; i < pattern.size();) {
        auto rest = std::string_view(pattern).substr(i);
        if (rest.starts_with("{date}")) {
            out += date(e.date);
            i += 6;
        } else if (rest.starts_with("{sender}")) {
            out += e.address.empty() ? "unknown" : e.address;
            i += 8;
        } else if (rest.starts_with("{name}")) {
            out += e.file.name;
            i += 6;
        } else
            out += pattern[i++];
    }
    auto s = wide(out);
    for (auto& ch : s)
        if (ch == L'/' || ch == L'\\')
            ch = L'_';
    return util::file_suggestion(s);
}
struct Temp : util::PendingOutput {
    bool write(const void* p, size_t n) {
        DWORD done = 0;
        return WriteFile(h, p, DWORD(n), &done, nullptr) && done == n;
    }
    bool publish(const Path& parent, const Path& leaf, uint64_t time = 0) {
        FILETIME ft{DWORD(time), DWORD(time >> 32)};
        if ((time && !SetFileTime(h, nullptr, nullptr, &ft)) || !FlushFileBuffers(h))
            return false;
        for (unsigned i = 0; i < 100000; ++i) {
            auto name = i ? leaf.stem().wstring() + L" (" + std::to_wstring(i) + L")" +
                                leaf.extension().wstring()
                          : leaf.wstring();
            auto path = (parent / name).wstring();
            auto code = publish_to(path);
            if (code != ERROR_ALREADY_EXISTS && code != ERROR_FILE_EXISTS)
                return code == ERROR_SUCCESS;
        }
        return false;
    }
};
class EmbeddedFile final : public util::ByteSource {
  public:
    Temp file;
    uint64_t length = 0;
    uint64_t size() const override { return length; }
    util::Status read_at(uint64_t offset, uint8_t* data, size_t n) const override {
        LARGE_INTEGER pos{};
        pos.QuadPart = offset;
        DWORD got = 0;
        if (offset > length || n > length - offset ||
            !SetFilePointerEx(file.h, pos, nullptr, FILE_BEGIN) ||
            !ReadFile(file.h, data, DWORD(n), &got, nullptr) || got != n)
            return util::make_error(util::ErrorKind::kIo, "center.read", offset);
        return {};
    }
};
inline util::Result<util::SharedBytes>
content(msg::BrowseSession& session, const msg::CenterEntry& e, msg::BrowseCancel cancel) {
    if (e.file.method != 5)
        return session.center_content(e, cancel);
    std::error_code error;
    auto dir = std::filesystem::temp_directory_path(error);
    auto io = []() { return util::make_error(util::ErrorKind::kIo, "center.msg_storage", 0); };
    if (error)
        return io();
    util::ValueSpool spool(dir.wstring());
    auto child = session.center_embedded(e, spool, cancel);
    if (!child.ok())
        return child.error();
    auto output = std::make_shared<EmbeddedFile>();
    if (!output->file.open(dir))
        return io();
    auto init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE)
        return io();
    struct Apartment {
        HRESULT hr;
        ~Apartment() {
            if (SUCCEEDED(hr))
                CoUninitialize();
        }
    } apartment{init};
    auto backing = Microsoft::WRL::Make<ExportStorageBytes>(output->file.h, cancel,
                                                            msg::kBrowseAttachmentBytes);
    Microsoft::WRL::ComPtr<IStorage> root;
    if (!backing ||
        FAILED(StgCreateDocfileOnILockBytes(
            backing.Get(), STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &root)))
        return io();
    std::vector<std::string> omissions, representations;
    auto written =
        msg::write_msg_candidate(child.value(), root.Get(), false, omissions, &representations);
    root.Reset();
    if (auto writeError = backing->write_error())
        return util::make_error(util::ErrorKind::kIo, "export.storage", 0, writeError);
    if (!written.ok())
        return written.error();
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(output->file.h, &length) || length.QuadPart <= 0 ||
        uint64_t(length.QuadPart) > msg::kBrowseAttachmentBytes)
        return io();
    output->length = length.QuadPart;
    auto stable = session.check_source();
    if (!stable.ok())
        return stable.error();
    return util::SharedBytes(output);
}
inline std::optional<bool> equal(const util::SharedBytes& a, const util::SharedBytes& b,
                  msg::BrowseCancel cancel) {
    if (a->size() != b->size())
        return false;
    std::vector<uint8_t> x(65536), y(65536);
    for (uint64_t off = 0; off < a->size(); off += x.size()) {
        auto n = std::min<uint64_t>(x.size(), a->size() - off);
        if (cancel() || !a->read_at(off, x.data(), n).ok() || !b->read_at(off, y.data(), n).ok())
            return std::nullopt;
        if (!std::equal(x.begin(), x.begin() + n, y.begin()))
            return false;
    }
    return true;
}
} // namespace center_io

class CenterBatch {
    using Path = center_io::Path;
    uint64_t id = 0;
    size_t cursor = 0, remaining = 0, saved = 0, duplicates = 0, unsupported = 0,
           read_errors = 0, write_errors = 0, checked = 0, fallback = 0;
    bool finished = false, hash = false, keep_time = false, capacity = false, csv_saved = false;
    std::string mode, group, naming;
    util::OutputDirectory root;
    std::unique_ptr<center_io::Temp> csv;
    std::map<uint64_t, size_t> sizes;
    std::map<util::Sha256Digest, uint32_t> seen;
    bool unknown = false;
    bool write(const msg::CenterEntry& e, const std::string& folder, const util::SharedBytes& bytes,
               msg::BrowseSession& session, msg::BrowseCancel cancel) {
        if (!root.current())
            return false;
        Path parent = root.path();
        util::DirectoryPin child;
        auto date = center_io::date(e.date);
        auto label = (group == "year" || group == "month") && date == "unknown" ? date
                     : group == "year"                                          ? date.substr(0, 4)
                     : group == "month"                                         ? date.substr(0, 7)
                     : group == "sender"                                        ? e.address
                     : group == "folder"                                        ? folder
                                                                                : "";
        if (!group.empty()) {
            auto segment = center_io::wide(label.empty() ? "unknown" : label);
            for (auto& ch : segment)
                if (ch == L'/' || ch == L'\\') ch = L'_';
            segment = util::file_suggestion(std::move(segment));
            auto sub = parent / segment;
            if (!CreateDirectoryW(sub.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
                return false;
            auto pin = util::DirectoryPin::open(sub.wstring());
            if (!pin.ok())
                return false;
            child = pin.take();
            parent = child.path();
        }
        ULARGE_INTEGER free{};
        if (!GetDiskFreeSpaceExW((parent / L"").c_str(), &free, nullptr, nullptr) ||
            free.QuadPart < bytes->size())
            return false;
        center_io::Temp tmp;
        if (!tmp.open(parent))
            return false;
        std::vector<uint8_t> block(65536);
        for (uint64_t off = 0; off < bytes->size(); off += block.size()) {
            auto len = std::min<uint64_t>(block.size(), bytes->size() - off);
            if (cancel() || !bytes->read_at(off, block.data(), len).ok() ||
                !tmp.write(block.data(), len))
                return false;
        }
        LARGE_INTEGER length{};
        if (!GetFileSizeEx(tmp.h, &length) || uint64_t(length.QuadPart) != bytes->size() ||
            cancel() || !session.check_source().ok() || !root.current())
            return false;
        if ((keep_time || group == "year" || group == "month" ||
             naming.find("{date}") != std::string::npos) &&
            !e.date)
            ++fallback;
        return tmp.publish(parent, center_io::leaf(e, naming), keep_time ? e.date : 0);
    }

  public:
    std::vector<uint32_t> duplicate_of;
    enum Outcome : uint8_t { unprocessed, written, duplicate, notSupported, readError, writeError, unique };
    std::vector<Outcome> outcomes;
    bool active() const { return id && !finished; }
    void close() {
        finished = true;
        // CSV rows only become durable together when the final rename succeeds.
        if (csv && !csv_saved) {
            remaining += checked;
            checked = 0;
        }
        csv.reset();
        root = {};
        sizes.clear();
        seen.clear();
    }
    bool begin(uint64_t token, const gui::Json& q, const CenterIndex& entries,
               const std::vector<bool>& selection) {
        mode = q.string_at("mode");
        if (mode != "csv" && mode != "duplicates" && mode != "extract")
            return false;
        group = q.string_at("group");
        naming = q.string_at("naming");
        if (mode != "extract") {
            group.clear();
            naming.clear();
        }
        if (!group.empty() && group != "year" && group != "month" && group != "sender" &&
            group != "folder")
            return false;
        if (naming.size() > 256 || (!naming.empty() && naming.find("{name}") == naming.npos))
            return false;
        keep_time = gui::browse::bool_at(q, "time");
        hash = mode == "duplicates" || (mode == "extract" && gui::browse::bool_at(q, "dedup"));
        if (mode != "duplicates") {
            auto path = center_io::wide(q.string_at("directory"));
            if (path.empty() || path.find(L'\0') != path.npos)
                return false;
            if (!root.open(path, true))
                return false;
        }
        if (mode == "csv") {
            csv = std::make_unique<center_io::Temp>();
            std::string header = "\xef\xbb\xbfName,Type,Bytes,Sender,Date,Folder,Access,"
                                 "Result,DuplicateOf\r\n";
            if (!csv->open(root.path()) || !csv->write(header.data(), header.size()))
                return false;
        }
        for (size_t i = 0; i < selection.size(); ++i)
            if (selection[i]) {
                ++remaining;
                if (hash) {
                    auto e = entries[i];
                    if (e.supported()) {
                        if (sizes.size() >= 65536 || e.file.method == 5)
                            unknown = true;
                        else if (e.file.size_known)
                            ++sizes[e.file.size];
                        else
                            unknown = true;
                    }
                }
            }
        if (!remaining)
            return false;
        if (mode != "csv") {
            duplicate_of.assign(entries.size(), 0);
            outcomes.assign(entries.size(), unprocessed);
        }
        id = token;
        return true;
    }
    bool step(const gui::Json& q, const CenterIndex& entries, const std::vector<bool>& selection,
              const std::map<uint32_t, std::string>& folders, msg::BrowseSession& session,
              msg::BrowseCancel cancel) {
        if (!active() || q.uint_at("batch") != id)
            return false;
        if (q.string_at("action") == "stop") {
            close();
            return true;
        }
        for (unsigned n = 0; n < (mode == "csv" ? 64u : 1u) && remaining && !finished; ++n) {
            while (cursor < selection.size() && !selection[cursor])
                ++cursor;
            if (cursor >= selection.size() || cancel()) {
                close();
                break;
            }
            auto i = cursor++;
            auto e = entries[i];
            auto& f = e.file;
            auto& folder = folders.at(e.folder);
            --remaining;
            auto interrupted = [&] {
                if (!cancel()) return false;
                ++remaining;
                close();
                return true;
            };
            if (mode == "csv") {
                using center_io::csv_field;
                static const char* const results[] = {"unprocessed", "saved", "duplicate",
                                                      "unsupported", "read_error", "write_error", "unique"};
                auto line =
                    csv_field(f.name) + "," + csv_field(CenterFilter::extension(f.name)) + "," +
                    (f.size_known ? std::to_string(f.size) : "") + "," + csv_field(e.address) +
                    "," + center_io::date(e.date) + "," + csv_field(folder) + "," +
                    (e.supported() ? "supported" : "unsupported") +
                    "," + results[i < outcomes.size() ? outcomes[i] : 0] + "," +
                    (i < duplicate_of.size() && duplicate_of[i] ? std::to_string(duplicate_of[i])
                                                                : "") +
                    "\r\n";
                if (interrupted()) break;
                if ((!n && !root.current()) || !csv->write(line.data(), line.size()) ||
                    (!remaining && (!session.check_source().ok() || cancel() || !root.current() ||
                                    !csv->publish(root.path(), L"Attachments.csv")))) {
                    if (interrupted()) break;
                    ++write_errors;
                    close();
                } else {
                    ++checked;
                    csv_saved = !remaining;
                }
                continue;
            }
            if (!e.supported()) {
                ++unsupported;
                outcomes[i] = notSupported;
                continue;
            }
            bool candidate = hash && (unknown || sizes[f.size] > 1);
            if (!candidate && mode == "duplicates") {
                ++checked;
                outcomes[i] = unique;
                continue;
            }
            auto source = center_io::content(session, e, cancel);
            if (interrupted()) break;
            if (!source.ok()) {
                ++read_errors;
                outcomes[i] = readError;
                continue;
            }
            auto bytes = source.take();
            if (candidate) {
                util::Sha256 digest;
                std::vector<uint8_t> block(65536);
                bool valid = true;
                for (uint64_t off = 0; off < bytes->size(); off += block.size()) {
                    auto len = std::min<uint64_t>(block.size(), bytes->size() - off);
                    if (cancel() || !bytes->read_at(off, block.data(), len).ok() ||
                        !digest.update(util::ByteView(block.data(), len)).ok()) {
                        valid = false;
                        break;
                    }
                }
                if (interrupted()) break;
                if (!valid) {
                    ++read_errors;
                    outcomes[i] = readError;
                    continue;
                }
                if (seen.size() >= 131072 && !seen.contains(digest.digest())) {
                    ++remaining;
                    capacity = true;
                    close();
                    break;
                }
                auto [it, inserted] = seen.emplace(digest.digest(), uint32_t(i + 1));
                if (!inserted) {
                    auto first = center_io::content(session, entries[it->second - 1], cancel);
                    const auto same = first.ok() ? center_io::equal(first.value(), bytes, cancel)
                                                 : std::nullopt;
                    if (interrupted()) break;
                    if (!same) {
                        ++read_errors;
                        outcomes[i] = readError;
                        continue;
                    }
                    if (*same) {
                        duplicate_of[i] = it->second;
                        ++duplicates;
                        outcomes[i] = duplicate;
                        continue;
                    }
                }
            }
            if (mode == "duplicates") {
                ++checked;
                outcomes[i] = unique;
                continue;
            }
            if (!write(e, folder, bytes, session, cancel)) {
                if (interrupted()) break;
                ++write_errors;
                outcomes[i] = writeError;
                close();
            } else {
                ++saved;
                outcomes[i] = written;
            }
        }
        if (!remaining)
            close();
        return true;
    }
    void report(gui::Json& data) const {
        using namespace gui::browse;
        auto& d = data.object;
        d["batch"] = number(id);
        d["finished"] = boolean(finished);
        d["capacity"] = boolean(capacity);
        d["csvSaved"] = boolean(csv_saved);
        d["remaining"] = number(remaining);
        d["saved"] = number(saved);
        d["duplicates"] = number(duplicates);
        d["unsupported"] = number(unsupported);
        d["readErrors"] = number(read_errors);
        d["writeErrors"] = number(write_errors);
        d["checked"] = number(checked);
        d["fallback"] = number(fallback);
    }
};
} // namespace openmailstudio::cli
