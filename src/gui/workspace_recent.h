#pragma once
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace openmailstudio::gui::ws {
// Per-user history survives the disposable WebView profile. No mail data is stored.
class RecentFiles {
    using Path = std::filesystem::path;
    using Paths = std::vector<Path>;
    static constexpr size_t limit = 10, maxBytes = limit * (32768 * 4 + 1);
    uint64_t next = 0;
    std::map<uint64_t,Path> issued;
    static Path location() {
        std::wstring base(32768,L'\0');
        const auto n=GetEnvironmentVariableW(L"LOCALAPPDATA",base.data(),static_cast<DWORD>(base.size()));
        if (!n || n>=base.size()) return {};
        base.resize(n);
        return Path(base).is_absolute()?Path(base)/L"OpenMailStudio"/L"recent-files.txt":Path{};
    }
    static bool valid(const Path& p) {
        const auto& s=p.native();
        const auto ext=p.extension().wstring();
        return p.is_absolute() && s.size()<32768 && s.find_first_of(L"\r\n")==s.npos &&
               s.find(L'\0')==s.npos && (!_wcsicmp(ext.c_str(),L".ost") || !_wcsicmp(ext.c_str(),L".pst") ||
               !_wcsicmp(ext.c_str(),L".eml") || !_wcsicmp(ext.c_str(),L".msg"));
    }
    static bool same(const Path& a,const Path& b) {
        return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
    }
    static Paths read(const Path& file) {
        Paths paths;
        // Allow an atomic replacement by another process even while reading.
        HANDLE in=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                              nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (in==INVALID_HANDLE_VALUE) return paths;
        struct Reader { HANDLE h; ~Reader() { CloseHandle(h); } } reader{in};
        LARGE_INTEGER size{};
        if(!GetFileSizeEx(in,&size) || size.QuadPart<=0 || size.QuadPart>maxBytes)return paths;
        std::string bytes(static_cast<size_t>(size.QuadPart),'\0');
        DWORD n=0;
        bool ok=ReadFile(in,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr) && n==bytes.size();
        if (!ok || bytes.back()!='\n') return paths;
        for(size_t at=0; at<bytes.size() && paths.size()<limit;) {
            auto end=bytes.find('\n',at);
            auto* data=reinterpret_cast<const char8_t*>(bytes.data()+at);
            Path p{std::u8string_view(data,end-at)};
            if(valid(p) && std::none_of(paths.begin(),paths.end(),[&](const Path& old){return same(old,p);}))
                paths.push_back(std::move(p));
            at=end+1;
        }
        return paths;
    }
    enum class Action {record,remove,clear};
    static bool change(Action action,const Path& source={}) try {
        const auto file=location();
        if(file.empty() || (action!=Action::clear && !valid(source)))return false;
        // Serialise read/modify/write across concurrently running copies of the app.
        struct Lock {HANDLE h;bool held=false;~Lock(){if(held)ReleaseMutex(h);if(h)CloseHandle(h);}};
        Lock lock{CreateMutexW(nullptr,FALSE,L"Local\\OpenMailStudio.RecentFiles.v1")};
        if(!lock.h)return false;
        const auto wait=WaitForSingleObject(lock.h,500);
        if(!(lock.held=wait==WAIT_OBJECT_0 || wait==WAIT_ABANDONED))return false;
        if(action==Action::clear) {
            if(DeleteFileW(file.c_str()))return true;
            auto error=GetLastError();return error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND;
        }
        auto paths=read(file);
        std::erase_if(paths,[&](const Path& p){return same(p,source);});
        if(action==Action::record)paths.insert(paths.begin(),source);
        if(paths.size()>limit)paths.resize(limit);
        std::filesystem::create_directories(file.parent_path());
        auto tmp=file;tmp+=L".tmp";
        std::ofstream out(tmp,std::ios::binary|std::ios::trunc);
        for(const auto& p:paths) {
            auto s=p.u8string();out.write(reinterpret_cast<const char*>(s.data()),s.size()).put('\n');
        }
        out.close();
        if(out && MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
        DeleteFileW(tmp.c_str());return false;
    } catch(const std::exception&) {return false;}
  public:
    struct Entry {uint64_t id;Path path;};
    std::vector<Entry> list() {
        std::vector<Entry> entries;
        std::map<uint64_t,Path> active;
        try {
            for(const auto& p:read(location())) {
                auto it=std::find_if(issued.begin(),issued.end(),[&](const auto& kv){return same(kv.second,p);});
                auto id=it==issued.end()?++next:it->first;
                active.emplace(id,p);entries.push_back({id,p});
            }
        } catch(const std::exception&) {return {};}
        issued.swap(active);
        return entries;
    }
    Path resolve(uint64_t id) {
        if(list().empty())return {};
        auto it=issued.find(id);return it==issued.end()?Path{}:it->second;
    }
    bool record(const Path& p) {return change(Action::record,p.lexically_normal());}
    bool remove(const Path& p) {return change(Action::remove,p);}
    bool clear() {return change(Action::clear);}
};
}
