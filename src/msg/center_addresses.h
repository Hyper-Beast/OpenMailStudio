#pragma once
#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "eml_address_resolution.h"

namespace openmailstudio::msg {
// Private to one BrowseSession. The scratch index holds only a number, never a
// legacy Exchange directory path. Slot zero always means "unknown".
class CenterAddresses {
    struct Slot {
        uint32_t number;
        bool conflict = false;
    };
    std::map<std::string, Slot> slots;
    std::shared_ptr<std::vector<std::string>> addresses;
    size_t bytes = 0;
    bool complete = false;

    static std::string identity(const std::string& value) {
        if (value.empty() || value.front() != '/' || value.size() > 1024)
            return {};
        auto key = eml_address::lower(value);
        return key.starts_with("/o=") && key.find("/cn=") != key.npos ? key : std::string{};
    }

    Slot* find(const std::string& value) {
        auto key = identity(value);
        if (key.empty())
            return nullptr;
        auto it = slots.find(key);
        if (it != slots.end())
            return &it->second;
        if (complete || slots.size() >= 8192 || bytes + key.size() > 2 * 1024 * 1024)
            return nullptr;
        if (!addresses)
            addresses = std::make_shared<std::vector<std::string>>(1);
        bytes += key.size();
        auto number = static_cast<uint32_t>(addresses->size());
        addresses->emplace_back();
        return &slots.emplace(std::move(key), Slot{number}).first->second;
    }

  public:
    // MS-OXPROPS: paired EmailAddress and SmtpAddress fields for Sender,
    // SentRepresenting, ReceivedBy and ReceivedRepresenting, respectively.
    static constexpr std::array<uint16_t, 8> tags{0x0c1f, 0x5d01, 0x0065, 0x5d02,
                                                  0x0076, 0x5d07, 0x0078, 0x5d08};
    using Fields = std::array<std::string, tags.size()>;

    static bool mailbox(const std::string& s) {
        const auto at = s.find('@');
        return s.size() <= 1536 && at != std::string::npos && at > 0 && at + 1 < s.size() &&
               s.front() != '/' && s.find('@', at + 1) == s.npos &&
               std::none_of(s.begin(), s.end(), [](unsigned char c) {
                   return c <= 32 || c == 127 || c == '<' || c == '>';
               });
    }
    void observe(Fields& fields) {
        if (complete)
            return;
        for (size_t i = 0; i < fields.size(); i += 2) {
            auto& smtp = fields[i + 1];
            if (!mailbox(smtp) || smtp.size() > 320)
                continue;
            auto slot = find(fields[i]);
            if (!slot || slot->conflict)
                continue;
            auto& known = addresses->at(slot->number);
            if (known.empty())
                known = std::move(smtp);
            else if (eml_address::lower(known) != eml_address::lower(smtp)) {
                slot->conflict = true;
                known.clear();
            }
        }
    }
    uint32_t reference(const std::string& value) {
        auto slot = find(value);
        return slot ? slot->number : 0;
    }
    std::string lookup(const std::string& value) const {
        if (!complete || !addresses)
            return {};
        auto it = slots.find(identity(value));
        return it == slots.end() ? std::string{} : addresses->at(it->second.number);
    }
    std::shared_ptr<const std::vector<std::string>> finish() {
        complete = true;
        return addresses;
    }
};
} // namespace openmailstudio::msg
