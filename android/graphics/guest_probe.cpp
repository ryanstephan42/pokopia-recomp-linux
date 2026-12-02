// SPDX-License-Identifier: GPL-3.0-or-later
#include "guest_scene.h"
#include "platform_window.h"
#include "nvn_app.h"
#include "nvn_gpu_internal.h"
#include "astc2bc7.h"
#include "nxrt/ftrace.h"

#include <array>
#include <cstdlib>

int main() {
    nxrt::nvn::be::gpu::ShadowWriteDependency page;
    page.note(11);
    page.note(12);
    page.note(12);
    if (page.before(12) != 11) {
        std::fputs("FAIL: recording another write erased the unretired shadow-copy dependency\n", stderr);
        return 1;
    }
    page.retire(11);
    if (page.before(12) || page.before(13) != 12) return 1;
    page.note(13);
    if (page.before(13) != 12) return 1;
    page.retire(13);
    page.note(14);
    if (page.before(14) || page.before(15) != 14) return 1;
    std::puts("PASS: shadow dependencies survive same-page writes, duplicate recording and partial retirement");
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
        auto command = app.make_cmdbuf();
        if (!command) return 1;
        auto* cb = command->obj.get();
        auto& api = app.api;
        api.nvnCommandBufferBeginRecording(cb);
        const auto before = nxrt::nvn::backend_stats().unsupported_ops;
        api.nvnCommandBufferBindSeparateTextures(cb, NVN_SHADER_STAGE_VERTEX, 0, 0, nullptr);
        api.nvnCommandBufferBindSeparateSamplers(cb, NVN_SHADER_STAGE_VERTEX, 0, 0, nullptr);
        if (nxrt::nvn::backend_stats().unsupported_ops != before) {
            std::fputs("FAIL: zero-count separate binds reported unsupported work\n", stderr);
            return 1;
        }
        const NVNseparateTextureHandle texture{0x12};
        const NVNseparateSamplerHandle sampler{0x34};
        api.nvnCommandBufferBindSeparateTexture(cb, NVN_SHADER_STAGE_VERTEX, 0, NVNseparateTextureHandle{0});
        api.nvnCommandBufferBindSeparateSampler(cb, NVN_SHADER_STAGE_VERTEX, 0, NVNseparateSamplerHandle{0});
        api.nvnCommandBufferBindSeparateTextures(cb, NVN_SHADER_STAGE_VERTEX, 0, 1, &texture);
        api.nvnCommandBufferBindSeparateSamplers(cb, NVN_SHADER_STAGE_VERTEX, 0, 1, &sampler);
        const std::string unsupported = nxrt::nvn::backend_unsupported_report();
        const char* names[] = {"nvnCommandBufferBindSeparateTexture", "nvnCommandBufferBindSeparateSampler",
                               "nvnCommandBufferBindSeparateTextures", "nvnCommandBufferBindSeparateSamplers"};
        for (const char* name : names)
            if (unsupported.find(std::string(name) + ": 1\n") == std::string::npos) {
                std::fprintf(stderr, "FAIL: missing separate-bind unsupported report for %s\n", name);
                return 1;
            }
        if (nxrt::nvn::backend_stats().unsupported_ops != before + 4 || !app.end_and_submit(*command)) {
            std::fputs("FAIL: separate binds silently succeeded or their rejected recording failed\n", stderr);
            return 1;
        }
        app.finish();
        std::puts("PASS: nonempty separate binds report all four unsupported operations; zero-count binds remain no-ops");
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
