#pragma once
#include <array>
#include <functional>
#include <wrl/client.h>

#include "openmailstudio/util/output_directory.h"

#include "pdf_attachments.h"
#include "preview_image_budget.h"
#include "workspace_attachment.h"
#include "workspace_shell_files.h"

namespace openmailstudio::gui::ws {
inline constexpr UINT pdf_dialog = WM_APP + 48, pdf_copy_step = WM_APP + 49;
inline constexpr wchar_t pdfSettings[] = L"Software\\OpenMailStudio";
inline constexpr wchar_t pdfAcknowledged[] = L"PdfAttachmentsAcknowledged";
inline bool showPdfNotice(HKEY settings) {
    DWORD acknowledged = 0, size = sizeof(acknowledged);
    return RegGetValueW(settings, pdfSettings, pdfAcknowledged, RRF_RT_REG_DWORD, nullptr,
                        &acknowledged, &size) != ERROR_SUCCESS || acknowledged != 1;
}
inline bool acknowledgePdfNotice(HKEY settings) {
    const DWORD yes = 1;
    return RegSetKeyValueW(settings, pdfSettings, pdfAcknowledged, REG_DWORD, &yes,
                           sizeof(yes)) == ERROR_SUCCESS;
}
inline std::filesystem::path pdfLeaf(const std::wstring& subject) {
    auto p=std::filesystem::path(mail_file_suggestion(subject));
    return p.replace_extension(L".pdf");
}
// A grant owns only the destination chosen in a native dialog. The shell never gets its path.
struct PdfJob {
    uint64_t id=0,count=0,visited=0,itemRequest=0,renderRequest=0,token=0,printing=0,bytes=0;
    uint32_t nid=0;
    uint64_t chunkRequest=0;
    uint64_t attachmentRequest = 0;
    PdfAttachments attachments;
    std::vector<uint8_t> imageBytes;
    std::array<BYTE,64*1024> copyBuffer;
    bool separate=false,chosen=false;
    bool showNotice = true;
    std::wstring suggested,filename,subject,requested;
    util::DirectoryPin directory;
    Microsoft::WRL::ComPtr<IStream> stream;
    util::PendingOutput output;
    std::array<BYTE, 5> signature{};
    ~PdfJob(){discard();}
    void discard(){
        attachments = {};
        attachmentRequest = 0;
        output.close();
        stream.Reset();bytes=0;
    }
    std::string pick(HWND owner, const std::function<BOOL(OPENFILENAMEW*)>& chooseFile) {
        if(separate) {
            std::wstring folder;
            std::string status=choose_attachment_folder(owner,folder);
            if(status!="ok")return status;
            auto pinned=util::DirectoryPin::open(folder,true);
            if(!pinned.ok())return "error";
            directory=pinned.take();
            requested=std::move(folder);
        } else {
            std::vector<wchar_t> pathStorage(32768);
            auto* path=pathStorage.data();
            auto leaf=pdfLeaf(suggested).wstring();
            std::copy(leaf.begin(),leaf.end(),path);
            OPENFILENAMEW f{sizeof(f)};f.hwndOwner=owner;f.lpstrFile=path;f.nMaxFile=32768;
            f.lpstrFilter=L"PDF (*.pdf)\0*.pdf\0\0";f.lpstrDefExt=L"pdf";
            f.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_NOTESTFILECREATE|OFN_EXPLORER;
            if(!chooseFile(&f))return CommDlgExtendedError()?"error":"dismissed";
            if(_wcsicmp(std::filesystem::path(path).extension().c_str(),L".pdf")) return "pdf.extension";
            auto target=util::output_location(path);
            if(!target.ok())return "error";
            auto loc=target.take();
            if(!util::require_absent(loc.path).ok())return "output.exists";
            directory=std::move(loc.parent);filename=std::move(loc.path);
            requested=path;
        }
        chosen=true;return "ok";
    }
    static const char* ioError(DWORD code, const char* fallback = "pdf.write") {
        return code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL
                   ? "output.disk_full" : fallback;
    }
    bool current() const {
        return separate ? util::OutputDirectory::current(requested, directory, true)
                        : util::same_output(requested, filename, directory);
    }
    const char* beginCopy(IStream* src) {
        if(!src)return "pdf.print";
        if (!current()) return "export.destination_changed";
        if(separate)filename=(std::filesystem::path(directory.path())/
            (pdfLeaf(subject).stem().wstring()+L" - "+std::to_wstring(nid)+L".pdf")).wstring();
        if(!util::require_absent(filename).ok())return "output.exists";
        if(!output.open(directory.path()))return ioError(GetLastError());
        stream=src;return nullptr;
    }
    // One bounded chunk per window message; an aborted or failed copy disappears on close.
    const char* step() {
        auto& buffer=copyBuffer;ULONG n=0;
        auto hr=stream->Read(buffer.data(),static_cast<ULONG>(buffer.size()),&n);
        if(FAILED(hr))return "pdf.read";
        if(n) {
            if(bytes < signature.size()) {
                auto take = std::min<size_t>(signature.size() - bytes, n);
                std::copy_n(buffer.data(), take, signature.data() + bytes);
                if(bytes + take == signature.size() && memcmp(signature.data(),"%PDF-",5))
                    return "pdf.invalid";
            }
            if (!attachments.empty())
                attachments.observe({reinterpret_cast<const char*>(buffer.data()), n});
            DWORD written=0;
            if(!WriteFile(output.h,buffer.data(),n,&written,nullptr))return ioError(GetLastError());
            if(written!=n)return "pdf.write";
            bytes+=n;return nullptr;
        }
        if(bytes < signature.size())return "pdf.invalid";
        stream.Reset();
        if (!current()) return "export.destination_changed";
        if (auto error = attachments.begin(output.h, bytes)) return error;
        return attachments.empty() ? publish() : nullptr;
    }
    const char* publish() {
        if(!FlushFileBuffers(output.h))return ioError(GetLastError());
        if (!current()) return "export.destination_changed";
        auto error=output.publish_to(filename);
        if(error==ERROR_ALREADY_EXISTS || error==ERROR_FILE_EXISTS)return "output.exists";
        if(error)return ioError(error,"pdf.publish");
        return "ok";
    }
};
}
