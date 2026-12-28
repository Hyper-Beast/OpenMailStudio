#pragma once
namespace openmailstudio::gui {
// Separate from the window procedure so both IME message orders can be tested deterministically.
struct SearchInputGate {
    bool composing = false, candidate_return = false;
    void start() { composing = true; }
    void end(bool return_down) {
        composing = false;
        candidate_return |= return_down;
    }
    bool enter(bool repeated) {
        if (composing)
            candidate_return = true;
        return !composing && !candidate_return && !repeated;
    }
    void release() { candidate_return = false; }
};
} // namespace openmailstudio::gui
