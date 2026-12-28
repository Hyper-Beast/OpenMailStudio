#pragma once
#include "browse_fixture.h"

// Synthetic Unicode PST-profile store for the common browse/search path.
// No real mailbox fields are read or copied. Accuracy oracles live in check_search_scale.py.
inline bool write_scale_fixture(const std::wstring& path,unsigned count) {
    namespace w=openmailstudio::writer;
    namespace u=openmailstudio::util;
    if(!count || count>100000) return false;
    w::StoreRequest store;
    auto text=browse_fixture::text;
    auto digits=[](unsigned i){auto s=std::to_string(i);return std::u16string(s.begin(),s.end());};
    for(unsigned i=0;i<count;++i) {
        if(i%512==0) {
            auto& f=store.folders.emplace_back();
            const unsigned batch=i/512;
            f.parent_nid=batch?static_cast<uint32_t>(browse_fixture::ltp::make_nid(1028+(batch-1)/8,2)):w::kNidIpmsubtree;
            f.name=u"Batch "+digits(batch);
        }
        auto& m=store.folders.back().messages.emplace_back();
        auto suffix=digits(i);
        m.properties={{0x001a,0x001f,text(u"IPM.Note")},
            {0x0037,0x001f,text((i%211==0?u"SubjectProbe ":u"Subject ")+suffix)},
            {0x0c1a,0x001f,text((i%223==0?u"SenderProbe ":u"Sender ")+digits(i%701))}};
        auto body=(i%239==0?u"BodyProbe ":u"Message ")+suffix;
        if(i%40==0) body.insert(0,6000,u'文');
        if(i%3==0) m.properties.push_back({0x1000,0x001f,text(body)});
        else if(i%3==1) m.properties.push_back({0x1013,0x001f,text(u"<p>"+body+u"</p>")});
        else {
            std::string rtf=R"({\rtf1\ansi\deff0{\fonttbl{\f0\fcharset0 Latin;}}\f0 )";
            for(auto c:body) {if(c<128) rtf+=static_cast<char>(c);else rtf+="\\u25991?";}
            rtf+="}";
            m.properties.push_back({0x1009,0x0102,browse_fixture::compressed_rtf(rtf)});
        }
        m.recipients.columns={{0x3001001f},{0x39fe001f},{0x0c150003}};
        for(uint8_t role=1;role<=3;++role) {
            auto email=(role==2 || (role==1 && i%307==0)?u"RecipientProbe":u"user")+digits(i%8191)+u"@example.invalid";
            m.recipients.rows.push_back({role,{{0x3001001f,text(u"同名同事")},
                {0x39fe001f,text(email)},{0x0c150003,{role,0,0,0}}}});
        }
    }
    auto built=w::build_store(store);
    if(!built.ok()) {std::fprintf(stderr,"%s\n",u::format_error(built.error()).c_str());return false;}
    auto file=u::FileWriter::create_new(path);
    if(!file.ok()) return false;
    auto& bytes=built.value().image.bytes;
    auto output=file.take();
    return u::write_all(output,0,{bytes.data(),bytes.size()}).ok() && output.flush().ok();
}
