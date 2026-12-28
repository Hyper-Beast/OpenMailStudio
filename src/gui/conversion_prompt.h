#pragma once
#include <windows.h>

#include "localization.h"

namespace openmailstudio::gui {
bool confirm_outlook_compatibility(HWND owner, const Strings& strings);
bool confirm_stop_conversion(HWND owner, const Strings& strings);
} // namespace openmailstudio::gui
