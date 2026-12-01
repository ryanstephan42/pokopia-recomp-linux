// SPDX-License-Identifier: GPL-3.0-or-later
#include "lifted_ipc.h"
#include "nxrt/config.h"
#include "nxrt/diag.h"
#include "nxrt/dispatch.h"
#include "nxrt/hipc.h"
#include "nxrt/kernel.h"
#include "nxrt/log.h"
#include "nxrt/memory.h"
#include "nxrt/module.h"
#include "nxrt/nxmodule.h"
#include "data/hipc_vectors.h"
#include "guest_image.h"
#include <bit>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <unistd.h>

extern "C" const NxModule nxmod_ipc;
extern "C" const uint32_t nxmod_ipc_abi;
static_assert(sizeof(void*) == 8 && std::endian::native == std::endian::little);
namespace {
namespace k = nxrt::kernel;
namespace mem = nxrt::mem;
constexpr uint64_t kSize = 0x10000;
uint64_t gate_address() { return mem::layout().heap_base + 16; }
std::mutex g_run;

void ipc_and_wait(Ctx* c) {
    auto* thread = k::current_thread();
    const auto records = nxrt::diag_threads();
    if (!thread || k::current_ctx() != c || nxrt::diag_thread_ctx() != c ||
        records.size() != 1 || records[0].ctx != c || records[0].guest_tid != thread->id ||
        c->tpidr != thread->tp_block || c->tpidrro != thread->tls ||
        !mem::is_mapped(thread->tls, 0x1000) || !mem::is_mapped(thread->tp_block, 0x1000) ||
        *reinterpret_cast<const uint64_t*>(thread->tls + 0x1f0) != thread->tp_block)
        nxrt::trap("synthetic core worker TLS/diagnostic registry mismatch", c->fn);
    if (c->x[0] != mem::layout().heap_base || c->x[1] != 4 ||
        k::wait_for_address(gate_address(), 2, 0, 5000000000ll) != k::kOk)
        nxrt::trap("synthetic core bridge arguments or wait failed", c->x[0]);
    ++c->x[3];
    nxrt::hipc::Message decoded;
    std::string err;
    const auto* words = reinterpret_cast<const uint32_t*>(uintptr_t(c->x[0]));
    if (!nxrt::hipc::parse(words, 4, decoded, &err) || decoded.raw.size() != 8) {
        NXLOG_E("synthetic", "HIPC parse failed: %s", err.c_str());
        c->x[0] = 1;
        return;
    }
    c->x[0] = 0;
    c->x[1] = decoded.type;
    std::memcpy(&c->x[2], decoded.raw.data(), 8);
}
}

