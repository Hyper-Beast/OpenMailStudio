#define NOMINMAX
#include <filesystem>
#include <fstream>
#include <windows.h>

#include "openmailstudio/msg/browse.h"
#include "openmailstudio/writer/pc.h"

#include "../browse_fixture.h"
#include "test_support.h"

int main() {
    namespace w = openmailstudio::writer;
    namespace m = openmailstudio::msg;
    constexpr uint64_t mib = 1024 * 1024;
    static_assert(m::viewer_limits::sort_key_budget(512 * mib) == 64 * mib);
    static_assert(m::viewer_limits::sort_key_budget(768 * mib) == 96 * mib);
    static_assert(m::viewer_limits::sort_key_budget(1024 * mib) == 128 * mib);
    static_assert(m::viewer_limits::sort_key_budget(1536 * mib) == 128 * mib);
    // Windows collation weights vary by locale. Generate about 84 MiB of keys,
    // sharing two PCs to keep the file small and block reference counts below 65535.
    const std::wstring subject(1000, L'a');
    const int key_bytes =
        LCMapStringEx(LOCALE_NAME_USER_DEFAULT, LCMAP_SORTKEY | NORM_IGNORECASE, subject.data(),
                      static_cast<int>(subject.size()), nullptr, 0, nullptr, nullptr, 0);
    TEST_CHECK(key_bytes > 0);
    if (key_bytes <= 0)
        return 1;
    const auto count = static_cast<unsigned>(84 * mib / key_bytes);
    TEST_CHECK(count > 0 && count <= 2 * 65534);
    if (!count || count > 2 * 65534)
        return 1;
    auto scaffold = w::build_scaffold_plan({}, {}, 1028, 65537 + count, 32769);
    w::LocalNids local;
    auto pc = w::build_pc({{0x0037, 0x001e, std::vector<uint8_t>(1000, 'a')}}, local);
    TEST_CHECK(scaffold.ok() && pc.ok());
    if (!scaffold.ok() || !pc.ok())
        return 1;
    auto plan = std::move(scaffold.take().plan);
    const auto block = plan.blocks.size();
    plan.blocks.push_back({pc.value().heap.bytes()});
    plan.blocks.push_back({pc.value().heap.bytes()});
    for (unsigned i = 0; i < count; ++i)
        plan.nodes.push_back({browse_fixture::message(i), w::kNidIpmsubtree, {block + i % 2}, {}});
    auto image = w::write_store(plan);
    TEST_CHECK(image.ok());
    if (!image.ok())
        return 1;
    const auto path = std::filesystem::path(OPENMAILSTUDIO_FIXTURE_DIR) / "browse-sort-budget.pst";
    {
        const auto& bytes = image.value().bytes;
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        TEST_CHECK(out.good());
    }
    {
        auto open = m::BrowseSession::open(path.wstring());
        TEST_CHECK(open.ok());
        if (open.ok()) {
            m::ListView view;
            view.by = "subject";
            open.value()->worker_memory_budget(512 * mib);
            auto limited = open.value()->page(w::kNidIpmsubtree, 0, 1, false, {}, view);
            TEST_CHECK(!limited.ok() && limited.error().field == "browse.list_key_limit");
            auto dates = open.value()->page(w::kNidIpmsubtree, 0, 1);
            TEST_CHECK(dates.ok() && dates.value().total == count &&
                       dates.value().items.size() == 1);
            open.value()->worker_memory_budget(1024 * mib);
            auto text = open.value()->page(w::kNidIpmsubtree, 0, 1, false, {}, view);
            TEST_CHECK(text.ok() && text.value().total == count);
            open.value()->worker_memory_budget(512 * mib);
            auto after_shrink = open.value()->page(w::kNidIpmsubtree, 0, 1, false, {}, view);
            TEST_CHECK(!after_shrink.ok() && after_shrink.error().field == "browse.list_key_limit");
        }
    }
    std::filesystem::remove(path);
    return openmailstudio::test::finish("browse_sort_budget_test");
}
