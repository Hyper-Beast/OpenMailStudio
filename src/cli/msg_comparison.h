#pragma once

namespace openmailstudio::cli {
// Comparison build only. This command has no access to the independent Outlook authorities.
int run_msg_comparison(const wchar_t* snapshot, const wchar_t* decimal_nid, const wchar_t* source,
                       const wchar_t* destination, bool partial, bool outlook_layout = false,
                       bool omit_sent_folder = false, const wchar_t* account_supplement = nullptr);
} // namespace openmailstudio::cli
