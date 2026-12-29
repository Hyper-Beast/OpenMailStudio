#include "openmailstudio/msg/mail_search.h"

#include <algorithm>

#include "source_text.h"

namespace openmailstudio::msg {
namespace {
unsigned char fold_byte(unsigned char c) {return c>='A' && c<='Z' ? static_cast<unsigned char>(c+32) : c;}
bool whitespace(uint32_t c) {
    // Unicode White_Space property; no current-locale classification or word segmentation.
    return (c >= 9 && c <= 13) || c == 32 || c == 0x85 || c == 0xa0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f ||
           c == 0x205f || c == 0x3000;
}
} // namespace
std::string MailQuery::folded(std::string text) {
    for (auto& c : text)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return text;
}
util::Result<MailQuery> MailQuery::parse(const std::string& text) {
    auto error = [] { return util::make_error(util::ErrorKind::kBadField, "search.query", 0); };
    if (text.empty() || text.size() > kSearchQueryBytes || text.find('\0') != std::string::npos)
        return error();
    // The tokenizer walks the original UTF-8 bytes. A body decoder could
    // accept a UTF-16 BOM and validate a different character sequence.
    auto valid = decode_source_bytes(
        {reinterpret_cast<const uint8_t*>(text.data()), text.size()}, 65001);
    if (!valid.ok())
        return error();
    MailQuery query;
    std::string term;
    for (size_t i = 0; i <= text.size();) {
        size_t start = i;
        uint32_t c = 32;
        if (i < text.size()) {
            c = static_cast<unsigned char>(text[i++]);
            unsigned tail = c < 0x80 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
            c &= tail == 0 ? 0x7f : tail == 1 ? 0x1f : tail == 2 ? 0xf : 7;
            for (unsigned n = 0; n < tail; ++n)
                c = (c << 6) | (static_cast<unsigned char>(text[i++]) & 63);
        } else
            ++i;
        if (whitespace(c)) {
            if (!term.empty()) {
                if (query.terms_.size() == 16 || term.size() > 256)
                    return error();
                query.terms_.push_back(folded(std::move(term)));
                term.clear();
            }
        } else
            term.append(text, start, i - start);
    }
    if (query.terms_.empty())
        return error();
    for(const auto& t:query.terms_) {
        auto& pattern=query.patterns_.emplace_back();
        pattern.literal=t.find_first_of("abcdefghijklmnopqrstuvwxyz")==t.npos;
        pattern.shift.fill(static_cast<uint16_t>(t.size()));
        for(size_t i=0;i+1<t.size();++i)
            pattern.shift[static_cast<unsigned char>(t[i])]=static_cast<uint16_t>(t.size()-1-i);
    }
    return query;
}
std::optional<std::pair<size_t,size_t>> MailQuery::field(std::string_view text,std::vector<bool>& found) const {
    if(found.size()!=terms_.size()) found.assign(terms_.size(),false);
    std::optional<std::pair<size_t,size_t>> first;
    for(size_t i=0;i<terms_.size();++i) {
        if(found[i]) continue;
        const auto& t=terms_[i];const auto& p=patterns_[i];
        size_t pos=text.npos;
        if(p.literal) pos=text.find(t);
        else if(t.size()==1) pos=std::min(text.find(t[0]),text.find(static_cast<char>(t[0]-32)));
        else if(t.size()<=text.size()) {
            // Horspool on ASCII-folded bytes. The stored text and snippet offsets remain untouched.
            for(size_t j=0;j<=text.size()-t.size();) {
                auto last=fold_byte(text[j+t.size()-1]);
                if(last==static_cast<unsigned char>(t.back())) {
                    size_t k=0;
                    while(k+1<t.size() && fold_byte(text[j+k])==static_cast<unsigned char>(t[k])) ++k;
                    if(k+1==t.size()) {pos=j;break;}
                }
                j+=p.shift[last];
            }
        }
        if(pos!=text.npos) {found[i]=true;if(!first) first=std::make_pair(pos,t.size());}
    }
    return first;
}
std::optional<std::pair<size_t,size_t>> MailQuery::folded_field(std::string_view value, std::vector<bool>& found) const {
    if (found.size() != terms_.size())
        found.assign(terms_.size(), false);
    std::optional<std::pair<size_t,size_t>> first;
    for (size_t i = 0; i < terms_.size(); ++i) {
        if(found[i]) continue;
        auto pos=value.find(terms_[i]);
        if(pos==value.npos) continue;
        found[i]=true;
        if(!first) first=std::make_pair(pos,terms_[i].size());
    }
    return first;
}
bool MailQuery::matched(const std::vector<bool>& found) const {
    return found.size() == terms_.size() && !found.empty() &&
           std::all_of(found.begin(), found.end(), [](bool value) { return value; });
}
} // namespace openmailstudio::msg
