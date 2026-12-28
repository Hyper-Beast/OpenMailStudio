// Measure the production pipes/host without opening a GUI or starting WebView2.
// Arguments: worker, local snapshot, message NID, render chunk size. No mail content is logged.
#include "../../src/gui/browse_host.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <set>
#include <stdexcept>

namespace gui=openmailstudio::gui;
using Clock=std::chrono::steady_clock;
int wmain(int argc,wchar_t** argv) {
    if(argc!=5) return 1;
    auto hwnd=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
    if(!hwnd) return 1;
    try {
        gui::BrowseHost host;
        host.start(hwnd,std::filesystem::absolute(argv[1]).wstring());
        auto receive=[&] {
            for(;;) {
                auto state=host.snapshot();
                if(!state.failure.empty()) throw std::runtime_error(state.failure);
                if(!state.replies.empty()) {
                    auto reply=std::move(state.replies.front());
                    if(reply.string_at("status")!="ok") throw std::runtime_error(reply.at("data")->string_at("code"));
                    return reply;
                }
                if(MsgWaitForMultipleObjects(0,nullptr,FALSE,125000,QS_ALLINPUT)==WAIT_TIMEOUT)
                    throw std::runtime_error("probe timeout");
                MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
            }
        };
        receive();
        gui::browse::Request req; req.op="open";
        auto path=std::filesystem::absolute(argv[2]).u8string();req.path.assign(path.begin(),path.end());
        auto call=[&] {if(!host.send(req)) throw std::runtime_error("send");return receive();};
        auto opened=call();req.generation=*opened.uint_at("generation");req.snapshot=opened.string_at("snapshot");
        req.path.clear();req.op="render";req.nid=std::stoull(argv[3]);req.mark_links=true;
        const auto start=Clock::now();
        auto rendered=call();auto& doc=*rendered.at("data");req.token=*doc.uint_at("token");req.nid=0;
        req.op="render_resource";req.count=std::stoull(argv[4]);
        size_t calls=0,bytes=0;
        auto transfer=[&](std::string url,bool html){
            req.url=std::move(url);req.offset=0;std::string text;
            for(;;) {
                auto reply=call();auto& data=*reply.at("data");auto hex=data.string_at("hex");
                if(html) {
                    auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
                    for(size_t i=0;i<hex.size();i+=2) text+=static_cast<char>(16*digit(hex[i])+digit(hex[i+1]));
                }
                ++calls;bytes+=hex.size()/2;req.offset+=hex.size()/2;
                if(!gui::browse::bool_at(data,"more")) return text;
            }
        };
        auto html=transfer(doc.string_at("url"),true);
        const auto prefix="https://mail.invalid/"+std::to_string(req.token)+"/image/";
        std::set<std::string> urls;
        for(size_t i=0;(i=html.find(prefix,i))!=html.npos;) {
            auto begin=i;i+=prefix.size();
            while(i<html.size() && html[i]>='0' && html[i]<='9') ++i;
            urls.insert(html.substr(begin,i-begin));
        }
        for(const auto& url:urls) transfer(url,false);
        auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count();
        std::printf("images=%zu bytes=%zu resource_requests=%zu render_and_transfer_ms=%lld\n",
                    urls.size(),bytes,calls,static_cast<long long>(ms));
    } catch(const std::exception& e) {std::fprintf(stderr,"probe: %s\n",e.what());return 1;}
    DestroyWindow(hwnd);return 0;
}
