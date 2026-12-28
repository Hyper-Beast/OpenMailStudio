#include <filesystem>
#include <iostream>

#include "openmailstudio/util/file_writer.h"

#include "../src/cli/rebuild_pst.h"

using namespace openmailstudio;

// Inject a synthetic replacement at the read-back boundary, without exposing a
// fault switch in the shipping worker or opening its private file by name.
int wmain(int argc, wchar_t** argv) {
    if (argc != 3)
        return 2;
    auto session = msg::BrowseSession::recover(argv[1]);
    std::filesystem::path root = std::filesystem::path(argv[1]).parent_path();
    auto data = util::FileWriter::create_temporary((root / L"data.tmp").wstring());
    auto log = util::FileWriter::create_temporary((root / L"log.tmp").wstring());
    auto image = util::FileWriter::create_temporary((root / L"image.tmp").wstring());
    if (!session.ok() || !data.ok() || !log.ok() || !image.ok())
        return 3;
    auto d = data.take(), l = log.take(), i = image.take();
    auto result = cli::rebuild_pst(*session.value(), d, l, i, root.wstring(), {}, {},
                                   [&] { return util::FileReader::open(argv[2]); });
    std::cout << (result.ok() ? "ok" : result.error().field);
    return 0;
}
