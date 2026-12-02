// SPDX-License-Identifier: GPL-3.0-or-later
// Production event and cancellation handlers extracted from svc_thread.cpp.
// Structure adapted from SuperMarioWonderRecomp (MIT, Copyright (c) 2026 BelmanteGu; see THIRD_PARTY_NOTICES.md).
// Wake/cancel use the existing kernel wait queue. Its POSIX wait_cv drops g_k before
// entering the lifecycle quiescent wait and passes the resume gate before reacquiring g_k.
#include <new>

#include "nxrt/kernel.h"
#include "nxrt/svc.h"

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
}

void svc_register_sync_group() {
    svc_register(0x11, svc_signal_event);
    svc_register(0x12, svc_clear_event);
    svc_register(0x17, svc_reset_signal);
    svc_register(0x19, svc_cancel_synchronization);
    svc_register(0x45, svc_create_event);
    // POSIX deliberately leaves 0x1A..0x1D and 0x34..0x35 unregistered. Their backend
    // checks word alignment, not mapped read/write access, and does not validate mutex
    // owner handles, waiter tags or unlock ownership. SignalToAddress computes signed
    // value + 1 / value - 1 / value - 2; timed waits add now_ns() + timeout_ns.
    // Those operations can overflow for valid register inputs.
    // Those existing Windows handlers remain in svc_register_thread_group().
}
}
