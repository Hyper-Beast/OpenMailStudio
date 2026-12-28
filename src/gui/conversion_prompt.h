#pragma once
#include <windows.h>

#include "localization.h"

namespace ost2pst::gui {
bool confirm_outlook_compatibility(HWND owner, const Strings& strings);
bool confirm_stop_conversion(HWND owner, const Strings& strings);
} // namespace ost2pst::gui
