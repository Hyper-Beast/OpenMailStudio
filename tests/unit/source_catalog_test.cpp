#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>

#include "openmailstudio/ltp/layout.h"
#include "openmailstudio/ltp/ltp_read.h"
#include "openmailstudio/writer/content.h"

#include "../../src/gui/source_catalog.h"

using namespace openmailstudio;
namespace fs = std::filesystem;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::cerr << __LINE__ << " " << #x << "\n";                                            \
            return 1;                                                                              \
        }                                                                                          \
    } while (false)
int main() {
    auto root = fs::temp_directory_path() / ("catalog-" + std::to_string(std::random_device{}()));
    CHECK(fs::create_directory(root));
    gui::WorkspaceBudget pool;
    gui::ResourceLease demand{512ull << 20, 1, 1, 0};
    pool.configure(demand, false);
    gui::browse::SourceCatalog catalog(pool);
    std::vector<gui::browse::SourceRef> refs;
    for (auto letter : {'A', 'B'}) {
        auto path = root / std::string(1, letter) / "same.pst";
        CHECK(fs::create_directory(path.parent_path()));
        writer::StoreRequest request;
        request.named_properties.push_back({u"Example"});
        auto& folder = request.folders.emplace_back();
        folder.name = u"Example";
        folder.parent_nid = writer::kNidIpmsubtree;
        auto& mail = folder.messages.emplace_back();
        mail.properties.push_back({0x1000, 0x001f, {static_cast<uint8_t>(letter), 0}});
        auto built = writer::build_store(request);
        CHECK(built.ok());
        auto& bytes = built.value().image.bytes;
        std::ofstream(path, std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        auto opened = catalog.open(path);
        CHECK(opened.ok());
        refs.push_back(opened.take());
    }
    CHECK(refs[0].id != refs[1].id && refs[0].snapshot != refs[1].snapshot);
    uint64_t peaks = 0;
    std::vector<uint64_t> ids;
    auto visit = [&](const auto& ref, const auto& file) -> util::Status {
        peaks = std::max(peaks, pool.usage().heavy);
        if (catalog.suspend() || catalog.close(ref.id) || pool.acquire(999, 2, demand))
            throw 1;
        auto r = ltp::read_ltp(file, {});
        if (!r.ok() || !r.value().clean)
            throw 2;
        for (auto& node : r.value().nodes.entries())
            if (ltp::nid_type(node.nid) == ltp::kNidTypeNormalMessage)
                ids.push_back(node.nid);
        return {};
    };
    for (auto& ref : refs) {
        CHECK(catalog.visit(ref.id, demand, visit).ok());
        CHECK(!pool.usage().memory);
    }
    CHECK(ids.size() == 2 && ids[0] == ids[1] && peaks == 1);
    auto a = root / "A/same.pst", b = root / "B/same.pst";
    CHECK(fs::file_size(a) == fs::file_size(b));
    fs::copy_file(b, a, fs::copy_options::overwrite_existing);
    CHECK(!catalog.visit(refs[0].id, demand, visit).ok());
    CHECK(catalog.visit(refs[1].id, demand, visit).ok());
    CHECK(!pool.usage().heavy && catalog.close(refs[0].id) && catalog.close(refs[1].id));
    fs::remove(a);
    fs::remove(b);
    fs::remove(root / "A");
    fs::remove(root / "B");
    fs::remove(root);
    std::cout << "same NID " << ids.front() << " peak " << peaks << " leases " << pool.usage().heavy
              << "\n";
}
