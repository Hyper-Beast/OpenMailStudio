#pragma once
#include <algorithm>
#include <cstring>
#include <memory>
#include <objbase.h>
#include <wrl.h>
#include "openmailstudio/util/value_spool.h"

namespace openmailstudio::msg {
class MappedStorage final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, ILockBytes> {
  public:
    MappedStorage(std::shared_ptr<const uint8_t> bytes, size_t size)
        : owner_(std::move(bytes)), bytes_(owner_.get()), size_(size) {}
    // Synchronous export owns the source vector until the storage is released.
    MappedStorage(util::SharedBytes source, const std::vector<uint8_t>& fallback)
        : source_(std::move(source)), bytes_(fallback.data()),
          size_(source_ ? source_->size() : fallback.size()) {}
    HRESULT STDMETHODCALLTYPE ReadAt(ULARGE_INTEGER off, void* dst, ULONG n, ULONG* got) override {
        auto count = off.QuadPart < size_ ? std::min<uint64_t>(n, size_ - off.QuadPart) : 0;
        if (got) *got = 0;
        if (count && !dst)
            return STG_E_INVALIDPOINTER;
        if (count && source_) {
            try {
                if (!source_->read_at(off.QuadPart, static_cast<uint8_t*>(dst), size_t(count)).ok())
                    return STG_E_READFAULT;
            } catch (...) {
                return STG_E_READFAULT;
            }
        } else if (count) {
            std::memcpy(dst, bytes_ + off.QuadPart, size_t(count));
        }
        if (got) *got = ULONG(count);
        return count == n ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG* st, DWORD) override {
        if (!st)
            return STG_E_INVALIDPOINTER;
        *st = {};
        st->type = STGTY_LOCKBYTES;
        st->cbSize.QuadPart = size_;
        st->grfMode = STGM_READ | STGM_SHARE_EXCLUSIVE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE WriteAt(ULARGE_INTEGER, const void*, ULONG, ULONG*) override {
        return STG_E_ACCESSDENIED;
    }
    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return STG_E_ACCESSDENIED; }
    HRESULT STDMETHODCALLTYPE Flush() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {
        return STG_E_INVALIDFUNCTION;
    }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {
        return STG_E_INVALIDFUNCTION;
    }

  private:
    std::shared_ptr<const uint8_t> owner_;
    util::SharedBytes source_;
    const uint8_t* bytes_;
    uint64_t size_;
};
} // namespace openmailstudio::msg
