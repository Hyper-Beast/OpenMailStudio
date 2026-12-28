#pragma once
#include <algorithm>
#include <bitset>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace openmailstudio::cli {
// All input comes from the UTF-8 validated source and JSON readers. Use one
// whole scalar as the transition key, including for supplementary characters.
class CenterPattern {
    static std::string_view scalar(std::string_view& text) {
        size_t n = 1;
        while (n < text.size() && (text[n] & 0xc0) == 0x80)
            ++n;
        auto token = text.substr(0, n);
        text.remove_prefix(n);
        return token;
    }
    static uint32_t key(std::string_view token) {
        uint32_t result = 0;
        for (unsigned char b : token)
            result = (result << 8) | b;
        return result;
    }
    struct Term {
        // State i means the first i pattern characters have matched.
        // Consecutive stars collapse so a single epsilon step always suffices.
        using States = std::bitset<257>;
        States star, any, digit, repeat, letter, repeat_letter;
        std::map<uint32_t, States> literals;
        std::string plain;
        size_t length = 0, bytes = 0;
        bool negative = false, glob = false, dotted = false;
        bool add(std::string_view token, bool quoted, bool plus) {
            bytes += token.size() + size_t(plus);
            if (bytes > 256)
                return false;
            if (!quoted && token == "*") {
                if (length && star[length - 1])
                    return true;
                star.set(length);
                glob = true;
            } else if (!quoted && token == "?") {
                any.set(length);
                glob = true;
            } else if (!quoted && token == "@" && plus) {
                letter.set(length);
                repeat_letter.set(length + 1);
                glob = true;
            } else if (!quoted && token == "#") {
                digit.set(length);
                if (plus)
                    repeat.set(length + 1);
                glob = true;
            } else {
                dotted |= token == ".";
                literals[key(token)].set(length);
                plain += token;
            }
            ++length;
            return true;
        }
        bool test(std::string_view name, std::string_view stem) const {
            if (!glob)
                return name.find(plain) != name.npos;
            auto input = dotted ? name : stem;
            States states;
            states.set(0);
            if (star[0])
                states.set(1);
            while (!input.empty()) {
                auto ch = scalar(input);
                auto consume = any;
                if (auto it = literals.find(key(ch)); it != literals.end())
                    consume |= it->second;
                auto stay = star;
                if (ch.size() == 1 && ch[0] >= '0' && ch[0] <= '9') {
                    consume |= digit;
                    stay |= repeat;
                } else if (ch.size() == 1 &&
                           ((ch[0] >= 'a' && ch[0] <= 'z') || (ch[0] >= 'A' && ch[0] <= 'Z'))) {
                    consume |= letter;
                    stay |= repeat_letter;
                }
                states = ((states & consume) << 1) | (states & stay);
                states |= (states & star) << 1;
                if (states.none())
                    return false;
            }
            return states[length];
        }
    };
    std::vector<std::vector<Term>> alternatives;
    bool separators_only = false;

  public:
    bool compile(std::string_view input) {
        alternatives.clear();
        separators_only = false;
        std::vector<Term> group;
        Term term;
        size_t terms = 0;
        bool quoted = false, started = false;
        auto finish = [&]() {
            if (term.length) {
                group.push_back(std::move(term));
                ++terms;
            }
            term = {};
            started = false;
        };
        auto split = [&]() {
            finish();
            if (!group.empty()) {
                alternatives.push_back(std::move(group));
                group.clear();
            }
        };
        while (!input.empty()) {
            auto ch = scalar(input);
            if (ch == "\"" || ch == "“" || ch == "”") {
                quoted = !quoted;
                started = true;
                separators_only = true;
                continue;
            }
            if (!quoted) {
                if (ch == "；" || ch == ";" || ch == "|" || ch == "｜") {
                    split();
                    separators_only = true;
                    continue;
                }
                if (ch == " " || ch == "　" || ch == "\t" || ch == "\r" || ch == "\n") {
                    finish();
                    continue;
                }
                if (!started && (ch == "-" || ch == "!") && !input.empty() &&
                    input.find_first_of(" \t\r\n;|") != 0 && !input.starts_with("；") &&
                    !input.starts_with("｜") && !input.starts_with("　")) {
                    term.negative = true;
                    started = true;
                    continue;
                }
                if (ch == "＊")
                    ch = "*";
                if (ch == "？")
                    ch = "?";
                if (ch == "＃")
                    ch = "#";
            }
            started = true;
            // Keep a bare @ literal so address fragments remain searchable.
            const bool plus = !quoted && (ch == "#" || ch == "@" || ch == "＠") &&
                              (input.starts_with('+') || input.starts_with("＋"));
            if (plus && ch == "＠")
                ch = "@";
            if (plus)
                scalar(input);
            if (!term.add(ch, quoted, plus) || terms >= 16)
                return false;
        }
        split();
        return !quoted && terms <= 16;
    }
    bool empty() const { return alternatives.empty() && !separators_only; }
    bool matches(std::string_view name) const {
        if (alternatives.empty())
            return !separators_only;
        auto dot = name.rfind('.');
        auto stem = dot == 0 ? name : name.substr(0, dot);
        return std::any_of(alternatives.begin(), alternatives.end(), [&](const auto& group) {
            return std::all_of(group.begin(), group.end(), [&](const Term& term) {
                return term.test(name, stem) != term.negative;
            });
        });
    }
};
} // namespace openmailstudio::cli
