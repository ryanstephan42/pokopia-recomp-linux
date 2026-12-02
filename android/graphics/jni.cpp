// SPDX-License-Identifier: GPL-3.0-or-later
#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>

#include <condition_variable>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

#include "platform_window.h"
#include "slice.h"

namespace {
constexpr const char* tag = "PokopiaGraphics";

class Controller {
public:
    Controller() : worker_([this] { run(); }) {}
    ~Controller() {
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
            changed_.notify_one();
        }
        worker_.join();
        if (requested_) ANativeWindow_release(requested_);
    }

    // Takes the caller's ANativeWindow_fromSurface reference; never waits for GPU work.
    void surface(ANativeWindow* window) {
        std::lock_guard lock(mutex_);
        if (requested_) ANativeWindow_release(requested_);
        requested_ = window;
        changed_locked();
    }

    void active(bool active) {
        std::lock_guard lock(mutex_);
        if (active_ == active) return;
        active_ = active;
        changed_locked();
    }

    std::string status() {
        std::lock_guard lock(mutex_);
        return status_;
    }

private:
    void changed_locked() {
        ++generation_;
        status_ = "NOT_READY: surface/lifecycle transition\nGuest NVN readiness: false";
        changed_.notify_one();
    }

    void publish(uint64_t generation, const std::string& message, bool failure = false) {
        std::lock_guard lock(mutex_);
        if (generation_ != generation) return;
        status_ = message;
        __android_log_write(failure ? ANDROID_LOG_ERROR : ANDROID_LOG_INFO, tag, message.c_str());
    }

    void run() {
        std::unique_ptr<nxrt::gfx::Device> device;
        std::unique_ptr<nxrt::gfx::Renderer> renderer;
        uint64_t handled = 0;
        for (;;) {
            ANativeWindow* window = nullptr;
            bool active = false;
            uint64_t generation;
            {
                std::unique_lock lock(mutex_);
                changed_.wait(lock, [&] { return stop_ || generation_ != handled; });
                if (stop_) break;
                generation = handled = generation_;
                active = active_;
                window = requested_;
                if (window) ANativeWindow_acquire(window);
            }
            renderer.reset();
            device.reset();
            std::string error;
            if (!nxrt::android_gfx::detach_window(&error)) {
                if (window) ANativeWindow_release(window);
                publish(generation, "FAIL: native surface teardown: " + error, true);
                continue;
            }
            if (!window || !active) {
                if (window) ANativeWindow_release(window);
                publish(generation, "PAUSED: no active drawable surface\nGuest NVN readiness: false");
                continue;
            }
            const bool attached = nxrt::android_gfx::attach_window(window, &error);
            ANativeWindow_release(window);
            if (!attached) {
                publish(generation, "FAIL: native window: " + error, true);
                continue;
            }
            nxrt::gfx::DeviceDesc description;
            description.app_name = "Pokopia NVN asset-free graphics slice";
            description.headless = 0;
            description.validation = 0;
            device = nxrt::gfx::Device::create(description, &error);
            if (!device) {
                publish(generation, "FAIL: production Vulkan device: " + error, true);
                continue;
            }
            nxrt::gfx::RendererDesc rendering;
            rendering.present_mode = nxrt::gfx::PresentMode::Fifo;
            renderer = nxrt::gfx::Renderer::create(*device, rendering, &error);
            if (!renderer || !renderer->swapchain_ready()) {
                publish(generation, "FAIL: production Android swapchain: " + error, true);
                continue;
            }
            if (!nxrt::android_gfx::check_nvn_presentation(*device, *renderer, &error)) {
                publish(generation, "FAIL: production NVN presentation slice: " + error, true);
                continue;
            }
            const auto& features = device->features();
            std::ostringstream report;
            report << "PASS: ANDROID_NVN_PRESENT_SLICE generation=" << generation
                   << "\nGPU: " << device->gpu().name
                   << "\nSwapchain: " << renderer->extent().width << 'x' << renderer->extent().height
                   << " successful_presents=" << renderer->stats().presents_succeeded
                   << "\nProduction NVN masked clear, scissor, flip and readback: exact"
                   << "\nASTC=" << features.astc_ldr << " BC=" << features.bc
                   << " int64=" << features.shader_int64 << " geometry=" << features.geometry_shader
                   << "\ninterlock=" << features.fragment_shader_interlock
                   << " external_host_memory=" << features.external_memory_host
                   << "\nGuest NVN entrypoints/replay/game shader cache: not linked"
                   << "\nGuest NVN readiness: false";
            publish(generation, report.str());
        }
        renderer.reset();
        device.reset();
        std::string error;
        nxrt::android_gfx::detach_window(&error);
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    ANativeWindow* requested_ = nullptr;
    bool active_ = false, stop_ = false;
    uint64_t generation_ = 0;
    std::string status_ = "WAITING: Android native surface\nGuest NVN readiness: false";
    std::thread worker_;
};

Controller& controller() {
    static Controller instance;
    return instance;
}
}  // namespace

extern "C" JNIEXPORT void JNICALL
Java_org_pokopia_graphics_MainActivity_publishSurface(JNIEnv* env, jclass, jobject surface) {
    ANativeWindow* window = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
    if (surface && !window) {
        __android_log_write(ANDROID_LOG_ERROR, tag, "FAIL: ANativeWindow_fromSurface returned null");
    }
    controller().surface(window);
}

extern "C" JNIEXPORT void JNICALL
Java_org_pokopia_graphics_MainActivity_publishActive(JNIEnv*, jclass, jboolean active) {
    controller().active(active == JNI_TRUE);
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_pokopia_graphics_MainActivity_pollStatus(JNIEnv* env, jclass) {
    return env->NewStringUTF(controller().status().c_str());
}
