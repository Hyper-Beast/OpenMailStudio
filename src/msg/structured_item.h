#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <array>
#include <string_view>
#include <windows.h>

#include "openmailstudio/msg/browse.h"

#include "eml_calendar_recurrence.h"
#include "eml_calendar_zone.h"

namespace openmailstudio::msg::structured {
inline std::string kind(std::string value) {
    for (auto& c : value)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    // Only these classes (and their dotted subclasses) have these semantics.
    auto is = [&](std::string_view c) {
        return value == c ||
               (value.starts_with(c) && value.size() > c.size() && value[c.size()] == '.');
    };
    if (is("ipm.contact"))
        return "contact";
    if (is("ipm.distlist"))
        return "group";
    if (is("ipm.appointment"))
        return "appointment";
    if (is("ipm.schedule.meeting.request"))
        return "request";
    if (is("ipm.schedule.meeting.canceled"))
        return "cancel";
    if (is("ipm.schedule.meeting"))
        return "meetingOther";
    return {};
}
enum Set { tag, address, appt, meeting };
struct Field {
    Set set;
    uint16_t id;
    const char* key;
};
// MS-OXOCNTC 2.2.1.1-5, MS-OXOCAL 2.2.1, 2.2.6.5; identifiers from MS-OXPROPS.
inline constexpr Field contacts[] = {{tag, 0x3001, "FullName"},
                                     {tag, 0x3a06, "FirstName"},
                                     {tag, 0x3a44, "MiddleName"},
                                     {tag, 0x3a11, "LastName"},
                                     {tag, 0x3a16, "CompanyName"},
                                     {tag, 0x3a17, "JobTitle"},
                                     {tag, 0x3a18, "Department"},
                                     {address, 0x8083, "Email1Address"},
                                     {address, 0x8093, "Email2Address"},
                                     {address, 0x80a3, "Email3Address"},
                                     {address, 0x8082, "Email1Type"},
                                     {address, 0x8092, "Email2Type"},
                                     {address, 0x80a2, "Email3Type"},
                                     {tag, 0x3a08, "BusinessTelephoneNumber"},
                                     {tag, 0x3a09, "HomeTelephoneNumber"},
                                     {tag, 0x3a1c, "MobileTelephoneNumber"},
                                     {tag, 0x3a1b, "Business2TelephoneNumber"},
                                     {tag, 0x3a2f, "Home2TelephoneNumber"},
                                     {tag, 0x3a1f, "OtherTelephoneNumber"},
                                     {tag, 0x3a24, "BusinessFaxNumber"},
                                     {tag, 0x3a25, "HomeFaxNumber"},
                                     {tag, 0x3a23, "PrimaryFaxNumber"},
                                     {tag, 0x3a1a, "PrimaryTelephoneNumber"},
                                     {tag, 0x3a21, "PagerNumber"},
                                     {tag, 0x3a2e, "AssistantTelephoneNumber"},
                                     {tag, 0x3a1e, "CarTelephoneNumber"},
                                     {tag, 0x3a02, "CallbackTelephoneNumber"},
                                     {tag, 0x3a57, "CompanyMainTelephoneNumber"},
                                     {tag, 0x3a2c, "TelexNumber"},
                                     {tag, 0x3a2d, "ISDNNumber"},
                                     {tag, 0x3a4b, "TTYTDDTelephoneNumber"},
                                     {tag, 0x3a1d, "RadioTelephoneNumber"},
                                     {address, 0x8045, "BusinessAddressStreet"},
                                     {address, 0x8046, "BusinessAddressCity"},
                                     {address, 0x8047, "BusinessAddressState"},
                                     {address, 0x8048, "BusinessAddressPostalCode"},
                                     {address, 0x8049, "BusinessAddressCountry"},
                                     {address, 0x804a, "BusinessAddressPostOfficeBox"},
                                     {tag, 0x3a5d, "HomeAddressStreet"},
                                     {tag, 0x3a59, "HomeAddressCity"},
                                     {tag, 0x3a5c, "HomeAddressState"},
                                     {tag, 0x3a5b, "HomeAddressPostalCode"},
                                     {tag, 0x3a5a, "HomeAddressCountry"},
                                     {tag, 0x3a5e, "HomeAddressPostOfficeBox"},
                                     {tag, 0x3a63, "OtherAddressStreet"},
                                     {tag, 0x3a5f, "OtherAddressCity"},
                                     {tag, 0x3a62, "OtherAddressState"},
                                     {tag, 0x3a61, "OtherAddressPostalCode"},
                                     {tag, 0x3a60, "OtherAddressCountry"},
                                     {tag, 0x3a64, "OtherAddressPostOfficeBox"},
                                     {address, 0x801a, "HomeAddress"},
                                     {address, 0x801b, "BusinessAddress"},
                                     {address, 0x801c, "OtherAddress"},
                                     {tag, 0x3a15, "PostalAddress"}};
// MS-OXOCNTC: PidLidDistributionListOneOffMembers / PidLidDistributionListMembers.
inline constexpr Field group_fields[] = {{address, 0x8054, "oneOffMembers"}, {address, 0x8055, "members"}};
inline constexpr Field events[] = {{appt, 0x820d, "start"},
                                   {appt, 0x820e, "end"},
                                   {appt, 0x8208, "location"},
                                   {appt, 0x8215, "allDay"},
                                   {appt, 0x8217, "stateFlags"},
                                   {appt, 0x8223, "recurring"},
                                   {appt, 0x8216, "pattern"},
                                   {appt, 0x8233, "legacyZone"},
                                   {appt, 0x8234, "zoneDescription"},
                                   {appt, 0x825e, "startZone"},
                                   {appt, 0x825f, "endZone"},
                                   {appt, 0x8260, "seriesZone"},
                                   {meeting, 0x26, "meetingType"},
                                   {tag, 0x0042, "representedName"},
                                   {tag, 0x0065, "representedAddress"},
                                   {tag, 0x5d02, "representedSmtp"},
                                   {appt, 0x8201, "sequence"}};
inline Set property_set(const std::vector<uint8_t>& guid) {
    constexpr std::array<uint8_t, 16> a{4, 0x20, 6, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
    auto b = a;
    b[0] = 2;
    constexpr std::array<uint8_t, 16> m{0x90, 0xda, 0xd8, 0x6e, 0x0b, 0x45, 0x1b, 0x10,
                                        0x98, 0xda, 0,    0xaa, 0,    0x3f, 0x13, 5};
    if (guid.size() == 16) {
        if (std::equal(a.begin(), a.end(), guid.begin()))
            return address;
        if (std::equal(b.begin(), b.end(), guid.begin()))
            return appt;
        if (std::equal(m.begin(), m.end(), guid.begin()))
            return meeting;
    }
    return tag;
}
struct Value {
    uint16_t type;
    std::vector<uint8_t> bytes;
};
// MS-OXPROPS: match the property type as well as the GUID/LID. Secondary phone
// numbers may also be stored as multiple strings (MS-OXOCNTC 2.2.1.4).
inline bool accepts(std::string_view key, uint16_t type) {
    if (key == "members" || key == "oneOffMembers")
        return type == 0x1102;
    if (key == "allDay" || key == "recurring")
        return type == 0xb;
    if (key == "start" || key == "end")
        return type == 0x40;
    if (key == "sequence" || key == "stateFlags" || key == "meetingType")
        return type == 3;
    if (key == "pattern" || key == "legacyZone" || key == "startZone" || key == "endZone" ||
        key == "seriesZone")
        return type == 0x102;
    if (type == 0x101e || type == 0x101f)
        return key == "Business2TelephoneNumber" || key == "Home2TelephoneNumber";
    return type == 0x1e || type == 0x1f;
}
using Values = std::map<std::string, Value>;
void calendar(BrowseItem&, const Values&, uint32_t window_day);
} // namespace openmailstudio::msg::structured
