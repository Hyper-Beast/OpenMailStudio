#pragma once
#include <optional>

#include "openmailstudio/util/directory_pin.h"

namespace openmailstudio::util {
inline bool same_directory(const std::wstring& selected, bool resolve_link,
                           const std::wstring& resolved, const FileIdentity& identity) {
    auto now = DirectoryPin::open(selected, resolve_link);
    return now.ok() && identity.same_file(now.value().identity()) && resolved == now.value().path();
}

// Keep an identity without holding a drive open while the user is choosing
// settings or the request is waiting for another job to complete.
struct DirectoryStamp {
    std::wstring selected, resolved;
    FileIdentity identity;
    bool resolve_link;
    static std::optional<DirectoryStamp> read(const std::wstring& path, bool resolve_link = false) {
        auto pin = DirectoryPin::open(path, resolve_link);
        if (!pin.ok())
            return {};
        return DirectoryStamp{path, pin.value().path(), pin.value().identity(), resolve_link};
    }
    bool current() const { return same_directory(selected, resolve_link, resolved, identity); }
};

inline bool same_output(const std::wstring& requested, const std::wstring& resolved,
                        const DirectoryPin& parent) {
    auto now = output_location(requested);
    return now.ok() && now.value().path == resolved &&
           parent.identity().same_file(now.value().parent.identity());
}

// Keep the selected name as well as the resolved pin. A directory handle
// prevents a rename but does not prevent a drive letter from being reassigned.
class OutputDirectory {
  public:
    bool open(const std::wstring& selected, bool resolve_link = false) {
        auto pin = DirectoryPin::open(selected, resolve_link);
        if (!pin.ok())
            return false;
        selected_ = selected;
        resolve_link_ = resolve_link;
        pin_ = pin.take();
        return true;
    }
    const std::wstring& selected() const { return selected_; }
    const std::wstring& path() const { return pin_.path(); }
    bool matches(const DirectoryPin& other) const {
        return pin_.identity().same_file(other.identity()) && pin_.path() == other.path();
    }
    std::string id() const {
        return std::to_string(pin_.identity().volume) + "/" + std::to_string(pin_.identity().file);
    }
    static bool current(const std::wstring& selected, const DirectoryPin& pin, bool resolve_link) {
        return same_directory(selected, resolve_link, pin.path(), pin.identity());
    }
    bool current() const { return current(selected_, pin_, resolve_link_); }

  private:
    DirectoryPin pin_;
    std::wstring selected_;
    bool resolve_link_ = false;
};
} // namespace openmailstudio::util
