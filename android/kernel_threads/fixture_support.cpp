// SPDX-License-Identifier: GPL-3.0-or-later
// Explicit test seams: no production dispatcher, loader, memory map or Windows
// diagnostics are claimed. Kernel lifecycle, handles and wait queues are real.
#include "nxrt/config.h"
#include "nxrt/diag.h"
#include "nxrt/dispatch.h"
#include "nxrt/gauge.h"
#include "nxrt/kernel.h"
#include "nxrt/log.h"
#include "nxrt/memory.h"
#include "nxrt/module.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

extern "C" const NxModule nxmod_threads;
void cancellation_guest(Ctx*);

namespace nxrt {
namespace {
thread_local Ctx* diagnostic_ctx = nullptr;
}

int64_t config_get_int(const char* section, const char* key, int64_t) {
    if (std::strcmp(section, "threads") || std::strcmp(key, "host_stack_mb")) std::abort();
    return 2;
}
bool log_enabled(LogLevel level) { return level <= LogLevel::Warn; }
void log_set_thread_name(const char*) {}
void logf(LogLevel, const char* tag, const char* fmt, ...) {
    std::fprintf(stderr, "%s: ", tag);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    va_end(ap);
    std::fputc('\n', stderr);
}
// Optional telemetry is outside this headless fixture.
void gauge_register(const char*, std::function<int64_t()>) {}
void gauge_unregister(const char*) {}
size_t diag_register_thread(const char*, Ctx* ctx, uint64_t) { diagnostic_ctx = ctx; return 0; }
void diag_unregister_thread() { diagnostic_ctx = nullptr; }
Ctx* diag_thread_ctx() { return diagnostic_ctx; }

const TlsInfo& module_tls_template() {
    static const uint32_t initial = 0x12345678;
    static const TlsInfo info{reinterpret_cast<uintptr_t>(&initial), 4, 16, 16, 16};
    return info;
}
namespace mem {
uint64_t alloc_kernel(uint64_t size, uint64_t align) {
    alignas(65536) static unsigned char pool[1 << 20]{};
    static uint64_t used = 0;
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    if (!align || (align & (align - 1))) std::abort();
    const uint64_t start = (used + align - 1) & ~(align - 1);
    if (start > sizeof(pool) || size > sizeof(pool) - start) return 0;
    used = start + size;
    return reinterpret_cast<uintptr_t>(pool + start);
}
}  // namespace mem

void dispatch_call(Ctx* c, uint64_t addr) {
    auto* t = kernel::current_thread();
    if (!t || kernel::current_ctx() != c || diagnostic_ctx != c ||
        c->tpidr != t->tp_block || c->tpidrro != t->tls ||
        *reinterpret_cast<const uint64_t*>(t->tls + 0x1f0) != t->tp_block ||
        *reinterpret_cast<const uint32_t*>(t->tp_block + 16) != 0x12345678 ||
        *reinterpret_cast<const uint32_t*>(t->tp_block + 20) != 0)
        std::abort();
    if (addr == 0x40000) return cancellation_guest(c);
    for (int i = 0; i < nxmod_threads.nfns; ++i) {
        if (nxmod_threads.fns[i].addr == addr) return nxmod_threads.fns[i].fn(c);
    }
    std::fprintf(stderr, "fixture dispatch: unknown entry %llx\n", (unsigned long long)addr);
    std::abort();
}
}  // namespace nxrt

extern "C" void guest_svc(Ctx* c, uint32_t number) {
    if (number == 0x70) {
        c->x[0] = nxrt::kernel::wait_for_address(c->x[0], 2, 0, 5000000000ll);
        return;
    }
    if (number == 0x71) nxrt::kernel::thread_exit();
    std::fprintf(stderr, "unexpected synthetic thread SVC %x\n", number);
    std::abort();
}
extern "C" void guest_trap(const char* what, uint64_t pc) {
    std::fprintf(stderr, "synthetic thread trap: %s at %llx\n", what, (unsigned long long)pc);
    std::abort();
}
extern "C" void guest_unimpl(uint64_t pc, uint32_t, const char* what) { guest_trap(what, pc); }
