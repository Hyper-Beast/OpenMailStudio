#pragma once
namespace openmailstudio::cli {
int run_browse_worker(void (*beforeRequest)() = nullptr);
}
