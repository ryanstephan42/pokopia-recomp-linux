// SPDX-License-Identifier: GPL-3.0-or-later
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdlib>
#include <limits>
#include <thread>
#include <vector>

#include "nxrt/dispatch.h"
#include "nxrt/kernel.h"
#include "nxrt/lifecycle.h"
#include "nxrt/memory.h"
#include "nxrt/svc.h"
#include "test_framework.h"

NXTEST_GROUP(svc_sync)

namespace k = nxrt::kernel;

namespace {
uint32_t call(uint32_t number, uint32_t handle) {
    ::Ctx c{};
    c.x[0] = 0xabcdef0000000000ull | handle;
    nxrt::svc_dispatch(&c, number);
    return static_cast<uint32_t>(c.x[0]);
}

struct Scope {
    bool had_memory = nxrt::mem::initialised();
    Scope() {
        k::kernel_reset();
        nxrt::svc_init();
        nxrt::svc_register_sync_group();
        nxrt::svc_register_thread_core_group();
    }
    ~Scope() {
#ifndef _WIN32
        nxrt::lifecycle::set_suspended(false);
#endif
        k::kernel_reset();
        nxrt::fn_clear();
        if (!had_memory) nxrt::mem::shutdown();
    }
};

struct Pair {
    uint32_t write = 0, read = 0;
    bool create() {
        ::Ctx c{};
        nxrt::svc_dispatch(&c, 0x45);
        write = static_cast<uint32_t>(c.x[1]);
        read = static_cast<uint32_t>(c.x[2]);
        return c.x[0] == k::kOk && write && read;
    }
};

template <class F>
bool wait_until(F predicate) {
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= limit) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

struct Wait {
    uint64_t list = 0;
    int64_t timeout = 2000000000;
    uint64_t result = ~uint64_t{0}, index = ~uint64_t{0};
    uint64_t retry_result = ~uint64_t{0};
    std::atomic<bool> returned{false};
};

void waiter(::Ctx* c) {
    auto& w = *reinterpret_cast<Wait*>(c->x[0]);
    c->x[1] = w.list;
    c->x[2] = 1;
    c->x[3] = static_cast<uint64_t>(w.timeout);
    nxrt::svc_dispatch(c, 0x18);
    w.result = c->x[0];
    w.index = c->x[1];
    if (w.result == k::kCancelled) {
        c->x[1] = w.list;
        c->x[2] = 1;
        c->x[3] = 0;
        nxrt::svc_dispatch(c, 0x18);
        w.retry_result = c->x[0];
    }
    w.returned = true;
}

uint32_t create_waiter(Wait& wait) {
    constexpr uint64_t entry = 0x100000;
    nxrt::fn_register(entry, waiter);
    k::ThreadParams p;
    p.entry = entry;
    p.arg = reinterpret_cast<uint64_t>(&wait);
    p.stack_top = nxrt::mem::alloc_kernel(0x4000) + 0x4000;
    return k::thread_create(p);
}

void join(uint32_t handle) {
    // Same bounded guest-thread join rule as test_kernel_threads.cpp.
    if (!k::thread_join(handle, 5000)) {
        std::fprintf(stderr, "svc_sync guest waiter exceeded its deadline\n");
        std::_Exit(3);
    }
}

bool waiting() {
    return k::sync_wait_report().find("WaitSynchronization waiters: 1\n") != std::string::npos;
}

#ifndef _WIN32
// Direct backend tests use stable RW allocations. The guest-word SVCs are not
// registered until the memory backend can lend permission-checked atomic access.
struct WordWait {
    uint64_t word = 0, key = 0;
    uint32_t owner = 0;
    int mode = 0;
    int32_t value = 0;
    uint32_t result = ~0u;
    bool acquired = false;
    std::atomic<bool> returned{false};
};

void word_waiter(::Ctx* c) {
    nxrt::lifecycle::Boundary boundary(nxrt::lifecycle::BoundaryKind::Svc);
    auto& w = *reinterpret_cast<WordWait*>(c->x[0]);
    const uint32_t tag = k::current_thread()->handle;
    if (w.mode == 0) w.result = k::arbitrate_lock(w.owner, w.word, tag);
    else if (w.mode == 1) {
        __atomic_store_n(reinterpret_cast<uint32_t*>(w.word), tag, __ATOMIC_SEQ_CST);
        w.result = k::wait_process_wide_key(w.word, w.key, tag, std::numeric_limits<int64_t>::max());
    } else {
        w.result = k::wait_for_address(w.word, 2, w.value, std::numeric_limits<int64_t>::max());
    }
    if (w.mode != 2 && w.result == k::kOk) {
        w.acquired = (__atomic_load_n(reinterpret_cast<uint32_t*>(w.word), __ATOMIC_SEQ_CST) & ~k::kHandleWaitMask) == tag;
        w.result = k::arbitrate_unlock(w.word);
    }
    w.returned = true;
}

uint32_t start_word_waiter(WordWait& wait) {
    constexpr uint64_t entry = 0x100100;
    nxrt::fn_register(entry, word_waiter);
    k::ThreadParams p;
    p.entry = entry;
    p.arg = reinterpret_cast<uint64_t>(&wait);
    p.stack_top = nxrt::mem::alloc_kernel(0x4000) + 0x4000;
    const uint32_t handle = k::thread_create(p);
    if (!handle || k::thread_start(handle) != k::kOk) std::_Exit(3);
    return handle;
}

bool queued(const char* kind, size_t count = 1) {
    const auto report = k::sync_wait_report();
    size_t found = 0, pos = 0;
    while ((pos = report.find(kind, pos)) != std::string::npos) { ++found; ++pos; }
    return found == count;
}
#endif
}

