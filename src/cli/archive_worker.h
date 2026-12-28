#pragma once
#include "browse_worker.h"
namespace ost2pst::cli {
// Called at preview (0) and before each volume (1-based).
using ArchiveCheckpoint = void (*)(unsigned);
int archive_worker(ArchiveCheckpoint checkpoint = nullptr);
}
