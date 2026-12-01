// SPDX-License-Identifier: GPL-3.0-or-later
#include "lifted_ipc.h"
#include "nxrt/memory.h"
#include <cstdio>
#include <sys/mman.h>

int main() {
    std::string report;
    for (int i = 0; i < 2; ++i) {
        const bool ok = run_lifted_ipc(report);
        std::fprintf(ok ? stdout : stderr, "%s\n", report.c_str());
        if (!ok) return 1;
    }
    void* requested = reinterpret_cast<void*>(nxrt::mem::kHeapBase);
    void* blocker = mmap(requested, nxrt::mem::kAllocGranularity, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS | 0x100000, -1, 0);
    if (blocker == MAP_FAILED) { std::perror("foreign old-heap fixture"); return 1; }
    if (blocker != requested) {
        std::fprintf(stderr, "kernel ignored non-replacing exact mapping\n");
        munmap(blocker, nxrt::mem::kAllocGranularity);
        return 1;
    }
    *static_cast<volatile uint64_t*>(blocker) = 0x13579;
    const bool ok = run_lifted_ipc(report);
    const bool preserved = *static_cast<volatile uint64_t*>(blocker) == 0x13579;
    const int released = munmap(blocker, nxrt::mem::kAllocGranularity);
    std::fprintf(ok ? stdout : stderr, "%s\n", report.c_str());
    if (!preserved) std::fprintf(stderr, "foreign old-heap mapping changed\n");
    if (released) std::perror("release foreign old-heap fixture");
    return ok && preserved && released == 0 ? 0 : 1;
}
