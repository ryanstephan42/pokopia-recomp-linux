// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>

namespace nvnapp { class App; }
namespace nxrt::android_gfx {
bool check_guest_nvn(nvnapp::App& app, std::string* error);
bool check_vertex32(nvnapp::App& app, std::string* error);
}
