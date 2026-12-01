# Installable synthetic Android CPU + IPC proof

This asset-free debug APK runs a real `nxrecomp`-generated module from its Activity, through JNI, against the unchanged
upstream HIPC decoder. It is not a game port, service-manager implementation or graphics demo. It needs no permissions,
game data, keys, firmware, network access or external storage.

The handwritten AArch64 guest builds the existing independent `tipc_request` fixture in guest-visible memory:
type 17, two raw words, service name `set:sys`. A deliberately synthetic `svc #0x7f` bridge calls
`nxrt::hipc::parse`, returns decoded fields in the guest registers, and resumes the generated guest function.
The **guest code** checks type/name and returns `0x600d`; the host additionally checks one bridge call and exact bytes
against `runtime/tests/data/hipc_vectors.h`. This is HIPC marshalling, not a call to a running Horizon `set:sys` service.
Unexpected instructions or bridge calls fail loudly instead of returning placeholder success.

## Build

Use existing Clang/LLD, CMake/Ninja, Java (tested with OpenJDK 27), Android SDK build-tools **35.0.1**, platform **android-35**
and an Android NDK (tested with r28b). Run the script with host Python containing `recomp/requirements.txt`, for example
the worktree-local venv used by the generator portability check:

```sh
recomp/build/portable-venv/bin/python android/app/build_apk.py \
  --sdk /path/to/Android/Sdk --ndk /path/to/Android/Sdk/ndk/28.1.13356709
```

The script uses SDK tools directly, without Gradle or dependency downloads. All output, including a locally generated
**debug-only signing key**, stays under ignored `android/build/apk/` unless `--build-dir` is supplied.
Do not distribute the keystore. The installable output is `pokopia-synthetic-arm64-debug.apk`.
It contains only the manifest/resources, dex entry point and `lib/arm64-v8a/libpokopia_lifted.so`.
Minimum Android is API 26; target is API 35. Native ELF load segments and uncompressed APK library offsets are 16 KiB
aligned. `apksigner verify` and `zipalign` checks run as part of the build.

The same integration is available as a host test:

```sh
cmake -S android/app -B android/build/lifted-host -G Ninja \
  -DCMAKE_CXX_COMPILER=clang++ -DNX_PYTHON="$PWD/recomp/build/portable-venv/bin/python"
cmake --build android/build/lifted-host -j 2
ctest --test-dir android/build/lifted-host --output-on-failure
```

## Verified boundary

On 2026-12-01, the host test passed and the ARM64 NDK executable also passed QEMU user-mode execution with a Cortex-A53
CPU model. The signed **ARM64-only APK** then installed and launched successfully in a newly isolated Android 14/API 34
Google APIs **x86-64 system emulator**, using its existing `libndk_translation.so` ARM64 native bridge. Activity logs and
visible text both reported the decoded `set:sys` result and guest `0x600d` success. This is Android OS/app execution
through ARM translation, **not native ARM64 hardware or a physical-device test**.

The check used the existing SDK system image, a new worktree-local AVD and app data, a private ADB server/explicit
emulator serial, software graphics and no snapshots. No physical device, existing AVD, PC game setup or GPU process was
used. Build scripts do not create emulators, access devices or install anything automatically.

No full-game startup, saved-world gameplay, native ARM64 device execution, GPU rendering, audio, input, service routing,
guest-address-space mapping or production lifecycle support is established. This combined installable proof is the
stopping point, not a claim that Pokopia runs on Android.