NXTEST(event_endpoints_share_state_enforce_access_and_survive_peer_close) {
    Scope scope;
    Pair pair;
    REQUIRE(pair.create());
    auto w = k::handle_as<k::KEvent>(pair.write);
    auto r = k::handle_as<k::KEvent>(pair.read);
    REQUIRE(w && r);
    CHECK(w->state == r->state);
    CHECK(w->writable);
    CHECK(!r->writable);
    CHECK(!r->signaled());
#ifndef _WIN32
    CHECK_EQ(call(0x11, pair.read), k::kInvalidHandle);
    CHECK(!r->signaled());
    CHECK_EQ(call(0x17, pair.write), k::kInvalidHandle);
#endif
    CHECK_EQ(call(0x17, pair.read), k::kInvalidState);
    CHECK_EQ(call(0x11, pair.write), k::kOk);
    CHECK(r->signaled());
#ifndef _WIN32
    CHECK_EQ(call(0x17, pair.write), k::kInvalidHandle);
    CHECK(r->signaled());
#endif
    CHECK_EQ(call(0x17, pair.read), k::kOk);
    CHECK(!w->signaled());
    CHECK_EQ(call(0x17, pair.read), k::kInvalidState);
    for (uint32_t endpoint : {pair.read, pair.write}) {
        CHECK_EQ(call(0x11, pair.write), k::kOk);
        CHECK_EQ(call(0x12, endpoint), k::kOk);
        CHECK(!r->signaled());
    }
    CHECK_EQ(call(0x11, pair.write), k::kOk);
    k::handle_close(pair.write);
    CHECK_EQ(call(0x11, pair.write), k::kInvalidHandle);
    CHECK(r->signaled());
    CHECK_EQ(call(0x17, pair.read), k::kOk);
    const uint32_t thread = k::handle_add(std::make_shared<k::KThread>());
    for (uint32_t number : {0x11u, 0x12u, 0x17u}) {
        CHECK_EQ(call(number, 0), k::kInvalidHandle);
        CHECK_EQ(call(number, thread), k::kInvalidHandle);
    }
    CHECK_EQ(call(0x19, pair.read), k::kInvalidHandle);
}

#ifndef _WIN32
NXTEST(reset_signal_consumes_each_signal_once_under_contention) {
    Scope scope;
    Pair pair;
    REQUIRE(pair.create());
    constexpr int workers = 4, rounds = 128;
    std::barrier gate(workers + 1);
    std::atomic<int> consumed{0}, unexpected{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < workers; ++i) {
        threads.emplace_back([&] {
            for (int round = 0; round < rounds; ++round) {
                gate.arrive_and_wait();
                const uint32_t rc = call(0x17, pair.read);
                if (rc == k::kOk) ++consumed;
                else if (rc != k::kInvalidState) ++unexpected;
                gate.arrive_and_wait();
            }
        });
    }
    for (int round = 0; round < rounds; ++round) {
        CHECK_EQ(call(0x11, pair.write), k::kOk);
        gate.arrive_and_wait();
        gate.arrive_and_wait();
        CHECK_EQ(consumed.load(), round + 1);
    }
    for (auto& thread : threads) thread.join();
    CHECK_EQ(unexpected.load(), 0);
    CHECK_EQ(call(0x17, pair.read), k::kInvalidState);
}
#endif

NXTEST(event_pair_handle_exhaustion_rolls_back_first_endpoint) {
    Scope scope;
    std::vector<uint32_t> handles;
    auto object = std::make_shared<k::KEvent>();
    while (const uint32_t h = k::handle_add(object)) handles.push_back(h);
    REQUIRE(!handles.empty());
    k::handle_close(handles.back());
    handles.pop_back();
    const size_t count = k::handle_count();
    ::Ctx c{};
    c.x[1] = 0x1122334455667788;
    c.x[2] = 0x8877665544332211;
    nxrt::svc_dispatch(&c, 0x45);
    CHECK_EQ(c.x[0], k::kOutOfHandles);
    CHECK_EQ(c.x[1], 0x1122334455667788ull);
    CHECK_EQ(c.x[2], 0x8877665544332211ull);
    CHECK_EQ(k::handle_count(), count);
    const uint32_t last = k::handle_add(object);
    CHECK(last != 0);
    CHECK_EQ(k::handle_add(object), 0u);
}

