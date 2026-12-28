// Build an entirely fictional mailbox from the store_media.py assets. Not shipped.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

#include "openmailstudio/writer/content.h"

namespace fs = std::filesystem;
namespace w = openmailstudio::writer;
using Bytes = std::vector<uint8_t>;

static Bytes data(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        throw std::runtime_error("Missing media input");
    return {std::istreambuf_iterator<char>(stream), {}};
}
static Bytes number(uint64_t n, unsigned size) {
    Bytes out;
    for (unsigned i = 0; i < size; ++i)
        out.push_back(static_cast<uint8_t>(n >> (8 * i)));
    return out;
}
static Bytes text(std::wstring_view s) {
    const auto* bytes = reinterpret_cast<const uint8_t*>(s.data());
    return {bytes, bytes + s.size() * sizeof(wchar_t)};
}

int wmain(int argc, wchar_t** argv) {
    // Directory, new destination, localized folder / recipient / message subjects.
    if (argc < 7 || fs::exists(argv[2]))
        return 1;
    const fs::path source(argv[1]);
    w::StoreRequest store;
    store.named_properties.push_back({u"AtlasEdition"});
    w::ContentFolder folder;
    folder.parent_nid = w::kNidIpmsubtree;
    const std::wstring folder_name(argv[3]);
    folder.name.assign(folder_name.begin(), folder_name.end());
    folder.properties = {{0x3613, 0x001F, text(L"IPF.Note")}};
    const wchar_t* names[] = {L"Mira Vale", L"Noa Lin", L"Sol Marin", L"Alex Vega"};
    for (int i = 5; i < argc; ++i) {
        const bool rich = i == 5;
        w::ContentMessage m;
        const auto stamp = number(134190828000000000ull - 864000000000ull * (i - 5), 8);
        const auto plain = rich ? data(source / "body.utf16")
                                : (i == 6 ? data(source / "map.utf16") : text(argv[i]));
        m.properties = {
            {0x001A, 0x001F, text(L"IPM.Note")},
            {0x0037, 0x001F, text(argv[i])},
            {0x0039, 0x0040, stamp},
            {0x0C1A, 0x001F, text(names[(i - 5) % 4])},
            {0x0C1E, 0x001F, text(L"SMTP")},
            {0x0C1F, 0x001F,
             text((std::wstring(L"studio") + std::to_wstring(i - 4) + L"@atlas.example"))},
            {0x0E04, 0x001F, text(argv[4])},
            {0x0E06, 0x0040, stamp},
            {0x0E07, 0x0003, number(rich ? 0x11 : 1, 4)},
            {0x0E08, 0x0003, number(plain.size(), 4)},
            {0x0E17, 0x0003, number(0, 4)},
            {0x0E1B, 0x000B, number(1, 2)},
            {0x1000, 0x001F, plain},
            {0x3007, 0x0040, stamp},
            {0x3008, 0x0040, stamp},
            {0x300B, 0x0102, number(i, 8)}};
        m.recipients.columns = {
            {0x3001001f}, {0x3002001f}, {0x3003001f}, {0x39fe001f}, {0x0c150003}};
        const auto address = text(L"team@atlas.example");
        m.recipients.rows.push_back({0,
                                     {{0x3001001f, text(argv[4])},
                                      {0x3002001f, text(L"SMTP")},
                                      {0x3003001f, address},
                                      {0x39fe001f, address},
                                      {0x0c150003, number(1, 4)}}});
        if (rich) {
            m.properties.push_back({0x1013, 0x0102, data(source / "body.html")});
            m.properties.push_back({0x3FDE, 0x0003, number(65001, 4)});
            for (auto name : {L"Panorama.png", L"Atlas.csv"}) {
                w::ContentAttachment a;
                a.has_payload = true;
                a.payload = data(source / name);
                const bool image = std::wstring_view(name) == L"Panorama.png";
                a.properties = {{0x3705, 0x0003, number(1, 4)},
                                {0x3707, 0x001F, text(name)},
                                {0x0E20, 0x0003, number(a.payload.size(), 4)},
                                {0x370E, 0x001F, text(image ? L"image/png" : L"text/csv")}};
                if (image)
                    a.properties.push_back({0x3712, 0x001F, text(L"panorama@atlas.example")});
                m.attachment_objects.push_back(std::move(a));
                m.attachments.rows.push_back({});
            }
        }
        if (!rich) {
            const auto directory = source / "attachments" / std::to_wstring(i - 6);
            std::vector<fs::path> paths;
            for (const auto& entry : fs::directory_iterator(directory))
                paths.push_back(entry.path());
            std::sort(paths.begin(), paths.end());
            for (const auto& path : paths) {
                w::ContentAttachment a;
                a.has_payload = true;
                a.payload = data(path);
                a.properties = {{0x3705, 0x0003, number(1, 4)},
                                {0x3707, 0x001F, text(path.filename().wstring())},
                                {0x0E20, 0x0003, number(a.payload.size(), 4)}};
                m.attachment_objects.push_back(std::move(a));
                m.attachments.rows.push_back({});
            }
        }
        folder.messages.push_back(std::move(m));
    }
    store.folders.push_back(std::move(folder));
    auto built = w::build_store(store);
    if (!built.ok()) {
        std::cerr << openmailstudio::util::format_error(built.error());
        return 2;
    }
    const auto& bytes = built.value().image.bytes;
    std::ofstream output(fs::path(argv[2]), std::ios::binary);
    output.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    output.close();
    return output ? 0 : 3;
}
