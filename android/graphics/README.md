# Asset-free Android NVN graphics slice

This target ports the existing runtime `gfx::Device`, `gfx::Renderer`,
`nvn::be::MaskClear` and `nvn::be::PresentPass` to an Android native window.
It performs actual production NVN utility rendering, swapchain presentation
and complete pixel readback, not a separate Vulkan triangle.

The default app links only that presentation slice. The `--guest-nvn` variant
additionally links the existing production NVN entrypoints, command replay,
texture/pool management, pipelines and POSIX shader-cache reader.
**Neither variant establishes game graphics boot.**
Neither a live swapchain nor these proofs may enable the GSV/graphics-boot bypass.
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
**Guest NVN readiness: false**. Home/resume, the surface-recreation button
and the Activity-recreation button
exercise actual Activity/SurfaceView teardown and reconstruction while retaining
the production Device and Renderer. The status exposes Device/Renderer creation
counts separately from swapchain creations and successful presents.

For the full production backend build:

```sh
python android/graphics/build_apk.py \
  --sdk /path/to/Android/Sdk \
  --ndk /path/to/Android/Sdk/ndk/28.1.13356709 \
  --abi arm64-v8a --guest-nvn
```

Its separate output is
`android/build/graphics-guest-apk-arm64-v8a/pokopia-graphics-guest-arm64-v8a-debug.apk`.
It uses the same asset-free package. It exercises real NVN bootstrap/typed
AArch64 ABI entrypoints, repeated CPU-to-GPU buffer copies, GPU buffer clears
and CPU writeback, acquire/release event atomics, command replay, a full-screen
clear, actual swapchain presentation and exact full-image readback.
Only internal renderer utility SPIR-V is used. It configures its own private
asset-free shader/pipeline-cache directory; no game-cache search is needed.
The fixed-height status panel avoids status/surface resize feedback.

### Retained-lifecycle emulator check

After building `--abi x86_64 --guest-nvn`, explicitly select an owned software
emulator and its dedicated non-default ADB server:

```sh
python android/graphics/run_lifecycle_proof.py \
  --sdk /path/to/Android/Sdk --serial emulator-5580 --adb-port 5163 \
  --output android/build/retained-lifecycle-proof
```

The runner refuses phones/non-x86_64 targets, installs only this asset-free APK,
checks real Home/resume, nineteen actual SurfaceView replacements and
`Activity.recreate()`, then force-stops only `org.pokopia.graphics`.
Every stage requires fresh verified NVN pixels/presents with exactly one Device
and Renderer; logs and an emulator screenshot go into the selected output.
The presentation command buffer is reused and its completed handles finalized,
so repeated surface replacement cannot exhaust the fixture's bump-allocated
command pool. Activity resume queries actual window focus: Android can preserve
an already-focused window without delivering another focus-change callback.
This is component execution on a software x86_64 emulator, not ARM64 device
execution, translated game shaders, a game frame or gameplay.

Verified on the owned API 34 x86_64 SwiftShader emulator: Device/Renderer
creation counts stayed `1/1` while successful presents and swapchain creations
advanced from `1/1` to `39/39`. Both the slice and guest-NVN ARM64 APKs also
cross-linked and passed signing/16 KiB package-alignment checks. The host
software-Vulkan oracle separately verifies same-Device surface-loss recovery,
unchanged AM GPU-error event state and refusal to recover actual device loss.

## Native integration contract

Link `nxrt_android_graphics`; include `platform_window.h` and `nxrt/gfx.h`.
Its standalone build includes the Android core only if that target does not
already exist. `frame_events.cpp` owns the temporary POSIX frame tick/count/
listener provider; eventual full-core integration must link exactly one
provider. Frame ticks are heartbeats, not proof of successful presentation.
The same graphics adapter records progress heartbeats and real shader backlog,
stores real diagnostic report callbacks and produces
an on-demand registered-thread metadata/report dump; native stack capture and
the Windows freeze watchdog are not implemented or advertised.
On a render/control worker:

1. Call `nxrt::android_gfx::attach_window(live_window, &error)`. It acquires its
   own `ANativeWindow` reference. Null or zero-sized windows fail explicitly.
