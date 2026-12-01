# Installable synthetic Android runtime-core proof

This asset-free debug APK runs a real `nxrecomp`-generated module from its Activity, through JNI, against the unchanged
upstream HIPC decoder and the experimental `nxrt_android_core` target. It is not a game port, service-manager implementation or graphics demo. It needs no permissions,
game data, keys, firmware, network access or external storage.

The handwritten AArch64 guest builds the existing independent `tipc_request` fixture in guest-visible memory:
type 17, two raw words, service name `set:sys`. The **production ELF loader** maps the built-in synthetic ELF at
`0x7100000000`, protects its segments and reads its real PT_TLS template. The real NxModule registry registers its
lifted functions; `thread_create` initializes TLS from that template and `thread_start` enters the real dispatcher.
The guest saves its frame on the fixed guest stack and calls a named synthetic HLE callback through production
`call_indirect`/HLE dispatch. That callback checks the real diagnostic registry, blocks in `wait_for_address`, wakes
via `signal_to_address`, and calls unchanged `nxrt::hipc::parse`. It is not an OS service implementation.

The resumed **guest code** checks type/name, reads initialized/zero TLS fields to compute 42 and returns `0x600d`.
The driver checks exit through `wait_synchronization`/native join, exact fixture bytes and result 42 through a coherent
**memfd-backed shared heap alias**. Module/function registries, workers and memory mappings are cleaned up afterward.
The host test repeats the boot in one process. No local function-table dispatcher, TLS pool, fake module template,
diagnostic registry or logger is used. The former synthetic SVC bridge is removed from this app.

## Build

Use existing Clang/LLD, CMake/Ninja, Java (tested with OpenJDK 27), Android SDK build-tools **35.0.1**, platform **android-35**
and an Android NDK (tested with r28b). Run the script with host Python containing `recomp/requirements.txt`, for example
the worktree-local venv used by the generator portability check:

```sh
recomp/build/portable-venv/bin/python android/app/build_apk.py \
  --sdk /path/to/Android/Sdk --ndk /path/to/Android/Sdk/ndk/28.1.13356709 \
  --lifter-python "$PWD/recomp/build/portable-venv/bin/python"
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

On 2026-12-01, the integrated host check and migrated kernel regression cases passed. The signed **ARM64-only APK**
installed and launched successfully in a newly isolated Android 14/API 34
Google APIs **x86-64 system emulator**, using its existing `libndk_translation.so` ARM64 native bridge. Activity logs and
visible text both reported real module/stack/TLS mappings, memfd/shared aliases, wait/signal/join, TLS result 42 and guest
`0x600d`. Native app identity was UID 10192 in the `untrusted_app` SELinux domain with 4 KiB pages.
This is Android OS/app execution
through ARM translation, **not native ARM64 hardware or a physical-device test**.

The check used the existing SDK system image, a new worktree-local AVD and app data, a private ADB server/explicit
emulator serial, software graphics and no snapshots. No physical device, existing AVD, PC game setup or GPU process was
used. Build scripts do not create emulators, access devices or install anything automatically.

## Remaining boundaries

The common core compiles actual memory, ELF loader, NxModule registry, dispatch/ABI glue, kernel threads/wait queues,
HIPC, configuration, logger, diagnostic thread registry and gauge registry. Windows retains its existing host behavior.
Generic gauges are extracted from the Windows frame/soak sampler rather than replaced with no-op registrations.
Segment-protection errors now propagate out of loader linking instead of publishing a usable module; the host regression
forces an actual protection failure to cover this path.

POSIX SVC dispatch, unmodeled system-register accesses, unresolved HLE imports and guest traps fail explicitly.
No Windows SEH/APCs, guest EH/catch resume, main-thread adoption, console scheduling, native stack capture, frame/stall
profiler, service routing or full lifecycle are claimed. The fixture has no dynamic imports/relocations, constructors
or unwind tables, so loading/linking a commercial NSO/SDK is not established by this static ELF.

The fixed module/stack/kernel addresses and a 64 KiB memfd heap/alias were exercised under this emulator's app policies.
This does not establish a phone's address-space/SELinux/seccomp compatibility, physical-memory budget, a real 16 KiB
host, executable-memory policy elsewhere or a multi-gigabyte game heap. Independent 4 KiB changes on 16 KiB hosts
still explicitly fail. ELF/APK 16 KiB alignment is not 16 KiB guest-memory compatibility.

No full-game startup, saved-world gameplay, native ARM64 hardware runtime-core boot, GPU rendering, audio or input is established.
The full runtime CMake remains Windows-only; `android/core` is the explicit experimental subset. The prior pool-backed
fixture's ASan result is not claimed for this real fixed-address layout. Stop at this runtime-core app boot milestone.

## Physical-phone startup diagnosis

The v0.3 diagnostic APK was tested natively over authorized USB on Samsung SM-S947U / QTI SM8850,
Android 17/API37, with 4 KiB app pages and enforcing SELinux (`untrusted_app_34`).
The unchanged fixed-layout policy fails reproducibly: the full 4 GiB stack reservation at `0x7c00000000`
overlaps the app's own `[anon:scudo:primary_reserve]` / `[anon:scudo:primary]` mappings. `MAP_FIXED_NOREPLACE`
returns `EEXIST` without clobbering them. No memfd heap, module or worker result was reached on the phone.

Failure logs now include the requested address/length and at most 16 relevant own-process overlapping VMAs
(range, permissions, offset, basename/anonymous label only), never memory bytes or a general maps dump.
App page size/domain are collected before initialization so failures preserve that evidence; per-app UID/category
identifiers are omitted. The Activity uses explicit black-on-white, scrollable text so diagnostics remain visible
under the phone's theme. It removes the action bar and applies system-bar/cutout insets explicitly: the phone user
confirmed the earlier report was partly hidden under the header, and the final foreground screenshot shows the failure
and app page/domain text. No phone display settings or hardware-rendering policy is changed.

This cannot be fixed by privately moving a backend mapping: public `kStackBase`/`kKernelBase` constants define the
address contract, stack `GetInfo` reports them, memory SVCs validate them, and callers commit explicit guest addresses.
The thread creation API accepts a stack pointer and receives allocated TLS pointers, but those local flexibilities
are not a negotiated runtime address-space layout. A follow-up design must replace relevant constant consumers with
a shared runtime layout and reserve full-sized disjoint regions safely within guest address-space constraints,
while preserving module/lifter fixed addresses and heap/alias coherence. Kernel/heap/module conflicts after that are
not yet tested. No magic replacement addresses, reduced reservations, allocator/security changes or destructive
fixed mappings are used. Windows allocation behavior remains unchanged.
