#pragma once
#include "openmailstudio/msg/mail_search.h"
#include <unordered_map>

namespace openmailstudio::msg {
// Per immutable source session. Preserve the field and recipient role alongside
// each interned string. A partially read field can prove a hit, never a miss.
class SearchHeaderCache {
public:
    static constexpr unsigned general=1u<<5,roles=7u<<To,headers=31,all=headers|general;
    static unsigned bit(SearchField f) {return f<=Bcc?1u<<f:general;}
    struct Capture {
        std::vector<std::pair<SearchField,std::string>> fields;
        size_t bytes=0;
        bool usable=true,unknown_role=false;
        void add(SearchField role,std::string text) {
            if(!usable || text.empty()) return;
            bytes+=sizeof(fields[0])+text.capacity()+1;
            if(bytes>256*1024) {usable=false;fields.clear();return;}
            unknown_role|=role==SearchFieldCount;
            fields.emplace_back(role,std::move(text));
        }
    };
    template<class Hits> bool probe(uint32_t nid,Hits& hits) const {
        auto row=rows.find(nid);
        if(row==rows.end()) return false;
        for(uint32_t ref:row->second.refs) {
            const auto f=static_cast<SearchField>(ref&7);
            const auto& text=*values[ref>>3];
            hits.cached(f,text);
        }
        const auto mask=row->second.complete;
        bool settled=hits.general_match() || (mask&general);
        for(auto f:{Subject,From,To,Cc,Bcc}) settled &= hits.match(f) || (mask&bit(f));
        if(settled) return true;
        hits.general.clear();for(auto& terms:hits.terms) terms.clear();
        return false;
    }
    bool accepting() const {return !full;}
    // Replace unfinished groups only. Intern keys are immutable; no pointers
    // into a transient OST heap or recipient table survive the read.
    void remember(uint32_t nid,const Capture& c,unsigned scope,unsigned complete) {
        if(full || !c.usable || !scope) return;
        auto it=rows.find(nid);
        if(it==rows.end()) {
            if(!charge(128)) return;
            it=rows.try_emplace(nid).first;
        }
        auto& row=it->second;
        if(row.complete&general) return; // Keep every string behind a certified general miss.
        unsigned replace=scope & ~row.complete;
        if(!replace) return;
        std::vector<uint32_t> next;
        for(auto ref:row.refs) {
            if(!(replace&bit(static_cast<SearchField>(ref&7)))) next.push_back(ref);
        }
        for(const auto& [f,text]:c.fields) {
            if(!(replace&bit(f))) continue;
            auto value=intern.find(text);
            if(value==intern.end()) {
                if(!charge(160+text.size())) return;
                value=intern.emplace(text,static_cast<uint32_t>(values.size())).first;
                values.push_back(&value->first);
            }
            next.push_back((value->second<<3)|static_cast<uint32_t>(f));
        }
        if(next.capacity()>row.refs.capacity() && !charge((next.capacity()-row.refs.capacity())*4)) return;
        if(next.capacity()<row.refs.capacity()) charged-=(row.refs.capacity()-next.capacity())*4;
        row.refs=std::move(next);row.complete|=complete&replace;
    }
private:
    struct Row {std::vector<uint32_t> refs;unsigned complete=0;};
    bool charge(size_t n) {
        if(n>32u*1024*1024-charged) {full=true;return false;}
        charged+=n;return true;
    }
    size_t charged=0;bool full=false;
    std::unordered_map<std::string,uint32_t> intern;
    std::vector<const std::string*> values;
    std::unordered_map<uint32_t,Row> rows;
};
}
