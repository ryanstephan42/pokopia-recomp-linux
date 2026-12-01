// SPDX-License-Identifier: GPL-3.0-or-later
#include "lifted_ipc.h"
#include "nxrt/hipc.h"
#include "data/hipc_vectors.h"
#include <nxrecomp/ctx.h>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" const NxModule nxmod_ipc;
extern "C" const uint32_t nxmod_ipc_abi;
static_assert(sizeof(void*) == 8 && std::endian::native == std::endian::little);

extern "C" void guest_trap(const char* what, uint64_t addr) {
    std::fprintf(stderr, "synthetic IPC trap: %s at %llx\n", what, (unsigned long long)addr);
    std::abort();
}
extern "C" void guest_unimpl(uint64_t pc, uint32_t insn, const char* what) {
    std::fprintf(stderr, "untranslated synthetic instruction %08x: ", insn);
    guest_trap(what, pc);
}
extern "C" void call_indirect(Ctx* c, uint64_t addr) {
    for (int i = 0; i < nxmod_ipc.nfns; ++i) {
        if (nxmod_ipc.fns[i].addr == addr) {
            nxmod_ipc.fns[i].fn(c);
            return;
        }
    }
    guest_trap("unresolved synthetic function", addr);
}
extern "C" void guest_svc(Ctx* c, uint32_t number) {
    ++c->x[3];
    if (number != 0x7f || c->x[0] != c->x[20] || c->x[1] != 4) {
        guest_trap("invalid synthetic HIPC bridge request", number);
    }
    nxrt::hipc::Message decoded;
    std::string err;
    const auto* words = reinterpret_cast<const uint32_t*>(uintptr_t(c->x[0]));
    if (!nxrt::hipc::parse(words, 4, decoded, &err) || decoded.raw.size() != 8) {
        std::fprintf(stderr, "upstream HIPC parse failed: %s\n", err.c_str());
        c->x[0] = 1;
        return;
    }
    c->x[0] = 0;
    c->x[1] = decoded.type;
    std::memcpy(&c->x[2], decoded.raw.data(), 8);
}

bool run_lifted_ipc(std::string& report) {
    if (nxmod_ipc_abi != NXRECOMP_ABI_VERSION) {
        report = "FAIL: generated-code ABI mismatch";
        return false;
    }
    alignas(16) uint32_t words[4]{};
    Ctx c{};
    c.x[0] = reinterpret_cast<uintptr_t>(words);
    call_indirect(&c, 0x20000);
    if (c.x[0] != 0x600d || c.x[3] != 1 ||
        std::memcmp(words, nxrt_test::kHipcWords_tipc_request, sizeof(words))) {
        report = "FAIL: lifted guest / upstream HIPC known-result mismatch";
        return false;
    }
    report = "PASS: lifted AArch64 -> guest_svc -> upstream HIPC parse\n"
             "TIPC type=17; service=set:sys; bridge calls=1; guest result=0x600d\n\n"
             "Synthetic CPU + IPC marshalling only. No service routing, game data, graphics or gameplay.";
    return true;
}
