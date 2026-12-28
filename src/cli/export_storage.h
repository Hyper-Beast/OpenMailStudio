#pragma once
#include <atomic>
#include <mutex>
#include <objbase.h>
#include <wrl.h>

#include "openmailstudio/msg/message_export.h"

namespace openmailstudio::cli {
// Give the Windows compound-file writer random access to the very same pinned,
// delete-on-close handle as EML. No path reopen or second attachment-sized buffer.
class ExportStorageBytes final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, ILockBytes> {
  public:
    ExportStorageBytes(HANDLE file, msg::ExportCancel cancel,
                       uint64_t maximum = 2ull * msg::kExportContentBytes)
        : limit(maximum), file_(file), cancel_(std::move(cancel)) {}
    // Compound storage can retry or ignore a failed resize or final flush. Never
    // publish a stream that encountered an output error, even after a good Commit.
    DWORD write_error() const { return error_.load(); }
    HRESULT STDMETHODCALLTYPE ReadAt(ULARGE_INTEGER pos, void* out, ULONG count,
                                     ULONG* read) override {
        std::lock_guard lock(mutex_);
        DWORD n = 0;
        HRESULT hr = seek(pos.QuadPart);
        if (SUCCEEDED(hr) && !ReadFile(file_, out, count, &n, nullptr))
            hr = HRESULT_FROM_WIN32(GetLastError());
        if (read)
            *read = n;
        return FAILED(hr) ? hr : n == count ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE WriteAt(ULARGE_INTEGER pos, const void* data, ULONG count,
                                      ULONG* written) override {
        std::lock_guard lock(mutex_);
        DWORD n = 0;
        HRESULT hr = pos.QuadPart > limit || count > limit - pos.QuadPart ? STG_E_MEDIUMFULL
                                                                          : seek(pos.QuadPart);
        if (SUCCEEDED(hr)) {
            if (!WriteFile(file_, data, count, &n, nullptr))
                hr = failed_write(GetLastError());
            else if (n != count)
                hr = failed_write(ERROR_WRITE_FAULT);
        }
        if (written)
            *written = n;
        return hr;
    }
    HRESULT STDMETHODCALLTYPE Flush() override {
        return FlushFileBuffers(file_) ? S_OK : failed_write(GetLastError());
    }
    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER size) override {
        std::lock_guard lock(mutex_);
        HRESULT hr = seek(size.QuadPart);
        if (FAILED(hr))
            return hr;
        return SetEndOfFile(file_) ? S_OK : failed_write(GetLastError());
    }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG* out, DWORD) override {
        if (!out)
            return STG_E_INVALIDPOINTER;
        *out = {};
        LARGE_INTEGER size;
        if (!GetFileSizeEx(file_, &size))
            return HRESULT_FROM_WIN32(GetLastError());
        out->type = STGTY_LOCKBYTES;
        out->grfMode = STGM_READWRITE | STGM_SHARE_EXCLUSIVE;
        out->cbSize.QuadPart = size.QuadPart;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {
        return STG_E_INVALIDFUNCTION;
    }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {
        return STG_E_INVALIDFUNCTION;
    }

  private:
    std::atomic<DWORD> error_{ERROR_SUCCESS};
    HRESULT failed_write(DWORD error) {
        if (!error)
            error = ERROR_WRITE_FAULT;
        DWORD expected = ERROR_SUCCESS;
        error_.compare_exchange_strong(expected, error);
        return HRESULT_FROM_WIN32(error);
    }
    const uint64_t limit;
    HRESULT seek(uint64_t pos) {
        if (cancel_ && cancel_())
            return E_ABORT;
        if (pos > limit)
            return STG_E_MEDIUMFULL;
        LARGE_INTEGER at;
        at.QuadPart = pos;
        return SetFilePointerEx(file_, at, nullptr, FILE_BEGIN)
                   ? S_OK
                   : HRESULT_FROM_WIN32(GetLastError());
    }
    HANDLE file_;
    msg::ExportCancel cancel_;
    std::mutex mutex_;
};
} // namespace openmailstudio::cli
