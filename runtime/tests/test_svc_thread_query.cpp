// SPDX-License-Identifier: GPL-3.0-or-later
#include <memory>

#include "nxrt/kernel.h"
#include "nxrt/memory.h"
#include "nxrt/svc.h"
#include "test_framework.h"
NXTEST_GROUP(svc_thread_query)

namespace k = nxrt::kernel;

NXTEST(priority_query_uses_thread_metadata_and_register_contract) {
    nxrt::svc_init();
    auto t = std::make_shared<k::KThread>();
    const uint32_t h = k::handle_add(t);
    CHECK(h != 0);
    for (int priority : {0, 28, 44, 63}) {
        t->prio = priority;
        ::Ctx c{};
        c.x[0] = ~uint64_t{0};
        c.x[1] = 0xabcdef0000000000ull | h;
        c.x[2] = 0x123456789abcdef0ull;
        nxrt::svc_dispatch(&c, 0x0C);
        CHECK_EQ(c.x[0], k::kOk);
        CHECK_EQ(c.x[1], static_cast<uint64_t>(priority));
        CHECK_EQ(c.x[2], 0x123456789abcdef0ull);
    }
    k::handle_close(h);
}

NXTEST(priority_query_rejects_non_thread_and_closed_handles) {
    nxrt::svc_init();
    const uint32_t event = k::handle_add(std::make_shared<k::KEvent>());
    const uint32_t closed = k::handle_add(std::make_shared<k::KThread>());
    k::handle_close(closed);
    for (uint32_t h : {uint32_t{0}, event, closed, k::kPseudoCurrentProcess, k::kPseudoCurrentThread}) {
        ::Ctx c{};
        c.x[0] = ~uint64_t{0};
        c.x[1] = 0xabcdef0000000000ull | h;
        const auto input = c.x[1];
        nxrt::svc_dispatch(&c, 0x0C);
        CHECK_EQ(c.x[0], k::kInvalidHandle);
        CHECK_EQ(c.x[1], input);
    }
    k::handle_close(event);
}

NXTEST(priority_query_resolves_adopted_caller_after_handle_close) {
    nxrt::svc_init();
    const bool was_initialized = nxrt::mem::initialised();
    const auto h = k::main_thread_adopt(0x100000, "priority-query");
    CHECK(h != 0);
    if (h) {
        ::Ctx c{};
        c.x[1] = h;
        nxrt::svc_dispatch(&c, 0x0C);
        CHECK_EQ(c.x[0], k::kOk);
        CHECK_EQ(c.x[1], static_cast<uint64_t>(k::current_thread()->prio));
        k::handle_close(h);
        c.x[1] = k::kPseudoCurrentThread;
        nxrt::svc_dispatch(&c, 0x0C);
        CHECK_EQ(c.x[0], k::kOk);
        CHECK_EQ(c.x[1], static_cast<uint64_t>(k::current_thread()->prio));
        k::main_thread_release();
        c.x[1] = k::kPseudoCurrentThread;
        nxrt::svc_dispatch(&c, 0x0C);
        CHECK_EQ(c.x[0], k::kInvalidHandle);
    }
    k::kernel_reset();
    if (!was_initialized) nxrt::mem::shutdown();
}
