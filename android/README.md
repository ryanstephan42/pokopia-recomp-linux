# Native Android component experiment

This directory contains an asset-free **runtime component proof** and a
[combined installable synthetic APK](app/README.md), not an Android game port.
The [NDK kernel worker proof](kernel_threads/README.md) separately exercises the real thread/wait/signal/join APIs.
The component probe compiles the existing `runtime/src/ipc/hipc.cpp` unchanged: the Horizon
IPC wire encoder/decoder used by the runtime. It does not use Wine, proprietary
assets, generated game code, or a substitute hello-world implementation.

The probe checks every existing independent fixture in
`runtime/tests/data/hipc_vectors.h`: decoded fields, byte-for-byte encoding,
every truncated input prefix, undersized output, and a descriptor address outside
the guest wire format's range. Descriptor addresses are treated as numbers, never
dereferenced. The Windows-only runtime build is deliberately not enabled or
silently stubbed out.

## Build and run

Use an existing Android NDK installation. No system configuration changes,
SDK licence acceptance, downloads, device installation, or device access are
performed automatically. Build output stays in ignored `build/` directories.

```sh
cmake -S android -B android/build/arm64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
  -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release
cmake --build android/build/arm64 --target pokopia_hipc_probe
file android/build/arm64/pokopia_hipc_probe
```

Only after explicitly selecting an authorized device, substitute its serial below.
This pushes one executable to a dedicated scratch directory; it does not touch
game installations or saves. A successful cross-build is **not** device execution.

```sh
adb -s SERIAL shell mkdir -p /data/local/tmp/pokopia-component
adb -s SERIAL push android/build/arm64/pokopia_hipc_probe /data/local/tmp/pokopia-component/
adb -s SERIAL shell chmod 700 /data/local/tmp/pokopia-component/pokopia_hipc_probe
adb -s SERIAL shell /data/local/tmp/pokopia-component/pokopia_hipc_probe
```

The same source can be checked on the Linux development host:

```sh
cmake -S android -B android/build/host -G Ninja \
  -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release
cmake --build android/build/host
ctest --test-dir android/build/host --output-on-failure
```

For an asset-free CPU execution check without a phone, build a second executable
against the NDK's static Bionic libraries and run it using an existing QEMU:

```sh
cmake -S android -B android/build/arm64-static -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
  -DANDROID_STL=c++_static -DCMAKE_EXE_LINKER_FLAGS=-static \
  -DCMAKE_BUILD_TYPE=Release
cmake --build android/build/arm64-static
qemu-aarch64-static android/build/arm64-static/pokopia_hipc_probe
```

This is **Linux user-mode CPU/syscall emulation**, not an Android OS, emulator,
Activity or phone. It cannot validate Android lifecycle, SELinux, system linker,
GPU drivers or app sandbox behavior. Keep the normal dynamically linked Android
build as the device deployment candidate.

Verified on 2026-12-01: host Clang 23 build and CTest passed; NDK r28b
(28.1.13356709) built both Android ARM64 variants; the static Android executable
passed all 19 fixtures under QEMU user mode. The normal executable requests
`/system/bin/linker64`, depends on Android `libc.so`, `libm.so` and `libdl.so`,
and has 16 KiB-aligned ELF load segments. No device was selected or accessed.

## Remaining boundaries

| Area | Source evidence and required work |
|---|---|
| Runtime host | `runtime/CMakeLists.txt` rejects non-Windows builds and links `psapi`; Windows headers/APIs occur throughout the runtime. This target isolates one portable source, not a port of `nxrt`. |
| Guest memory | `runtime/src/mem/memory.cpp` uses `VirtualAlloc`, section views and aliases. An Android mapping implementation must preserve identity-mapped guest pointers, alias coherence and permissions, including devices with 16 KiB pages. |
| Threads and diagnostics | A pthread worker and shared kernel wait-queue backend now has an isolated NDK proof. Main-thread adoption, console scheduling, crash capture/profiling and full runtime lifecycle remain unported; see `kernel_threads/README.md`. |
| Graphics | `runtime/src/gfx/vk_device.cpp` requires Vulkan 1.3, dynamic rendering and synchronization2. `runtime/cmake/gfx_deps.cmake` defines `VK_USE_PLATFORM_WIN32_KHR`. Android surface/lifecycle support and mobile-driver compatibility are unproven. No graphics code is compiled here. |
| Input | Existing SDL3 platform/input logic needs Android Activity/window focus, suspend/resume, controller and touchscreen integration; touch mappings are not established. |
| Audio/media | `runtime/src/services/audio_xaudio2.cpp` uses XAudio2/COM, while media paths include Windows Media Foundation. Android sinks/decoders are not implemented. |
| Packaging | The separate synthetic app now has an Activity, JNI bridge and signed debug APK, but no game-data import, full runtime lifecycle or game packaging. This component executable itself is not an app. |
| Generator | The separate synthetic app consumes a lifted fixture and invokes this upstream codec. This component probe alone does not consume generated modules; neither proves that lifted game code works on ARM64. |

Milestones remain separate: toolchain cross-build; Android app boot; graphics
initialization; real saved-world gameplay. None follows merely from a HIPC
component result. Device model/SoC, Android version, RAM and driver information
are needed before planning graphics/device validation or making performance claims.
