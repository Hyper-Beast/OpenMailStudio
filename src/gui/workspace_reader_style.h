#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

namespace openmailstudio::gui {
inline void style_reader_copy(std::vector<uint8_t>& bytes) {
    // Preserve the document mode and html/head attributes. A trailing stylesheet would
    // become visible mail text in a document ending in an HTML plaintext element.
    std::string_view src(bytes.empty()?"":reinterpret_cast<const char*>(bytes.data()),bytes.size());
    size_t at=src.starts_with("\xef\xbb\xbf")?3:0;
    auto space=[](char c){return c==' ' || c=='\n' || c=='\r' || c=='\t' || c=='\f';};
    auto tag=[&](std::string_view name){
        if (at+name.size()>=src.size()) return false;
        for(size_t i=0;i<name.size();++i) {
            char c=src[at+i];
            if(c>='A' && c<='Z') c+=32;
            if(c!=name[i]) return false;
        }
        auto c=src[at+name.size()];return c=='>' || space(c);
    };
    for (;;) {
        while(at<src.size() && space(src[at])) ++at;
        if(src.substr(at,4)=="<!--") {
            auto end=src.find("-->",at+4);
            if(end==src.npos) break;
            at=end+3;continue;
        }
        bool head=tag("<head");
        if (!tag("<!doctype") && !tag("<html") && !head) break;
        size_t end=at+1; char quote=0;
        for(;end<src.size();++end) {
            char c=src[end];
            if(quote) {if(c==quote) quote=0;}
            else if(c=='\'' || c=='"') quote=c;
            else if(c=='>') break;
        }
        if(end==src.size()) break;
        at=end+1;
        if(head) break;
    }
    static constexpr std::string_view css=R"CSS(<style>
:root{color-scheme:only light!important;--reader-link:#0563c1;--reader-thumb:#b9bec4}
::highlight(openmailstudio-search){background-color:#fff15a;color:#181818}
@media(forced-colors:active){::highlight(openmailstudio-search){background-color:Highlight;color:HighlightText}}
@media(forced-colors:none){html,body,*{scrollbar-width:thin!important;scrollbar-color:var(--reader-thumb) transparent!important}
a[href],a[href] *{color:var(--reader-link)!important;text-decoration:underline!important}}
a[href]{overflow-wrap:anywhere;white-space:normal}
img{max-width:min(100%,max(1px,calc(100vw - 16px)))!important;object-fit:contain}
img[width],img[style^="width:" i],img[style*=";width:" i],img[style*="; width:" i]{height:auto!important}
</style>)CSS";
    bytes.insert(bytes.begin()+at,css.begin(),css.end());
}
}
