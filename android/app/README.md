# Installable synthetic Android runtime-core proof

This asset-free debug APK runs a real `nxrecomp`-generated module from its Activity, through JNI, against the unchanged
upstream HIPC decoder and the experimental `nxrt_android_core` target. It is not a game port, service-manager implementation or graphics demo. It needs no permissions,
game data, keys, firmware, network access or external storage.

The handwritten AArch64 guest builds the existing independent `tipc_request` fixture in guest-visible memory:
type 17, two raw words, service name `set:sys`. The **production ELF loader** maps the built-in synthetic ELF at
`0x7100000000`, protects its segments and reads its real PT_TLS template. The real NxModule registry registers its
lifted functions; `thread_create` initializes TLS from that template and `thread_start` enters the real dispatcher.
The guest saves its frame on the selected guest stack and calls a named synthetic HLE callback through production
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

## Physical-phone startup diagnosis and selected layout

Native USB checks use Samsung SM-S947U / QTI SM8850, Android 17/API37, 4 KiB app pages and enforcing SELinux
(`untrusted_app_34`). The v0.3 APK established that the default 4 GiB stack at `0x7c00000000` intersects Scudo.
The v0.4 APK checks the mandatory fixed windows first, instead of treating a tiny heap as full-layout compatibility.
It maps the real synthetic module at `0x7100000000` through the production loader, then tries to hold the full
12 GiB heap and 8 GiB alias VA windows, the remote region and a 64 KiB SDK-base reservation alongside the complete
selected stack/kernel regions. Those capacity reservations are uncommitted VA, not that much physical RAM.
After a successful check, the heap/alias capacity reservations are released and the actual memfd probe heap is
still only **64 KiB**. Replacement mappings remain exact/non-clobbering: a race fails explicitly.

**The mandatory heap window fails on the phone**, before selection: `[0x7800000000,0x7b00000000)` overlaps ART's
`[anon:dalvik-linear-alloc shadow map]` / `[anon:dalvik-LinearAlloc]` at `0x7a40000000..0x7ac0000000`, plus the
app's native-library mappings. Three distinct app processes and Activity recreation all return `EEXIST`.
Alias capacity, selected stack/kernel, loader linking, memfd creation and guest work are not reached on the phone.
Native JNI execution and initial ELF mapping succeed; this is neither guest boot nor a RAM/SELinux denial.

Failure logs now include the requested address/length and at most 16 relevant own-process overlapping VMAs
(range, permissions, offset, basename/anonymous label only), never memory bytes or a general maps dump.
App page size/domain are collected before initialization so failures preserve that evidence; per-app UID/category
identifiers are omitted. The Activity uses explicit black-on-white, scrollable text so diagnostics remain visible
under the phone's theme. It removes the action bar and applies system-bar/cutout insets explicitly: the phone user
confirmed the earlier report was partly hidden under the header, and the final foreground screenshot shows the failure
and app page/domain text. No phone display settings or hardware-rendering policy is changed.

`mem::layout()` is the single published stack/kernel layout. POSIX first tries the defaults, otherwise reserves
complete 4 GiB regions in actual own-process holes inside the supported guest VA, below the fixed windows.
Non-replacing mmap arbitrates snapshot races, with bounded retries; partial initialization rolls back without
publishing a layout. Internal reservations are distinct from application-requested exact mappings.
Allocator bounds, SVC stack reporting/validation, map exclusions and pointer consumers use the selected layout.
It remains stable until shutdown; Windows retains its defaults and Ctx ABI is unchanged.

Forced-collision selection, exhaustion/rollback, exact-map refusal and cleanup/reinitialization pass on the host,
as does the integrated guest boot. **Selected-layout execution is not phone-validated**, because the mandatory heap
preflight fails first. Windows-only SVC/game consumers are migrated but not part of the Android core build.
Changing internal regions cannot repair an occupied fixed heap window. Stop at this architecture limit:
no heap relocation, smaller required capacities, address translation, ASLR/Scudo changes or destructive fixed mappings.
