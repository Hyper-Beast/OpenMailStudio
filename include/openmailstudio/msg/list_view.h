#pragma once
#include <string>

namespace openmailstudio::msg {
struct ListView {
    std::string filter="all", by="date";
    bool descending=true;
    bool operator==(const ListView&) const = default;
    bool valid() const {
        return (filter=="all" || filter=="unread" || filter=="flagged") &&
               (by=="date" || by=="from" || by=="to" || by=="subject" || by=="attachment" ||
                by=="size" || by=="importance" || by=="flag" || by=="type");
    }
};
}