2. Create the production `gfx::Device` with `headless = 0`, then
   `gfx::Renderer`. Require `swapchain_ready()` and check real present results.
3. Quiesce guest GPU callers and finish their queue. With no acquired renderer
   frame, call `renderer.suspend_surface(&error)`, then `detach_window`. Only WSI
   targets/swapchain/surface are released; the Device, Renderer, frame slots,
   guest GPU resources and Device-scoped error source survive. Attach a new
   drawable native window and call `renderer.resume_surface(&error)` to verify
   retained-queue presentation support and build its fresh swapchain.
   Alternatively, fully destroy Renderer, then Device, then detach. Detachment
   with live Vulkan surfaces is rejected. One Renderer owns a windowed Device.

   For the production frontend/replay, link `nxrt_android_nvn`, then call
   `nvn::install_backend(BackendDesc{...})` with the live Device and Renderer.
   `nvn::backend_can_present()` additionally requires the actual swapchain and
   initialized production present pass. Call it only while owning backend
   lifetime and honoring the surface generation; it is not game readiness.
   Before destroying Renderer/Device, quiesce guest GPU callers, finish their
   queue, finalize guest-owned NVN resources, then call `nvn::shutdown_backend()`.
   Do not link a competing write-watch or texture-codec provider: this target owns
   the explicitly unavailable/native-only adapters.

Surface/lifecycle callbacks in the example JNI controller only publish
retained references and generations; they do not wait for GPU work.
Transitions revoke readiness immediately and stale worker results are ignored.
The worker now suspends/rebinds presentation instead of destroying the graphics
context on pause/focus/surface changes. The guest variant retains its NVN
window/textures/queue and replays/captures a fresh real clear after restoration.
Full buffer/event component checks run once, rather than consuming new fixture
pool storage on every focus change. Device/Renderer creation counts must remain
one while swapchain/present counts advance.

Suspension revokes drawable readiness and never converts a windowed Device to
headless success. `begin_frame()` skips until an explicit successful restoration.
Pending captures are canceled with a warning and without producing pixels or a
file, so stale surface requests do not retain caller-owned output pointers.
Call these APIs on the render/control worker with guest GPU work quiesced;
they are not UI-thread operations. Surface loss can recover on the same Device;
actual device loss or failed submission stays fatal and requires full teardown.
No guest shader/gameplay continuation is established by the owned clear fixture.

`RendererStats::presents_succeeded` counts only `VK_SUCCESS` or
`VK_SUBOPTIMAL_KHR`, not attempted presents. `last_result` exposes the most
recent acquire/submit/present outcome. Failed submission never proceeds to
presentation or waits on its unsignalled fence on a later frame.
The NVN queue also latches native submission/recording/wait failures:
`nvnQueueGetError` reports `GPU_ERROR_UNKNOWN` without inventing console fault
payloads, and incomplete guest sync waits return `FAILED`. A rejected submit
never host-signals the GPU timeline, publishes successful completion or permits
new presentation/readback. Bounded native wait slices let already-waiting guests
observe the failure. Teardown drains real earlier work before freeing resources.
Allocation failure does not masquerade as a physical device-loss event.

`Device::on_device_lost(callback)` returns an opaque `DeviceLossSubscription`.
Retain it while observing that Device; `device_lost()` exposes the sticky loss
snapshot. A late subscriber is notified immediately. Only an observed
`VK_ERROR_DEVICE_LOST` signals listeners, never surface loss, timeout, allocation
failure or unsupported-operation diagnostics. Submission/presentation, frame
fences, NVN timeline waits and Device resource/one-shot/idle paths feed this
source. Callbacks run outside the subscription lock; submission/presentation
also releases the queue lock first. Callbacks must not block, throw or call
Vulkan. Capture owned event state: a callback already in
flight may finish after token reset. Tokens can outlive their Device, but an
embedding must revoke acquisitions and deactivate its adapter before Device
destruction. This source has no guest-kernel dependency; the embedding owns
guest event delivery and process/reset isolation.