NXTEST(readable_event_wait_wakes_times_out_and_cancels) {
    Scope scope;
    REQUIRE(nxrt::mem::init());
    Pair pair;
    REQUIRE(pair.create());
    const uint64_t list = nxrt::mem::alloc_kernel(0x1000);
    REQUIRE(list != 0);
    *reinterpret_cast<uint32_t*>(list) = pair.read;
    Wait wake;
    wake.list = list;
    const uint32_t first = create_waiter(wake);
    REQUIRE(first != 0);
    REQUIRE(k::thread_start(first) == k::kOk);
    CHECK(wait_until(waiting));
#ifndef _WIN32
    const uint64_t generation = nxrt::lifecycle::set_suspended(true);
    CHECK(nxrt::lifecycle::wait_suspended(generation, 5000));
#endif
    CHECK_EQ(call(0x11, pair.write), k::kOk);
#ifndef _WIN32
    CHECK(wait_until([] { return nxrt::lifecycle::snapshot().parked != 0; }));
    CHECK(!wake.returned.load());
    nxrt::lifecycle::set_suspended(false);
#endif
    join(first);
    CHECK_EQ(wake.result, k::kOk);
    CHECK_EQ(wake.index, uint64_t{0});
    CHECK_EQ(call(0x17, pair.read), k::kOk);

    Wait timeout;
    timeout.list = list;
    timeout.timeout = 2000000;
    const uint32_t second = create_waiter(timeout);
    REQUIRE(second != 0);
    REQUIRE(k::thread_start(second) == k::kOk);
    join(second);
    CHECK_EQ(timeout.result, k::kTimedOut);
    CHECK_EQ(timeout.index, uint64_t{UINT32_MAX});

    Wait cancelled;
    cancelled.list = list;
    const uint32_t third = create_waiter(cancelled);
    REQUIRE(third != 0);
    REQUIRE(k::thread_start(third) == k::kOk);
    CHECK(wait_until(waiting));
    CHECK_EQ(call(0x19, third), k::kOk);
    join(third);
    CHECK_EQ(cancelled.result, k::kCancelled);
    CHECK_EQ(cancelled.retry_result, k::kTimedOut);
    CHECK_EQ(call(0x19, 0), k::kInvalidHandle);

    Wait pending;
    pending.list = list;
    const uint32_t fourth = create_waiter(pending);
    REQUIRE(fourth != 0);
    CHECK_EQ(call(0x19, fourth), k::kOk);
    REQUIRE(k::thread_start(fourth) == k::kOk);
    join(fourth);
    CHECK_EQ(pending.result, k::kCancelled);
    CHECK_EQ(pending.retry_result, k::kTimedOut);
}

#ifndef _WIN32
NXTEST(address_backend_wraparound_and_extreme_deadline_real_wake) {
    Scope scope;
    REQUIRE(nxrt::mem::init());
    const uint64_t addr = nxrt::mem::alloc_kernel(0x1000);
    REQUIRE(addr != 0);
    auto* word = reinterpret_cast<uint32_t*>(addr);
    *word = 0x7fffffffu;
    CHECK_EQ(k::signal_to_address(addr, 1, INT32_MAX, 1), k::kOk);
    CHECK_EQ(*word, 0x80000000u);
    CHECK_EQ(k::wait_for_address(addr, 1, 0, 0), k::kTimedOut);
    CHECK_EQ(*word, 0x7fffffffu);
    CHECK_EQ(k::signal_to_address(addr, 2, INT32_MAX, 0), k::kOk);
    CHECK_EQ(*word, 0x80000000u);
    CHECK_EQ(k::signal_to_address(addr, 1, 0, 1), k::kInvalidState);
    CHECK_EQ(k::wait_for_address(addr + 1, 2, 0, 0), k::kInvalidAddress);
    CHECK_EQ(k::signal_to_address(addr + 1, 0, 0, 1), k::kInvalidAddress);
    CHECK_EQ(k::wait_for_address(addr, 3, 0, 0), k::kInvalidEnum);
    CHECK_EQ(k::signal_to_address(addr, 3, 0, 1), k::kInvalidEnum);

    WordWait a, b;
    a.word = b.word = addr;
    a.mode = b.mode = 2;
    a.value = b.value = INT32_MIN;
    const uint32_t first = start_word_waiter(a), second = start_word_waiter(b);
    CHECK(wait_until([] { return queued("WaitForAddress", 2); }));
    const uint64_t generation = nxrt::lifecycle::set_suspended(true);
    CHECK(nxrt::lifecycle::wait_suspended(generation, 5000));
    CHECK_EQ(k::signal_to_address(addr, 2, INT32_MIN, 0), k::kOk);
    CHECK_EQ(*word, 0x7fffffffu);  // broadcast decrements once, not twice
    CHECK(!a.returned.load() && !b.returned.load());
    nxrt::lifecycle::set_suspended(false);
    join(first);
    join(second);
    CHECK_EQ(a.result, k::kOk);
    CHECK_EQ(b.result, k::kOk);
}

