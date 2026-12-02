# Asset-free Android NVN graphics slice

This target ports the existing runtime `gfx::Device`, `gfx::Renderer`,
`nvn::be::MaskClear` and `nvn::be::PresentPass` to an Android native window.
It performs actual production NVN utility rendering, swapchain presentation
and complete pixel readback, not a separate Vulkan triangle.

**This is not yet a complete NVN backend or game graphics boot.** The guest NVN
entrypoints, command replay and game shader-cache reader are not linked.
Neither a live swapchain nor this proof may enable the GSV/graphics-boot bypass.
No game data, translated game shaders, firmware or keys are used or packaged.

## Build

Use an existing SDK with platform `android-35`, build-tools `35.0.1`, NDK r28b,
Java tools, CMake, Ninja and Python:

```sh
python android/graphics/build_apk.py \
  --sdk /path/to/Android/Sdk \
  --ndk /path/to/Android/Sdk/ndk/28.1.13356709 \
  --abi arm64-v8a
```

The output is
`android/build/graphics-apk-arm64-v8a/pokopia-graphics-arm64-v8a-debug.apk`.
Use `--abi x86_64` for an asset-free software emulator build.
The builder signs and checks the APK and its 16 KiB zip alignment; it never
contacts a device. Native libraries use 16 KiB ELF load alignment.
The package is `org.pokopia.graphics`, min API 26, target API 35, with Vulkan
1.3 declared as required. There are no requested permissions.

The app renders twice and checks every pixel: a partial R/B channel clear
inside a quadrant scissor, preserving G/A, presented in both vertical
orientations. Its status distinguishes successful GPU presentation from
**Guest NVN readiness: false**. Home/resume and the surface-recreation button
exercise actual Activity/SurfaceView teardown and reconstruction.

## Native integration contract

Link `nxrt_android_graphics`; include `platform_window.h` and `nxrt/gfx.h`.
On a render/control worker:

1. Call `nxrt::android_gfx::attach_window(live_window, &error)`. It acquires its
   own `ANativeWindow` reference. Null or zero-sized windows fail explicitly.
2. Create the production `gfx::Device` with `headless = 0`, then
   `gfx::Renderer`. Require `swapchain_ready()` and check real present results.
3. Before replacing/detaching the window, destroy Renderer, then Device,
   then call `detach_window`. Detachment with live Vulkan surfaces is rejected.

Surface/lifecycle callbacks in the example JNI controller only publish
retained references and generations; they do not wait for GPU work.
Transitions revoke readiness immediately and stale worker results are ignored.
The proof recreates the entire graphics context, so it does not yet preserve
guest GPU resources across Activity/surface loss.

`RendererStats::presents_succeeded` counts only `VK_SUCCESS` or
`VK_SUBOPTIMAL_KHR`, not attempted presents. `last_result` exposes the most
recent acquire/submit/present outcome. Failed submission never proceeds to
presentation or waits on its unsignalled fence on a later frame.

## Capability boundary

Device creation requires Vulkan 1.3, dynamic rendering, synchronization2,
`VK_KHR_swapchain` and a graphics+compute queue that supports the actual
Android surface. Production format/usage selection still applies.
Windows display/HDR capture, Streamline/DLSS, FFX, SDL and ImGui are not linked
into this target; forced HDR fails explicitly. PNG helpers are explicitly
unavailable, but raw pixel readback works. POSIX frame pacing and real frame
tracing replace their Windows-only counterparts; Windows stall-stack
sampling is explicitly unavailable.

These are not full game requirements. The remaining production NVN path
includes Windows shader-pack file I/O, write-watch/memory tracking and the
Windows ASTC-to-BC7 codec dependency. Native ASTC can avoid that transcode on
a capable GPU, but unsupported formats must not silently succeed.
Game shader translation is an existing offline pipeline; this proof uses
only the renderer's committed internal utility SPIR-V, not a game shader cache.
Shader int64, geometry, fragment interlock, BC/ASTC and external-host-memory
support must be assessed against the actual game operations. Optional
feature bits or a successful device creation alone are not game readiness.

## Software-only host check

```sh
cmake -S android/graphics -B android/build/graphics-host -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=Release
cmake --build android/build/graphics-host --target pokopia_graphics_probe -j 2
VK_DRIVER_FILES=/explicit/path/to/software/lvp_icd.json \
  ctest --test-dir android/build/graphics-host --output-on-failure
```

Use the software driver's matching library/layer paths if needed.
The probe requires an explicitly selected ICD and uses
`VK_EXT_headless_surface` for a real WSI swapchain, not an offscreen-only
renderer. It checks full-image results, successful presentation, native
surface ownership and teardown/recreation, plus injected submission failure
and surface loss. Enable the available Khronos validation layer through
`VK_LAYER_PATH`. `NXRT_PROF_TRACE=/path/to/frame-trace.txt` records the real
production frame trace. No desktop display or hardware GPU is required.
