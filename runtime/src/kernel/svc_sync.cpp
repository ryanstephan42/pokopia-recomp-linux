// SPDX-License-Identifier: GPL-3.0-or-later
// Production event and cancellation handlers extracted from svc_thread.cpp.
// Structure adapted from SuperMarioWonderRecomp (MIT, Copyright (c) 2026 BelmanteGu; see THIRD_PARTY_NOTICES.md).
// Wake/cancel use the existing kernel wait queue. Its POSIX wait_cv drops g_k before
// entering the lifecycle quiescent wait and passes the resume gate before reacquiring g_k.
#include <new>

#include "nxrt/kernel.h"
#include "nxrt/svc.h"
#ifndef _WIN32
#include "kernel_internal.h"
#endif

namespace nxrt {
namespace {
using namespace kernel;

void svc_signal_event(::Ctx* c) {              // w0 writable event handle
    auto e = handle_as<KEvent>(static_cast<uint32_t>(c->x[0]));
    if (!e) return svc_ret(c, kInvalidHandle);
#ifndef _WIN32
    if (!e->writable) return svc_ret(c, kInvalidHandle);
#endif
    e->state->signaled = true;
    notify_waitable_changed();
    svc_ret(c, kOk);
}

void svc_clear_event(::Ctx* c) {               // w0 either event endpoint
    auto e = handle_as<KEvent>(static_cast<uint32_t>(c->x[0]));
    if (!e) return svc_ret(c, kInvalidHandle);
    e->state->signaled = false;
    svc_ret(c, kOk);
}

void svc_reset_signal(::Ctx* c) {              // w0 readable event handle
    auto e = handle_as<KEvent>(static_cast<uint32_t>(c->x[0]));
    if (!e) return svc_ret(c, kInvalidHandle);
#ifdef _WIN32
    if (!e->state->signaled) return svc_ret(c, kInvalidState);
    e->state->signaled = false;
#else
    if (e->writable) return svc_ret(c, kInvalidHandle);
    if (!e->state->signaled.exchange(false)) return svc_ret(c, kInvalidState);
#endif
    svc_ret(c, kOk);
}

void svc_create_event(::Ctx* c) {              // -> w1 write handle, w2 read handle
    std::shared_ptr<KEvent> w, r;
    try {
        w = std::make_shared<KEvent>();
        r = std::make_shared<KEvent>();
        r->state = w->state;
    } catch (const std::bad_alloc&) {
        return svc_ret(c, kOutOfMemory);
    }
    w->writable = true;
    const uint32_t hw = handle_add(w);
    if (!hw) return svc_ret(c, kOutOfHandles);
    const uint32_t hr = handle_add(r);
    if (!hr) {
        handle_close(hw);
        return svc_ret(c, kOutOfHandles);
    }
    c->x[1] = hw;
    c->x[2] = hr;
    svc_ret(c, kOk);
}

void svc_cancel_synchronization(::Ctx* c) {
    svc_ret(c, cancel_synchronization(static_cast<uint32_t>(c->x[0])));
}
#ifndef _WIN32
void svc_arbitrate_lock(::Ctx* c) {
    svc_ret(c, detail::arbitrate_lock_user(static_cast<uint32_t>(c->x[0]), c->x[1],
                                         static_cast<uint32_t>(c->x[2])));
}

void svc_arbitrate_unlock(::Ctx* c) {
    svc_ret(c, detail::arbitrate_unlock_user(c->x[0]));
}

void svc_wait_process_key(::Ctx* c) {
    svc_ret(c, detail::wait_process_key_user(c->x[0], c->x[1], static_cast<uint32_t>(c->x[2]),
                                           static_cast<int64_t>(c->x[3])));
}

void svc_signal_process_key(::Ctx* c) {
    detail::signal_process_key_user(c->x[0], static_cast<int32_t>(c->x[1]));
}
#endif
}

void svc_register_sync_group() {
    svc_register(0x11, svc_signal_event);
    svc_register(0x12, svc_clear_event);
    svc_register(0x17, svc_reset_signal);
    svc_register(0x19, svc_cancel_synchronization);
    svc_register(0x45, svc_create_event);
#ifndef _WIN32
    svc_register(0x1A, svc_arbitrate_lock);
    svc_register(0x1B, svc_arbitrate_unlock);
    svc_register(0x1C, svc_wait_process_key);
    svc_register(0x1D, svc_signal_process_key);
#endif
    // POSIX still leaves 0x34..0x35 unregistered.
    // is_mapped accepts read-only pages; vm_query is independent guest metadata,
    // not the actual page permissions. Neither retains a mapping across an atomic.
    // Exposure needs permission-aware, short-lived memory borrows (never across a
    // park), including a fresh access when signaling.
    // Those legacy queues also need owner-scoped waiters and retained non-pseudo thread
    // handles, not just address matching. Horizon stores the caller's tag verbatim;
    // it resolves the owner when contending/reacquiring, not by authenticating tags.
    // Checked POSIX mutex/process-key SVCs use mutex_posix.cpp; Windows keeps its thread group.
}
}
