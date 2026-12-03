# POSIX/Android audio component

This target compiles the existing `audio.cpp` (`audren:u`, `aud:u`), `audio_out.cpp`,
sink/paced/WAV implementations, and the actual 135-file scalar audren server/DSP
tree. It does not replace the renderer with a tone generator. Windows device
enumeration and XAudio2 remain Windows-only and are not linked here.

Android `auto` selects AAudio (NDK, API 26+, no additional dependency). PCM16,
sample rate and channel count must negotiate exactly; otherwise `open` and service
Start fail. An unavailable device never becomes a successful null sink. Explicit
`null` and `paced` are available for offline tests.

The callback only consumes a preallocated 120 ms SPSC PCM ring, writes silence on
starvation, and updates lock-free counters. Producer/control operations are
serialized; callbacks never allocate, log, lock, open/close devices, or call
services. Low-latency shared output is requested, with a two-burst device buffer
when the platform permits it. The device's actual queue/counters and monotonic
timestamp are exposed in `SinkStats` and the existing periodic stats report.
Software starvation episodes and OS xruns are reported separately.

Pause uses AAudio's asynchronous request plus a bounded state wait outside the
callback. Failure closes the stream rather than leaving playback running.
Disconnect callbacks only mark the device unavailable. Reopen or a subsequent
active lifecycle notification recovers on the control thread, with a new queue
generation. Audout replays unreleased guest buffers after recovery instead of
claiming lost PCM played. A recovery may repeat part of an unreleased buffer.

## Runtime integration

The common core/app owner must:

1. Add this directory with `add_subdirectory`; set `NXRT_AUDIO_TESTS=OFF` for APK
   builds. Link the final JNI/executable target with both libraries, resolving
   their existing service/IPC static references, for example:

   ```cmake
   target_link_libraries(your_final_target PRIVATE
     "$<LINK_GROUP:RESCAN,nxrt_android_audio,nxrt_android_core>")
   ```

   The audio target exports runtime/recompiler includes, threads and Android
   `aaudio`. Its source list is in this directory's CMakeLists; no Windows audio
   sources belong in the Android core list.
2. Call `nxrt::services::register_audio()` alongside production service
   registration. It also registers `audout:u`/`audin:u` and `aud:u` command 2's
   renderer-manager path. Registration/reset hooks are public in `nxrt/services.h`.
3. Before guest entry, set `nxrt::audio::set_host_active(false)`. Forward host
   resume/pause/focus policy using `set_host_active(resumed && focused)` alongside
   `services::amctl::set_host_state`. Audio need not depend on surface presence.
   The existing renderer worker and audout clocks freeze while inactive; they do
   not advance guest playback, release buffers, or synthesize frame events.
   No device callback invokes these lifecycle hooks.
4. On teardown, stop guest callers/close their service sessions, call
   `services::audio_reset()` (explicitly disposes the manager and joins workers),
   then `audio::shutdown()` to deactivate and close output. Reinitialize lifecycle
   state explicitly before another guest run.

## Explicit limits

- One active output producer on POSIX/Android. Concurrent renderer/audout streams
  fail Start until a proper multi-stream host mixer exists; PCM is not silently
  interleaved as if mixed. AAudio also rejects incompatible simultaneous formats.
- Audio capture has no backend/Android permission flow: OpenAudioIn returns
  module 153 / description 513 (NotImplemented), not fabricated captured silence.
  All three input-device enumeration commands return an empty list.
- Device system/input/output event queries (IAudioDevice 4/11/12) and device
  notification commands 15–17 return NotImplemented: there is no Android route
  event producer. Real renderer-frame and audout-release events are unchanged.
- Manual-execution opens, and CPU/manual configurations passed to ordinary
  opens or work-buffer queries, fail at the manager IPC boundary before renderer
  allocations/asserts.
- Virtual-device gain is fixed at unity: valid-device gain queries return 1.0,
  unity setters succeed, and other gain changes return NotImplemented. Unknown
  or unoffered device names return DeviceNotFound. Audout stream gain is actually
  applied to subsequent bounded PCM submissions; only finite gains in [0,1] are
  accepted. Already queued PCM retains its previous gain.
- Output names and channel counts are the configured **virtual Switch model**,
  not Android routing/device telemetry. Revision-aware device opens validate the
  HIPC revision at byte 0 (aruid at byte 8), accepting only supported REV/REv
  revisions 1–15; malformed or unsupported revisions fail without an object.
- Renderer revisions 1–15 retain the existing DSP/layout support. REV16/native
  voice-layout extensions are **not implemented** and return UnsupportedRevision.
- This is offline/build evidence, not proof of audible output on hardware or of
  game compatibility. No device discovery, ADB, emulator or private assets are
  needed by these checks.

## Protocol provenance

Only public source was consulted, through GitHub APIs at
[`0x2593/Eden-NS2@f3f422e349b236ccf84577eb8218d33ff1f36003`](https://github.com/0x2593/Eden-NS2/tree/f3f422e349b236ccf84577eb8218d33ff1f36003):

- `src/core/hle/service/audio/audio.cpp`: `aud:u` HIPC commands 0/1/2 return
  input/output/renderer managers.
- `src/audio_core/common/feature_support.h` and
  `src/audio_core/renderer/behavior/{behavior_info,info_updater}.cpp`: the native
  update tag is `REv?` (bit 21), whereas initialization may use `REV?`. Match
  validated revision **numbers**, not whole magics.
- `src/core/hle/service/audio/audio_device.cpp`: device-service context, not an
  implementation source for this target.
- `src/core/hle/service/audio/audio_renderer_manager.cpp`: revision-aware device
  opening takes revision first, followed by the aligned applet-resource user ID.

These are protocol observations only. No Eden implementation, structure or
comments were copied. The existing runtime's Ryujinx-derived renderer retains
its existing provenance. New POSIX lifecycle and AAudio code is independent.

The fail-explicit device/control restrictions, corrected device-open argument
layout and applied audout gain are POSIX-only. Windows retains its existing
device/event/control defaults and legacy capture model; no Windows audio backend
was rewritten or device-tested here.

## Asset-free verification

```sh
cmake -S android/audio -B android/build/audio-host -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=clang++
cmake --build android/build/audio-host -j4
ctest --test-dir android/build/audio-host --output-on-failure

cmake -S android/audio -B android/build/audio-arm64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=/home/r/Android/Sdk/ndk/28.1.13356709/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DCMAKE_BUILD_TYPE=Release
cmake --build android/build/audio-arm64 -j4
```

The host suite runs existing decode/mix/effect/update tests, the real threaded
renderer (including pause/resume and teardown while paused), real service handlers,
and bounded audout partial submission/recovery/release checks. A separate
test-only AAudio C-API boundary exercises the **production sink implementation**
with controlled format negotiation, callback delivery, xruns, timestamps,
disconnect, pause failure and callbacks during close. It is not a real-device
test and is never linked into Android.

The offline replay executes actual PCM16 source, volume, mix and device-sink
commands through `HostAudioDevice` and the WAV tee, comparing all 96,000 output
samples against independently constructed expected PCM. It writes one second of
48 kHz stereo to the build directory's `synthetic-audren.wav`:

- PCM FNV-1a-64: `cfff818ae4ecc67d`
- Full WAV SHA-256: `6d35aab9b27b0b8318e6c33f7de391f8d3d371a8e4fbba0833d3b28bf4d44903`

All generated binaries, WAV and build logs stay under ignored `android/build/audio-*`.
