#include "../../src/gui/search_input.h"
#include "test_support.h"
int main() {
    openmailstudio::gui::SearchInputGate gate;
    gate.start();
    TEST_CHECK(!gate.enter(false));
    gate.end(true); // keydown preceded IME completion
    TEST_CHECK(!gate.enter(false));
    gate.release();
    TEST_CHECK(gate.enter(false));
    gate.start();
    gate.end(true); // IME completion preceded the candidate keydown
    TEST_CHECK(!gate.enter(false));
    gate.release();
    TEST_CHECK(gate.enter(false));
    TEST_CHECK(!gate.enter(true)); // held Enter cannot submit repeatedly
    gate.start();
    gate.end(false); // candidate accepted with mouse
    TEST_CHECK(gate.enter(false));
    return openmailstudio::test::finish("viewer_ime_gate_test");
}
