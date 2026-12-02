// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform_window.h"
#include "slice.h"

#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <thread>

#include "nxrt/diag.h"
#include "nxrt/ftrace.h"
#include "nxrt/gauge.h"

namespace {
uint32_t attempted_presents = 0;
VKAPI_ATTR VkResult VKAPI_CALL reject_submit(VkQueue, uint32_t, const VkSubmitInfo2*, VkFence) {
    return VK_ERROR_DEVICE_LOST;
}
VKAPI_ATTR VkResult VKAPI_CALL reject_present(VkQueue, const VkPresentInfoKHR*) {
    ++attempted_presents;
    return VK_ERROR_SURFACE_LOST_KHR;
}
}  // namespace

int main() {
    if (!std::getenv("VK_DRIVER_FILES")) {
        std::fputs("FAIL: explicitly select a software Vulkan ICD with VK_DRIVER_FILES\n", stderr);
        return 1;
    }
    nxrt::ft::start_from_config();
    std::atexit(nxrt::ft::stop);
    nxrt::hitch_start();
    std::atexit(nxrt::hitch_stop);
    nxrt::soak_start();
    std::atexit(nxrt::soak_stop);
    nxrt::ft::mark("android.graphics.begin");
    std::string error;
    nxrt::gfx::DeviceDesc description;
    description.headless = 0;
    description.validation = 1;
    if (nxrt::gfx::Device::create(description, &error)) {
        std::fputs("FAIL: device created without an attached platform surface\n", stderr);
        return 1;
    }
    for (uint32_t width : {64u, 96u}) {
        if (!nxrt::android_gfx::attach_test_surface(width, 48, &error)) return 1;
        auto device = nxrt::gfx::Device::create(description, &error);
        if (!device) {
            std::fprintf(stderr, "FAIL: production Vulkan device: %s\n", error.c_str());
            return 1;
        }
        if (nxrt::android_gfx::detach_window(&error)) {
            std::fputs("FAIL: detached a window with a live Vulkan surface\n", stderr);
            return 1;
        }
        nxrt::gfx::RendererDesc rendering;
        rendering.present_mode = nxrt::gfx::PresentMode::Fifo;
        auto renderer = nxrt::gfx::Renderer::create(*device, rendering, &error);
        if (!renderer || !nxrt::android_gfx::check_nvn_presentation(*device, *renderer, &error)) {
            std::fprintf(stderr, "FAIL: production NVN presentation slice: %s\n", error.c_str());
            return 1;
        }
        const auto validation = device->validation_stats();
        std::printf("PASS: NVN slice %ux48 presents=%llu validation_enabled=%d errors=%llu warnings=%llu\n", width,
                    static_cast<unsigned long long>(renderer->stats().presents_succeeded), device->validation_enabled(),
                    static_cast<unsigned long long>(validation.errors), static_cast<unsigned long long>(validation.warnings));
        if (validation.errors) return 1;
        const auto successful = renderer->stats().presents_succeeded;
        nxrt::gfx::FrameInfo frame;
        if (!renderer->begin_frame(&frame)) return 1;
        const auto submit = vkQueueSubmit2;
        const auto present = vkQueuePresentKHR;
        attempted_presents = 0;
        vkQueuePresentKHR = reject_present;
        if (width == 64) vkQueueSubmit2 = reject_submit;
        renderer->end_frame();
        vkQueueSubmit2 = submit;
        vkQueuePresentKHR = present;
        if (renderer->swapchain_ready() || renderer->stats().presents_succeeded != successful ||
            attempted_presents != (width == 64 ? 0u : 1u)) {
            std::fputs("FAIL: GPU failure produced success/readiness or presented an unsignalled submission\n", stderr);
            return 1;
        }
        std::printf("PASS: injected %s revokes readiness, successful-present counter unchanged\n",
                    width == 64 ? "submit failure" : "surface loss");
        if (width == 64 && renderer->begin_frame(&frame)) {
            std::fputs("FAIL: renderer reused the unsignalled fence after failed submission\n", stderr);
            return 1;
        }
        if (device->validation_stats().errors) return 1;
        renderer.reset();
        device.reset();
        if (!nxrt::android_gfx::detach_window(&error)) return 1;
    }
    nxrt::ft::mark("android.graphics.pass");
    if (nxrt::diag_frame_count() != 4) {
        std::fputs("FAIL: production frame notifications did not count the four verified presents\n", stderr);
        return 1;
    }
    if (nxrt::diag_thread_dump().find("frame times") == std::string::npos) {
        std::fputs("FAIL: registered production frame-time report is missing from diagnostics\n", stderr);
        return 1;
    }
    if (std::getenv("NXRT_DIAG_SOAK_CSV"))
        std::this_thread::sleep_for(std::chrono::milliseconds(550));
    std::puts("PASS: real production NVN masked-clear/presentation, software WSI, readback and surface recreation; guest NVN NOT installed");
    return 0;
}
