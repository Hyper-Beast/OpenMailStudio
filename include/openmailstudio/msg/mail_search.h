#pragma once
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "openmailstudio/util/status.h"

namespace openmailstudio::msg {
inline constexpr size_t kSearchQueryBytes = 1024;
inline constexpr size_t kSearchFieldBytes = 64 * 1024;
enum SearchField : size_t { Subject, From, To, Cc, Bcc, AttachmentName, Body, SearchFieldCount };
struct SearchRange {
    // Inclusive lower, exclusive upper. Dates use UTC milliseconds since 1601; size uses bytes.
    std::optional<uint64_t> after, before;
    bool active() const { return after || before; }
    bool accepts(std::optional<uint64_t> n) const {
        return !active() || (n && (!after || *n>=*after) && (!before || *n<*before));
    }
};
struct SearchCriteria {
    std::array<std::string,SearchFieldCount> fields{};
    std::optional<bool> read, attachment, flagged;
    std::optional<unsigned> importance, sensitivity;
    SearchRange date, sent, modified, expires, size;
    // Selective conversion only. Match all subject terms in one of the two fields.
    bool subject_or_body = false;
    bool definite_only = false;
    bool metadata() const {
        return read || attachment || flagged || importance || sensitivity || date.active() ||
               sent.active() || modified.active() || expires.active() || size.active();
    }
    bool empty() const {
        for (const auto& f:fields) if (!f.empty()) return false;
        return !metadata();
    }
};
// Literal Unicode substrings, Unicode whitespace separates AND terms. Only ASCII letters fold.
// Each term must occur within one field; different terms may occur in different fields.
class MailQuery {
  public:
    static util::Result<MailQuery> parse(const std::string& text);
    std::optional<std::pair<size_t,size_t>> field(std::string_view text, std::vector<bool>& found) const;
    static std::string folded(std::string text);
    // First newly satisfied term, in UTF-8 bytes of the original (ASCII folding preserves offsets).
    std::optional<std::pair<size_t,size_t>> folded_field(std::string_view text, std::vector<bool>& found) const;
    bool matched(const std::vector<bool>& found) const;
    size_t size() const { return terms_.size(); }

  private:
    std::vector<std::string> terms_;
    struct Pattern {std::array<uint16_t,256> shift;bool literal;};
    std::vector<Pattern> patterns_;
};
struct MailSearchProgress {
    uint64_t token = 0, total = 0, scanned = 0, matches = 0, incomplete = 0;
    bool finished = false;
};
} // namespace openmailstudio::msg
