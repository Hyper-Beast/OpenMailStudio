#pragma once
#include "ost2pst/ltp/ltp_read.h"
#include "ost2pst/ltp/node_open.h"
namespace ost2pst::msg {
// Selective browsing and export share the validated, store-local NameID cache.
util::Status load_item_name_map(ltp::LtpReadReport&, ltp::BlockSource&);
}