NXTEST(mutex_backend_contended_handover_and_process_key_reacquire) {
    Scope scope;
    REQUIRE(nxrt::mem::init());
    const uint64_t addr = nxrt::mem::alloc_kernel(0x1000);
    REQUIRE(addr != 0);
    const uint32_t owner = k::main_thread_adopt(0x4000, "sync-owner");
    REQUIRE(owner != 0);
    struct Release { ~Release() { k::main_thread_release(); } } release;
    auto* word = reinterpret_cast<uint32_t*>(addr);
    __atomic_store_n(word, owner | k::kHandleWaitMask, __ATOMIC_SEQ_CST);
    WordWait mutex;
    mutex.word = addr;
    mutex.owner = owner;
    const uint32_t first = start_word_waiter(mutex);
    CHECK(wait_until([] { return queued("mutex hand-over"); }));
    CHECK_EQ(k::arbitrate_unlock(addr), k::kOk);
    join(first);
    CHECK_EQ(mutex.result, k::kOk);
    CHECK(mutex.acquired);
    CHECK_EQ(*word, 0u);

    WordWait cv;
    cv.mode = 1;
    cv.word = addr;
    cv.key = addr + 7;  // Horizon rounds the key down to a word
    const uint32_t second = start_word_waiter(cv);
    CHECK(wait_until([] { return queued("process-wide key"); }));
    CHECK_EQ(*word, 0u);
    CHECK_EQ(*reinterpret_cast<uint32_t*>(addr + 4), 1u);
    __atomic_store_n(word, owner, __ATOMIC_SEQ_CST);
    CHECK_EQ(k::signal_process_wide_key(addr + 5, 1), k::kOk);
    CHECK(wait_until([] { return queued("mutex hand-over"); }));
    CHECK(!cv.returned.load());
    CHECK_EQ(*word, owner | k::kHandleWaitMask);
    CHECK_EQ(*reinterpret_cast<uint32_t*>(addr + 4), 0u);
    CHECK_EQ(k::arbitrate_unlock(addr), k::kOk);
    join(second);
    CHECK_EQ(cv.result, k::kOk);
    CHECK(cv.acquired);
    CHECK_EQ(*word, 0u);
    *word = owner;
    CHECK_EQ(k::wait_process_wide_key(addr, addr + 7, owner, 0), k::kTimedOut);
    CHECK_EQ(*word, 0u);  // timeout returns unlocked; guest SDK must reacquire
}

NXTEST(address_wait_diagnostics_do_not_read_a_decommitted_word) {
    Scope scope;
    REQUIRE(nxrt::mem::init());
    WordWait wait;
    wait.mode = 2;
    wait.word = nxrt::mem::alloc_kernel(0x1000);
    REQUIRE(wait.word != 0);
    const uint32_t handle = start_word_waiter(wait);
    CHECK(wait_until([] { return queued("WaitForAddress"); }));
    CHECK(nxrt::mem::decommit(wait.word, 0x1000));
    CHECK(!nxrt::mem::is_mapped(wait.word, 4));
    CHECK(queued("WaitForAddress"));
    // Plain signaling only looks up the address in the queue, not its contents.
    CHECK_EQ(k::signal_to_address(wait.word, 0, 0, 1), k::kOk);
    join(handle);
    CHECK_EQ(wait.result, k::kOk);
}

NXTEST(extreme_wait_synchronization_deadline_is_not_an_immediate_timeout) {
    Scope scope;
    REQUIRE(nxrt::mem::init());
    Pair pair;
    REQUIRE(pair.create());
    Wait wait;
    wait.list = nxrt::mem::alloc_kernel(0x1000);
    REQUIRE(wait.list != 0);
    *reinterpret_cast<uint32_t*>(wait.list) = pair.read;
    wait.timeout = std::numeric_limits<int64_t>::max();
    const uint32_t handle = create_waiter(wait);
    REQUIRE(handle != 0);
    REQUIRE(k::thread_start(handle) == k::kOk);
    CHECK(wait_until(waiting));
    CHECK(!wait.returned.load());
    CHECK_EQ(call(0x11, pair.write), k::kOk);
    join(handle);
    CHECK_EQ(wait.result, k::kOk);
}
#endif