An embedding using AM may include `gpu_error_events.h` and construct
`android_gfx::GpuErrorEvents` after its Device. It installs the process-wide
AM application-functions 130 source: fresh readable manual-clear kernel events,
initially unsignaled, latched on that Device's actual loss. Destroy the adapter
before the Device. Revoked sources refuse new handles; old handles and
in-flight callbacks cannot signal a replacement Device's events. AM reset
unbinds the source, so a new application must explicitly bind its live Device.
This does not implement GPU-abort delays or `OpenMyGpuErrorHandler`.

## Capability boundary

Device creation requires Vulkan 1.3, dynamic rendering, synchronization2,
`VK_KHR_swapchain` and a graphics+compute queue that supports the actual
Android surface. Production format/usage selection still applies.
Windows display/HDR capture, Streamline/DLSS, FFX, SDL and ImGui are not linked
into this target; forced HDR fails explicitly. PNG helpers are explicitly
unavailable, but raw pixel readback works. POSIX frame pacing and real frame
tracing replace their Windows-only counterparts; Windows stall-stack
sampling is explicitly unavailable.
The POSIX soak/hitch monitor records actual frame times and registered gauges.
Unavailable Windows process/handle/GUI counters are omitted, not synthesized.

These are not full game requirements. The shader-pack reader/writer now uses
real POSIX descriptors, concurrent `pread`, `fsync`, atomic replacement and
zstd on Android. There is no implicit Android shader-cache directory: callers
must set `[nvn] shader_cache` / `NXRT_NVN_SHADER_CACHE`.
Windows guard-page write-watch is explicitly unavailable. Existing untracked
shadow pools copy on every use and write GPU changes back to guest memory;
the full probe checks repeated CPU modifications and real GPU writeback.
Each shadow page retains the previous writeback dependency when another
submission records a write to that page. Copying fresh CPU data waits for and
retires the older GPU result first; retiring it must not clear the newer write.
The probe also chains partial writes and copies on one page across submissions.
The shadow completion worker restarts after backend teardown/reconstruction.
Unsafe asynchronous texture preparation and texture-edit fault probing remain
unavailable; synchronous preparation is retained.
The Windows CPU ASTC decoder/BC7 encoder is not ported. Its adapter rejects
transcoding explicitly; existing native ASTC and BC passthrough remain available
only when the device/format supports them.
Game shader translation is an existing offline pipeline; this proof uses
only the renderer's committed internal utility SPIR-V, not a game shader cache.
Shader int64, geometry, fragment interlock, BC/ASTC and external-host-memory
support must be assessed against the actual game operations. Optional
feature bits or a successful device creation alone are not game readiness.

`nvnDeviceGetInteger` preserves guest ABI/layout values (including 64 KiB pool
pages and 256-byte guest uniform alignment), but clamps hardware limits to
the initialized backend and replay implementation. Queries work before a
guest `NVNdevice` exists, provided the host backend has already initialized.
Without that backend hardware capabilities are zero, not console defaults.
NVN2 version/compiler constants remain NVN2 values. Vertex replay, integer-input
shader variants, monolithic/GPL pipeline keys and input descriptions support
all 32 NVN2 slots; queries remain capped to the actual physical device limits.
Draws needing unavailable native locations/bindings are explicitly rejected.
Old prewarm records have a different recorded key size and are rejected/rebuilt.

The separate host `pokopia_vertex32_nvn_probe` uses `glslangValidator` on PATH
(required only when building that target) to compile two owned GLSL
fixtures. Its real NVN draw verifies distinct marker values in streams0..30,
with geometry only in binding31, then checks magenta triangle and black
background readback. The fragment fixture also consumes the real driver c0
buffer (its point-size value and zero tail) and a bound64KiB uniform with distinct
nonzero first/last words. Reflection must select the actual driver/uniform replay
paths; green instead of magenta exposes missing/misbound/truncated constants.
The oracle disables asynchronous shader deferral so a
not-yet-compiled pipeline cannot masquerade as a vertex-data failure.
It requires a software ICD exposing32 native inputs and a full64KiB uniform range.
Both backend generations passed actual uniform reads and pixel checks on the
SDK software ICD. Synthetic SPIR-V is
installed only into the test program object: this does not prove Maxwell
translation, game shader-cache ingestion or a rendered game frame.
The ordinary `pokopia_guest_nvn_probe` retains its smaller-device/SwiftShader
coverage without the GLSL compiler or a 32-native-input requirement.
It also runs on the SDK SwiftShader ICD: its headless surface fixes the actual
output to1280x720 despite a64x48 guest texture, so capture checks use the real
renderer extent rather than pretending the guest requested size is the surface
size. Both software drivers pass real replay/presentation/readback across two
backend lifetimes.