bool run_lifted_ipc(std::string& report) {
    std::lock_guard lock(g_run);
    nxrt::LogOptions logging;
    logging.path = "";
    logging.stderr_all = true;
    nxrt::log_init(logging);
    nxrt::config_set("threads", "host_stack_mb", "2");
    char identity[512];
    char domain[256] = "unavailable";
    if (FILE* f = std::fopen("/proc/self/attr/current", "r")) {
        if (!std::fgets(domain, sizeof domain, f)) std::snprintf(domain, sizeof domain, "unreadable");
        std::fclose(f);
        domain[std::strcspn(domain, "\r\n")] = 0;
        if (char* categories = std::strstr(domain, ":s0:")) categories[3] = 0;
    }
    std::snprintf(identity, sizeof identity, "app page=%ld; SELinux=%s", sysconf(_SC_PAGESIZE), domain);
    NXLOG_I("synthetic", "%s", identity);
    std::string memory_evidence;
    const auto finish = [&](bool ok, const std::string& text) {
        k::kernel_reset();
        if (k::thread_count_running()) nxrt::trap("runtime core cleanup has a live worker", 0);
        nxrt::modules_unload_all();
        nxrt::hle_clear();
        mem::shutdown();
        if (mem::initialised()) {
            NXLOG_E("synthetic", "memory teardown failed; mappings retained");
            nxrt::log_shutdown();
            report = std::string("FAIL: real memory teardown failed; see runtime log\n") + identity;
            return false;
        }
        nxrt::log_shutdown();
        report = (ok ? "PASS: " : "FAIL: ") + text + "\n" + memory_evidence + identity;
        return ok;
    };
    if (nxmod_ipc_abi != NXRECOMP_ABI_VERSION)
        return finish(false, "generated-code ABI mismatch");
    std::string err;
    auto* module = nxrt::module_load_memory(guest_image, sizeof guest_image, {"synthetic-core"}, &err);
    if (!module) return finish(false, "production ELF loader: " + err);
    // POSIX exact mapping preserves EEXIST: a host-occupied default already forces the same relocation.
    errno = 0;
    if (!mem::reserve_fixed(mem::kHeapBase, kSize, "synthetic occupied old heap")) {
        if (errno != EEXIST) return finish(false, "synthetic old-heap blocker failed; see runtime log");
        NXLOG_I("synthetic", "old heap default already occupied; existing host mapping retained");
    }
    if (!mem::reserve_fixed(mem::kSdkBase, kSize, "SDK base capacity"))
        return finish(false, "synthetic old-heap blocker or required SDK address unavailable; see runtime log");
    if (!mem::init()) return finish(false, "full-sized managed region selection failed; see runtime log");
    const auto selected = mem::layout();
    if (selected.heap_base == mem::kHeapBase)
        return finish(false, "selected heap did not avoid occupied default");
    char regions[512];
    std::snprintf(regions, sizeof regions,
                  "stack=0x%llx +4 GiB; kernel=0x%llx +4 GiB\n"
                  "heap=0x%llx +12 GiB; alias=0x%llx +8 GiB\n"
                  "remote=0x%llx +4 GiB; sparse heap, 64 KiB + one host page committed\n",
                  static_cast<unsigned long long>(selected.stack_base),
                  static_cast<unsigned long long>(selected.kernel_base),
                  static_cast<unsigned long long>(selected.heap_base),
                  static_cast<unsigned long long>(selected.alias_base),
                  static_cast<unsigned long long>(selected.remote_base));
    memory_evidence = regions;
    NXLOG_I("synthetic", "%s", regions);
    const uint64_t host_page = static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
    if (!mem::heap_create(0) || mem::heap_reserved() != mem::kHeapMax ||
        !mem::heap_commit(0, kSize) || !mem::heap_commit(mem::kHeapMax - host_page, host_page))
        return finish(false, "selected full sparse memfd heap initialization failed; see runtime log");
    const uint64_t alias = mem::heap_alias(0, kSize);
    if (alias != selected.alias_base || !mem::commit(selected.stack_base, kSize))
        return finish(false, "real shared heap alias or guest stack mapping failed");
    const uint64_t tail_alias = mem::heap_alias(mem::kHeapMax - kSize, kSize);
    auto* tail = reinterpret_cast<uint64_t*>(selected.heap_base + mem::kHeapMax - 8);
    if (!tail_alias) return finish(false, "end-of-heap alias failed");
    *tail = 0xdecaf;
    void* private_view = mem::heap_private_view(mem::kHeapMax - kSize, kSize);
    if (!private_view) return finish(false, "real private heap view failed");
    auto* private_tail = reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(private_view) + kSize - 8);
    const bool coherent = *reinterpret_cast<const uint64_t*>(tail_alias + kSize - 8) == *tail &&
                          *private_tail == *tail;
    *private_tail = 0xcafe;
    if (!coherent || *tail != 0xcafe || !mem::heap_private_view_unmap(private_view) ||
        !mem::heap_alias_unmap(tail_alias))
        return finish(false, "selected heap/alias/private-view offsets or cleanup failed");
    if (!nxrt::module_link_all() || !module->linked() || !module->tls().present() ||
        nxrt::module_register_nxmodule(module, &nxmod_ipc) != size_t(nxmod_ipc.nfns) ||
        nxrt::nxmodule_by_name("ipc") != &nxmod_ipc)
        return finish(false, "real module linking, TLS template or lifted registration failed");
    const uint64_t slot = module->find_symbol("bridge_slot");
    const uint64_t bridge = nxrt::hle_register("synthetic:hipc-and-wait", ipc_and_wait);
    if (!slot || !bridge || nxrt::hle_stub_count())
        return finish(false, "synthetic bridge symbol/HLE registration failed");
    *reinterpret_cast<uint64_t*>(slot) = bridge;
    k::ThreadParams params;
    params.entry = module->entry();
    params.arg = selected.heap_base;
    params.stack_top = selected.stack_base + kSize;
    params.name = "synthetic-core";
    const uint32_t handle = k::thread_create(params);
    if (!handle || k::thread_start(handle) != k::kOk)
        return finish(false, "real kernel worker creation/start failed");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (k::sync_wait_report().find("WaitForAddress") == std::string::npos) {
        if (std::chrono::steady_clock::now() >= deadline)
            nxrt::trap("runtime core worker did not enter the real address wait queue", params.entry);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (k::signal_to_address(gate_address(), 1, 0, 1) != k::kOk)
        nxrt::trap("runtime core address signal failed", gate_address());
    int32_t index = -1;
    if (k::wait_synchronization(&handle, 1, 5000000000ll, &index) != k::kOk || index != 0 ||
        !k::thread_join(handle, 5000))
        nxrt::trap("runtime core worker failed to exit/join", handle);
    auto thread = k::handle_as<k::KThread>(handle);
    const bool correct = thread && thread->ctx.x[0] == 0x600d && thread->ctx.x[3] == 1 &&
        *reinterpret_cast<const uint32_t*>(alias + 24) == 42 &&
        !std::memcmp(reinterpret_cast<const void*>(alias), nxrt_test::kHipcWords_tipc_request, 16) &&
        nxrt::hle_calls(bridge) == 1 && nxrt::diag_threads().empty();
    thread.reset();
    if (!correct) return finish(false, "loaded lifted worker / TLS / shared alias / HIPC known-result mismatch");
    return finish(true, std::string("Android runtime-core synthetic boot\n") +
        "real ELF loader -> NxModule registry -> kernel worker -> production dispatch\n"
        "fixed module + selected heap/stack/TLS; TLS result=42\n"
        "end-of-12-GiB heap alias/private-view offsets coherent\n"
        "real wait/signal/exit/join + diagnostic registry + HIPC parse\n"
        "TIPC set:sys; bridge calls=1; guest result=0x600d"
        "\n\nNo game boot, OS service routing, graphics, audio or input. Unsupported SVC/EH paths are not emulated.");
}
