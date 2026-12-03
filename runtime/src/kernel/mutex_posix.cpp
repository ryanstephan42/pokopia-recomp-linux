// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef _WIN32
#include <algorithm>
#include <cstdio>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include "kernel_internal.h"
#include "nxrt/log.h"
#include "nxrt/memory.h"

namespace nxrt::kernel::detail {
namespace {
struct Waiter {
    std::shared_ptr<KThread> thread, owner;
    uint64_t address;
    uint32_t tag;
    bool queued = false;
};
std::vector<Waiter*> waiters;

void reset_priority(KThread* thread) {
    if (thread) thread->inherited_prio.store(64, std::memory_order_relaxed);
}

void update_priorities(KThread* previous_owner = nullptr, KThread* previous_waiter = nullptr) {
    reset_priority(previous_owner);
    reset_priority(previous_waiter);
    for (auto* waiter : waiters) {
        reset_priority(waiter->thread.get());
        reset_priority(waiter->owner.get());
    }
    // At most one edge per waiter; repeated relaxation also handles donation chains.
    for (size_t pass = 0; pass <= waiters.size(); ++pass) {
        bool changed = false;
        for (auto* waiter : waiters) {
            const int priority = waiter->thread->effective_priority();
            if (priority < waiter->owner->effective_priority()) {
                waiter->owner->inherited_prio.store(priority, std::memory_order_relaxed);
                changed = true;
            }
        }
        if (!changed) break;
    }
}

void unlink(Waiter& waiter) {
    waiters.erase(std::remove(waiters.begin(), waiters.end(), &waiter), waiters.end());
    waiter.queued = false;
}

uint32_t refused(const char* operation, uint32_t result, const char* reason) {
    NXLOG_W("kernel", "%s: %s", operation, reason);
    return result;
}

uint32_t check_address(const char* operation, uint64_t address) {
    if (address >= mem::kGuestVaEnd)
        return refused(operation, kInvalidMemoryState, "address outside the guest user range");
    if (address & 3)
        return refused(operation, kInvalidAddress, "unaligned guest mutex");
    return kOk;
}

struct Registration {
    Waiter& waiter;
    ~Registration() {
        if (waiter.queued) {
            unlink(waiter);
            update_priorities(waiter.owner.get(), waiter.thread.get());
        }
    }
};
}

uint32_t arbitrate_lock_user(uint32_t owner_handle, uint64_t address, uint32_t tag) {
    if (const auto result = check_address("ArbitrateLock", address)) return result;
    auto* current = current_thread();
    auto me = current ? current->self.lock() : nullptr;
    std::shared_ptr<KThread> owner, final_owner;
    if (!me) return refused("ArbitrateLock", kInvalidState, "no current guest thread");
    std::lock_guard lock(g_k);
    uint32_t word = 0;
    if (!mem::atomic_load_u32(address, word))
        return refused("ArbitrateLock", kInvalidMemoryState, "guest mutex is not readable");
    if (word != (owner_handle | kHandleWaitMask)) return kOk;
    if (owner_handle == kPseudoCurrentThread || owner_handle == kPseudoCurrentProcess)
        return refused("ArbitrateLock", kInvalidHandle, "pseudo owner handle");
    owner = handle_as<KThread>(owner_handle);
    if (!owner) return refused("ArbitrateLock", kInvalidHandle, "owner is not a real thread handle");
    if (owner->exited)
        return refused("ArbitrateLock", kInvalidState, "owner has already exited");
    Waiter waiter{me, owner, address, tag};
    Registration registration{waiter};
    try {
        waiters.push_back(&waiter);
    } catch (const std::bad_alloc&) {
        return refused("ArbitrateLock", kOutOfMemory, "waiter allocation failed");
    }
    waiter.queued = true;
    me->wake = false;
    me->wait_mutex = address;
    me->wait_tag = tag;
    me->wait_result = kOk;
    update_priorities();
    block_on_wake(*me, -1);
    if (waiter.queued) {
        unlink(waiter);
        update_priorities(waiter.owner.get(), me.get());
    }
    final_owner = std::move(waiter.owner); // Release retained owners after the kernel lock.
    me->wait_mutex = 0;
    me->wait_tag = 0;
    return me->wait_result;
}

uint32_t arbitrate_unlock_user(uint64_t address) {
    if (const auto result = check_address("ArbitrateUnlock", address)) return result;
    auto* current = current_thread();
    auto me = current ? current->self.lock() : nullptr;
    if (!me) return refused("ArbitrateUnlock", kInvalidState, "no current guest thread");
    std::lock_guard lock(g_k);
    Waiter* next = nullptr;
    for (auto* waiter : waiters)
        if (waiter->owner == me && waiter->address == address &&
            (!next || waiter->thread->effective_priority() < next->thread->effective_priority()))
            next = waiter;
    uint32_t word = 0;
    if (next) {
        unlink(*next);
        word = next->tag;
        bool more = false;
        for (auto* waiter : waiters) {
            if (waiter->owner == me && waiter->address == address) {
                waiter->owner = next->thread;
                more = true;
            }
        }
        if (more) word |= kHandleWaitMask;
        update_priorities(me.get(), next->thread.get());
    }
    const uint32_t result = mem::atomic_store_u32(address, word) ? kOk :
        refused("ArbitrateUnlock", kInvalidMemoryState, "guest mutex is not writable");
    if (next) wake_thread(*next->thread, result);
    return result;
}

void mutex_thread_exited_locked(KThread& thread) {
    for (size_t index = 0; index < waiters.size();) {
        auto* waiter = waiters[index];
        if (waiter->owner.get() == &thread || waiter->thread.get() == &thread) {
            unlink(*waiter);
            reset_priority(waiter->owner.get());
            if (waiter->thread.get() != &thread) wake_thread(*waiter->thread, kInvalidState);
        } else {
            ++index;
        }
    }
    update_priorities(&thread);
}

void mutex_reset_locked() {
    if (!waiters.empty()) NXLOG_E("kernel", "mutex reset while guest mutex waiters remain");
    for (auto* waiter : waiters) {
        waiter->queued = false;
        reset_priority(waiter->owner.get());
        reset_priority(waiter->thread.get());
        wake_thread(*waiter->thread, kInvalidState);
    }
    waiters.clear();
}

void mutex_report_locked(std::string& report) {
    char line[256];
    for (auto* waiter : waiters) {
        std::snprintf(line, sizeof line, "  owned mutex        %s (guest %llu) address 0x%llx tag 0x%x owner %llu\n",
                      waiter->thread->name.c_str(), static_cast<unsigned long long>(waiter->thread->id),
                      static_cast<unsigned long long>(waiter->address), waiter->tag,
                      static_cast<unsigned long long>(waiter->owner->id));
        report += line;
    }
}
}
#endif