The Vulkan1.3 Device enables `VK_KHR_maintenance5` and its feature only when
available. Its A1B5G5R5/A8 format enums are otherwise excluded before native
capability queries, image creation and image/buffer-view creation (including
the raw sparse-image path). Returning zero capabilities is explicit
unavailability, not a substitute texture conversion. The SwiftShader oracle
checks the absent-feature branch and zero native image-query count; the other
software ICD exercises the enabled-feature branch. This removes the prior
`VUID-vkGetPhysicalDeviceFormatProperties-format-parameter` errors without
claiming unsupported formats work.

Descriptor limits conservatively budget five graphics stages and three
internal uniform buffers. Each shader still needs per-program validation.

Min/max filtering, DrawTexture, conservative/advanced/coverage raster modes,
viewport swizzle, passthrough geometry, programmable sample locations and
the NVN debug layer report unsupported. Generic sparse-packaged-texture and
zero-from-unmapped-page guarantees also remain unavailable: the existing
per-format sparse path does not establish those blanket guarantees.
Unobservable console L2 capacity is not invented. ASTC support requires native
ASTC or an initialized CPU transcoder with supported BC output; Android has
no such CPU transcoder. Stencil8 requires sampled/attachment format support.
The translated driver-constant path still requires a fixed64KiB uniform range;
a smaller Vulkan uniform range emits an explicit shader-path error, even
though a clear/present proof can pass. None of these corrections opens the
game graphics-boot gate. The owned host shader check does not establish phone
execution, Maxwell translation or compatibility of actual game shaders.
The host controls FIFO/Immediate presentation; the guest present-interval
setter currently only stores metadata, so its maximum interval reports zero.

On POSIX both NVN lookup routes return null, with diagnostics, for known but
unimplemented entrypoints as well as unknown names. Legacy `unknown=stub`
cannot enable logging-success placeholders. Direct calls to preinstalled
unimplemented HLE thunks trap. Registered implementations, including NVN2-only
extra names, remain callable. This checks registration availability, not
every operation inside a registered function: unsupported replay still needs
the caller's existing failure sink. Nonempty separate texture/sampler binds
now use that same unsupported-operation counter/report immediately, including
single zero-handle binds; zero-count bulk binds remain genuine no-ops.
Windows retains its legacy shell lookup policy.

## Software-only host check

```sh
cmake -S android/graphics -B android/build/graphics-host -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=Release
cmake --build android/build/graphics-host \
  --target pokopia_graphics_probe pokopia_nvn_device_caps_tests -j 2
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

The actual NVN replay check additionally requires an explicitly isolated
asset-free cache directory:

```sh
cmake --build android/build/graphics-host --target pokopia_guest_nvn_probe -j 2
mkdir -p android/build/graphics-host/empty-shader-cache
cd android/build/graphics-host
VK_DRIVER_FILES=/explicit/path/to/software/lvp_icd.json \
NXRT_NVN_SHADER_CACHE="$PWD/empty-shader-cache" NXRT_NVN_POOL_IMPORT=off \
  ./pokopia_guest_nvn_probe
```

It repeats full backend initialization/teardown twice, with validation.
It reuses the upstream NVN application fixture; asynchronous capture pointers
remain alive until queue completion, and fixture-owned command handles,
command buffers, windows, textures, pools and synchronization objects are
finalized before graphics teardown. It never calls its game-corpus helpers.
NVN2-specific guest ABI coverage, actual game shaders, phone/Adreno behavior,
private-app integration and first game frame remain unverified.
