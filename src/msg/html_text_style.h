#pragma once
#include <algorithm>
#include <initializer_list>
#include <set>
#include <string>
#include <string_view>

namespace openmailstudio::msg::html_style {
using sv=std::string_view;
inline sv trim(sv s) {
    constexpr auto ws=" \t\n\r\f";
    auto a=s.find_first_not_of(ws);
    return a==s.npos?sv{}:s.substr(a,s.find_last_not_of(ws)-a+1);
}
inline bool one_of(sv s,std::initializer_list<sv> options) {
    return std::find(options.begin(),options.end(),s)!=options.end();
}
inline bool positive_size(sv s) {
    if(one_of(s,{"inherit","initial","unset","xx-small","x-small","small","medium","large","x-large","xx-large","larger","smaller"})) return true;
    size_t i=0;bool positive=false,dot=false;
    for(;i<s.size();++i) {
        if(s[i]=='.' && !dot) {dot=true;continue;}
        if(s[i]<'0' || s[i]>'9') break;
        positive|=s[i]!='0';
    }
    return positive && one_of(s.substr(i),{"px","pt","pc","in","cm","mm","em","rem","ex","%"});
}
// Only properties that preserve logical body text. No generated content, text
// transforms, layout mode, visibility, Office hide rules or custom properties.
// A value outside the subset keeps the existing "incomplete" result.
inline bool formatting(sv key,sv v) {
    if(v.empty() || v.find_first_of("{}@\\!&<>")!=v.npos || v.find("/*")!=v.npos) return false;
    if (v.find_first_of("()")!=v.npos) {
        if(!v.starts_with("rgb(") || !v.ends_with(")") ||
           v.substr(4,v.size()-5).find_first_not_of("0123456789.,% \t")!=v.npos) return false;
        return key=="color" || key=="background-color" || key=="border-color";
    }
    if(key=="font-size") return positive_size(v);
    if(key=="line-height") return v=="normal" || positive_size(v);
    if(key=="color") return v!="transparent" && (!v.starts_with("#") || v.size()==4 || v.size()==7);
    if(one_of(key,{"font-family","font-weight","font-style","text-decoration","text-decoration-line",
          "text-decoration-color","text-align","vertical-align","background-color","border-collapse",
          "border-spacing","border","border-top","border-right","border-bottom","border-left",
          "border-width","border-color","border-style","padding","padding-top","padding-right",
          "padding-bottom","padding-left","margin","margin-top","margin-right","margin-bottom",
          "margin-left"})) return true;
    return false;
}
// CSS opacity applies to the whole composited subtree. Unlike visibility it
// cannot be reversed by a child. A later cascade/animation may still override it.
inline bool zero_opacity(sv v) {
    if(v.ends_with('%')) v.remove_suffix(1);
    bool digit=false,dot=false;
    for(char c:v) {
        if(c=='0') digit=true;
        else if(c=='.' && !dot) dot=true;
        else return false;
    }
    return digit;
}
inline bool zero_length(sv v) {
    for(sv unit:{"px","pt","em","rem"}) if(v.ends_with(unit) && zero_opacity(v.substr(0,v.size()-unit.size()))) return true;
    return zero_opacity(v);
}
struct Inline {bool text_only=true,hidden=false,transparent=false,visibility_hidden=false;};
// Input is lower-cased and HTML character references have been decoded. Only
// an actual declaration may hide an element, never a substring inside a value.
inline Inline inspect(sv style) {
    Inline out;
    if(style.find_first_of("\\{}")!=sv::npos || style.find("/*")!=sv::npos) return {false,false};
    char quote=0;int parens=0;size_t begin=0;
    bool display_none=false,visibility_hidden=false,display_important=false,visibility_important=false;
    bool zero=false,opacity_important=false,composite_known=true;
    bool zero_font=false,font_important=false,zero_line=false,line_important=false;
    for(size_t i=0;i<=style.size();++i) {
        char c=i<style.size()?style[i]:';';
        if(quote) {if(c==quote) quote=0;continue;}
        if(c=='\'' || c=='"') {quote=c;continue;}
        if(c=='(') {++parens;continue;}
        if(c==')') {if(!parens) return {false,false};--parens;continue;}
        if(c!=';' || parens) continue;
        sv decl=trim(style.substr(begin,i-begin));begin=i+1;
        if(decl.empty()) continue;
        auto colon=decl.find(':');
        if(colon==sv::npos) {out.text_only=false;continue;}
        auto key=trim(decl.substr(0,colon)),v=trim(decl.substr(colon+1));
        bool important=v.ends_with("!important");
        if(important) v=trim(v.substr(0,v.size()-10));
        if(key=="display" && (important || !display_important)) {
            display_none=v=="none";display_important=important;
        }
        if(key=="visibility" && (important || !visibility_important)) {
            visibility_hidden=v=="hidden";visibility_important=important;
        }
        if(key=="opacity" && (important || !opacity_important)) {
            zero=zero_opacity(v);opacity_important=important;
        }
        if(key=="font-size" && (important || !font_important)) {
            zero_font=zero_length(v);font_important=important;
        }
        if(key=="line-height" && (important || !line_important)) {
            zero_line=zero_length(v);line_important=important;
        }
        if(!one_of(key,{"opacity","color","font-size","line-height","height","min-height","max-height",
                       "width","min-width","max-width","font-family","font-weight","overflow","padding","margin"}))
            composite_known=false;
        if(key=="all") {display_none=false;visibility_hidden=false;}
        if(!formatting(key,v)) out.text_only=false;
    }
    if(quote || parens) return {false,false};
    out.hidden=display_none;
    out.visibility_hidden=visibility_hidden;
    out.transparent=zero && zero_font && zero_line && composite_known;
    return out;
}
// A bounded visibility hint, not a CSS cascade. Formatting-only rules need no
// label. For potentially meaningful rules, limit the warning to simple selectors
// and their descendants. Complex rules and external sheets remain conservative.
struct SheetHints {
    bool global=false;
    std::set<std::string,std::less<>> tags,classes,ids;
    static bool simple(sv s) {
        return !s.empty() && s.size()<=128 && s.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyz0123456789_-")==s.npos;
    }
    void selector(sv s) {
        s=trim(s);
        if(s.empty() || tags.size()+classes.size()+ids.size()>=256) {global=true;return;}
        auto& set=s[0]=='.'?classes:s[0]=='#'?ids:tags;
        if(s.front()=='.' || s.front()=='#') s.remove_prefix(1);
        if(!simple(s)) global=true;else set.emplace(s);
    }
    void sheet(sv css) {
        while(!css.empty() && !global) {
            css=trim(css);
            if(css.empty()) break;
            if(css.starts_with("/*")) {
                auto end=css.find("*/",2);if(end==css.npos){global=true;break;}
                css.remove_prefix(end+2);continue;
            }
            if(css.starts_with("<!--")) {css.remove_prefix(4);continue;}
            if(css.starts_with("-->")) {css.remove_prefix(3);continue;}
            auto open=css.find('{'),close=css.find('}');
            if(open==css.npos || close==css.npos || close<open || css.starts_with('@'))
                {global=true;break;}
            auto declarations=css.substr(open+1,close-open-1);
            if(!inspect(declarations).text_only) {
                auto selectors=css.substr(0,open);
                while(!global) {
                    auto comma=selectors.find(',');
                    selector(selectors.substr(0,comma));
                    if(comma==selectors.npos) break;
                    selectors.remove_prefix(comma+1);
                }
            }
            css.remove_prefix(close+1);
        }
    }
};
// A positive proof for a small subset only. Arbitrary CSS, generated content,
// imports, escapes, comments, shorthands, complex selectors or values stay partial.
inline bool paint_only_sheet(sv css) {
    if(css.size()>65536) return false;
    while(!(css=trim(css)).empty()) {
        auto open=css.find('{'),close=css.find('}');
        if(open==css.npos || close==css.npos || open>=close) return false;
        auto selectors=css.substr(0,open);
        for(;;) {
            auto comma=selectors.find(',');
            auto s=trim(selectors.substr(0,comma));
            if(s.starts_with('.') || s.starts_with('#')) s.remove_prefix(1);
            if(!SheetHints::simple(s)) return false;
            if(comma==sv::npos) break;
            selectors.remove_prefix(comma+1);
        }
        auto rules=css.substr(open+1,close-open-1);
        while(!(rules=trim(rules)).empty()) {
            auto semi=rules.find(';');
            auto rule=trim(rules.substr(0,semi));
            if(!rule.empty()) {
                auto colon=rule.find(':');
                if(colon==sv::npos) return false;
                auto key=trim(rule.substr(0,colon)),value=trim(rule.substr(colon+1));
                if(key=="color" || key=="background-color") {
                    if((value.size()!=4 && value.size()!=7) || value[0]!='#' ||
                        value.substr(1).find_first_not_of("0123456789abcdef")!=sv::npos) return false;
                } else if(key=="font-weight") {
                    if(!one_of(value,{"normal","bold","100","200","300","400","500","600","700","800","900"})) return false;
                } else if(key=="font-style") {
                    if(!one_of(value,{"normal","italic","oblique"})) return false;
                } else return false;
            }
            if(semi==sv::npos) break;
            rules.remove_prefix(semi+1);
        }
        css.remove_prefix(close+1);
    }
    return true;
}
}
