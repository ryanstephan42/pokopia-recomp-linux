// SPDX-License-Identifier: GPL-3.0-or-later
#include "lifted_ipc.h"
#include <cstdio>

int main() {
    std::string report;
    for (int i = 0; i < 2; ++i) {
        const bool ok = run_lifted_ipc(report);
        std::fprintf(ok ? stdout : stderr, "%s\n", report.c_str());
        if (!ok) return 1;
    }
    return 0;
}
