// SPDX-License-Identifier: GPL-3.0-or-later
#include "guest_scene.h"
#include "platform_window.h"
#include "nvn_app.h"
#include "astc2bc7.h"
#include "nxrt/ftrace.h"

#include <array>
#include <cstdlib>

int main() {
    struct Trace {
        Trace() { nxrt::ft::start_from_config(); }
        ~Trace() { nxrt::ft::stop(); }
    } trace;
    if (!std::getenv("VK_DRIVER_FILES") || !std::getenv("NXRT_NVN_SHADER_CACHE")) {
        std::fputs("FAIL: explicitly select a software ICD and an isolated asset-free shader-cache directory\n", stderr);
        return 1;
    }
    std::string error;
    if (!nxrt::android_gfx::attach_test_surface(64, 48, &error)) return 1;
    for (int generation = 1; generation <= 2; ++generation) {
        nvnapp::App app;
        nvnapp::App::Opts options;
        options.width = 64;
        options.height = 48;
        options.headless = false;
        if (!app.init(options) || !nxrt::android_gfx::check_guest_nvn(app, &error)) {
            std::fprintf(stderr, "FAIL: production guest NVN: %s %s\n", app.error.c_str(), error.c_str());
            return 1;
        }
        app.shutdown();
        if (nxrt::nvn::backend_installed() || nxrt::nvn::backend_can_present()) {
            std::fputs("FAIL: NVN readiness survived backend teardown\n", stderr);
            return 1;
        }
        std::printf("PASS: NVN backend generation %d\n", generation);
    }
    if (!nxrt::android_gfx::detach_window(&error)) return 1;
    std::array<uint8_t, 16> compressed{}, output{};
    compressed[0] = 0x7f;
    a2b_input format{A2B_BC3_UNORM, 4, 4, 4, 4};
    a2b_format returned = A2B_ASTC_UNORM;
    if (a2b_transcode(&format, compressed.data(), compressed.size(), nullptr, &returned, output.data(), output.size(), nullptr) != A2B_OK ||
        returned != format.format || output != compressed) {
        std::fputs("FAIL: native BC passthrough changed compressed data or its format\n", stderr);
        return 1;
    }
    format.format = A2B_ASTC_UNORM;
    output.fill(0x55);
    if (a2b_transcode(&format, compressed.data(), compressed.size(), nullptr, &returned, output.data(), output.size(), nullptr) != A2B_ERR_UNSUPPORTED ||
        !std::all_of(output.begin(), output.end(), [](uint8_t value) { return value == 0x55; })) {
        std::fputs("FAIL: unavailable CPU ASTC transcoder fabricated successful texture output\n", stderr);
        return 1;
    }
    std::puts("PASS: native BC passthrough; unavailable CPU ASTC rejected without writing fabricated pixels");
    std::puts("PASS: real NVN bootstrap/entrypoints/command replay/clear/swapchain/readback; game shader compatibility NOT established");
}
