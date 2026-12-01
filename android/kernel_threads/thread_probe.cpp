// SPDX-License-Identifier: GPL-3.0-or-later
#include "nxrt/diag.h"
#include "nxrt/config.h"
#include "nxrt/dispatch.h"
#include "nxrt/kernel.h"
#include "nxrt/log.h"
#include "nxrt/memory.h"
#include "nxrt/module.h"
#include "host_sync.h"
#include "guest_image.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace k = nxrt::kernel;
extern "C" const NxModule nxmod_threads;
using Clock = std::chrono::steady_clock;
struct Work { uint32_t gate = 0, output = 0, result = ~0u; };

void require(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::_Exit(1);
    }
}
void await_report(const char* text) {
    const auto until = Clock::now() + std::chrono::seconds(5);
    while (k::sync_wait_report().find(text) == std::string::npos) {
        require(Clock::now() < until, "worker did not enter the real kernel wait queue");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
uint32_t create(uint64_t entry, Work& work) {
    k::ThreadParams p;
    p.entry = entry;
    p.arg = reinterpret_cast<uintptr_t>(&work);
    p.stack_top = 0x7000100000;   // never dereferenced by the synthetic guest
    p.name = "synthetic-worker";
    const auto handle = k::thread_create(p);
    require(handle != 0, "thread_create");
    return handle;
}
void wait_and_join(uint32_t handle) {
    int32_t index = -1;
    require(k::wait_synchronization(&handle, 1, 5000000000ll, &index) == k::kOk && index == 0,
            "thread exit must signal its kernel waitable");
    require(k::thread_join(handle, 5000) && k::thread_join(handle, 0), "native join and repeated join");
}

void cancellation_guest(Ctx* c) {
    auto& work = *reinterpret_cast<Work*>(uintptr_t(c->x[0]));
    work.result = k::wait_synchronization(nullptr, 0, -1, nullptr);
    work.output = k::wait_synchronization(nullptr, 0, 0, nullptr);
}

namespace {
uint32_t hook_word = 0;
int hook_calls = 0;
void signal_hook() {
    ++hook_calls;
    require(k::signal_to_address(reinterpret_cast<uintptr_t>(&hook_word), 1, 0, 1) == k::kOk,
            "blocked hook must run without the kernel lock");
}
}

int main() {
    nxrt::LogOptions logging;
    logging.path = "";
    nxrt::log_init(logging);
    nxrt::config_set("threads", "host_stack_mb", "2");
    require(nxrt::mem::init(), "real memory initialization");
    std::string err;
    auto* module = nxrt::module_load_memory(guest_image, sizeof guest_image, {"thread-fixture"}, &err);
    require(module && nxrt::module_link_all(), err.c_str());
    require(nxrt::module_register_nxmodule(module, &nxmod_threads) == size_t(nxmod_threads.nfns),
            "real loaded module function registration");
    nxrt::fn_register(0x40000, cancellation_guest);
    require(k::current_ctx() == nullptr, "host test driver must not masquerade as a guest");
    Work work;
    const auto handle = create(0x30000, work);
    require(k::thread_start(handle) == k::kOk, "start lifted worker");
    require(k::thread_start(handle) == k::kInvalidState, "double start rejected");
    await_report("WaitForAddress");
    require(!k::thread_join(handle, 0), "poll join must not succeed while guest waits");
    const auto thread = k::handle_as<k::KThread>(handle);
    require(thread->host_tid != k::detail::host_thread_id(), "guest must execute on a different native thread");
    require(k::signal_to_address(reinterpret_cast<uintptr_t>(&work.gate), 1, 0, 1) == k::kOk, "signal real address wait");
    wait_and_join(handle);
    require(work.output == 42 && work.result == k::kOk && thread->exited, "lifted worker known result after wait/signal");
    require(!k::thread_set_priority(*thread, 30) && !k::thread_set_core_mask(*thread, 0, 1),
            "unsupported scheduling must not claim success");
    require(k::main_thread_adopt(4096, "unsupported") == 0, "unsupported main adoption rejected");
    k::kernel_reset();
    require(k::handle_count() == 0 && k::threads().empty(), "quiescent reset clears state");

    Work closed;
    const auto closed_handle = create(0x30000, closed);
    std::weak_ptr<k::KThread> closed_thread = k::handle_as<k::KThread>(closed_handle);
    require(k::thread_start(closed_handle) == k::kOk, "start worker whose guest handle will close");
    await_report("WaitForAddress");
    k::handle_close(closed_handle);
    require(!closed_thread.expired(), "live worker must retain its thread object after handle close");
    require(k::signal_to_address(reinterpret_cast<uintptr_t>(&closed.gate), 1, 0, 1) == k::kOk, "wake closed-handle worker");
    k::kernel_reset();
    require(closed.output == 42 && closed_thread.expired(), "reset must join closed-handle workers before clearing state");

    uint32_t timeout_word = 0;
    const auto began = Clock::now();
    require(k::wait_for_address(reinterpret_cast<uintptr_t>(&timeout_word), 2, 0, 20000000) == k::kTimedOut,
            "address wait times out");
    require(Clock::now() - began >= std::chrono::milliseconds(20), "monotonic wait must not return before deadline");
    k::set_blocked_hook(k::detail::host_thread_id(), signal_hook);
    require(k::wait_for_address(reinterpret_cast<uintptr_t>(&hook_word), 2, 0, 1000000000) == k::kOk &&
            hook_calls == 1 && hook_word == 1, "blocked hook wake must not be lost");
    k::set_blocked_hook(0, nullptr);

    for (const bool pending : {true, false}) {
        Work cancelled;
        const auto h = create(0x40000, cancelled);
        if (pending) require(k::cancel_synchronization(h) == k::kOk, "pending cancellation");
        require(k::thread_start(h) == k::kOk, "start cancellation worker");
        if (!pending) {
            await_report("WaitSynchronization waiters: 1");
            require(k::cancel_synchronization(h) == k::kOk, "blocked cancellation");
        }
        wait_and_join(h);
        require(cancelled.result == k::kCancelled && cancelled.output == k::kTimedOut, "cancel consumed by exactly one wait");
        k::kernel_reset();
    }

    Work exited;
    const auto exiting = create(0x30100, exited);
    require(k::thread_start(exiting) == k::kOk, "start explicit-exit worker");
    wait_and_join(exiting);
    require(exited.output == 7, "thread_exit must not return into lifted code");
    k::handle_close(exiting);
    k::kernel_reset();
    require(k::thread_count_running() == 0 && k::handle_count() == 0, "exit/join cleanup");
    nxrt::modules_unload_all();
    module = nxrt::module_load_memory(guest_image, sizeof guest_image, {"protection-failure"}, &err);
    require(module && nxrt::mem::release_fixed(module->base()), "force a real segment-protection failure");
    require(!nxrt::module_link_all() && !module->linked() && !nxrt::module_tls_template().present(),
            "protection failure must not publish linked state or a usable TLS template");
    nxrt::modules_unload_all();
    nxrt::mem::shutdown();
    require(nxrt::diag_threads().empty() && !nxrt::mem::initialised(), "real memory/diagnostic teardown");
    std::puts("PASS: real memory/ELF/dispatch/diagnostics and kernel lifted worker, TLS/context, wait/signal/join, timeout, blocked hook, cancellation and explicit exit");
}
