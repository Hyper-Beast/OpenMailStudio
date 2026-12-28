#include "../../src/gui/localization.h"
#include "test_support.h"

using namespace openmailstudio::gui;
int main() {
    for (const auto& catalog : kCatalogs) {
        Strings strings({from_utf8(std::string(catalog.locale))});
        const auto text = strings.format(Text::search_counts, L"file{1}{0}.eml", L"7");
        TEST_CHECK(text.find(L"file{1}{0}.eml") != text.npos);
        TEST_CHECK(text.find(L"7") != text.npos);
        const auto title = strings.format(Text::viewer_title, L"product{1}");
        TEST_CHECK(title.find(L"product{1}") != title.npos);
    }
    return openmailstudio::test::finish("gui_localization_test");
}
