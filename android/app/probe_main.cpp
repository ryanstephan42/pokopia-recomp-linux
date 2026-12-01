// SPDX-License-Identifier: GPL-3.0-or-later
#include "lifted_ipc.h"
#include <cstdio>

int main() {
    std::string report;
    const bool ok = run_lifted_ipc(report);
    std::fprintf(ok ? stdout : stderr, "%s\n", report.c_str());
    return ok ? 0 : 1;
}
