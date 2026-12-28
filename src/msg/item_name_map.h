#pragma once
#include "openmailstudio/ltp/ltp_read.h"
#include "openmailstudio/ltp/node_open.h"
namespace openmailstudio::msg {
// Selective browsing and export share the validated, store-local NameID cache.
util::Status load_item_name_map(ltp::LtpReadReport&, ltp::BlockSource&);
}
