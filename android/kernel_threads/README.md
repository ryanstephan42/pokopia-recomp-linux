# NDK kernel worker and synchronization backend

This asset-free component builds the **actual** runtime `thread.cpp`, `handles.cpp` and `kernel_sync.cpp`.
Linux/Android use pthread workers, mutexes and condition variables; Windows retains CreateThread, SRW locks and
Windows condition variables. The guest wait-queue algorithms, result codes, handle ownership, CPU context and TLS
initialization are shared. This is not a standalone `std::thread` demonstration or a full runtime port.

The test starts real `kernel::KThread` objects via `thread_create`/`thread_start`. One runs a handwritten AArch64 fixture
lifted by `nxrecomp`: it enters the real `wait_for_address`, wakes via `signal_to_address`, computes 42, then signals its
thread waitable by returning. The driver uses `wait_synchronization` and `thread_join` to observe completion.

Other focused cases check poll/repeated join, closing a guest handle while a worker is alive, reset/reaping of that
closed-handle worker, monotonic timeout, a blocked hook that signals without holding the kernel lock, pending and blocked
`cancel_synchronization`, and a second lifted entry whose `thread_exit` must not return to its next instruction.
Dispatcher assertions verify current-context/diagnostic TLS, initialized static TLS, zero TLS BSS and the TPIDR link.
Existing Windows tests and oracles are retained.

## Build and run

Use the host Python environment from the generator proof (`recomp/requirements.txt`):

```sh
cmake -S android/kernel_threads -B android/build/threads-host -G Ninja \
  -DCMAKE_CXX_COMPILER=clang++ -DNX_PYTHON="$PWD/recomp/build/portable-venv/bin/python"
cmake --build android/build/threads-host -j 2
ctest --test-dir android/build/threads-host --output-on-failure

cmake -S android/kernel_threads -B android/build/threads-arm64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static \
  -DNX_PYTHON="$PWD/recomp/build/portable-venv/bin/python"
cmake --build android/build/threads-arm64 -j 2
```

For CPU/syscall emulation only, configure another Android directory with the same flags plus
`-DCMAKE_EXE_LINKER_FLAGS=-static`, build, then run:

```sh
timeout 30 qemu-aarch64-static -cpu cortex-a53 <static-build>/pokopia_kernel_threads
```

Verified with host Clang 23 and NDK r28b/API26: host CTest and a focused AddressSanitizer/leak check pass, Android ARM64 executable links, and the static
NDK/Bionic executable passes under QEMU including explicit thread exit and cancellation. This is **not Android OS,
app, device or gameplay execution**. No device or APK is involved.

## Deliberate boundaries

- The fixture supplies a bounded bump pool for kernel TLS, a fixed synthetic module TLS template, a generated-module
  dispatcher, diagnostic-context TLS and stderr logging. Optional gauge registration is disabled in this test shell.
  These seams are explicitly test-only; the production memory mapper, module loader, Windows diagnostics and dispatcher
  are not ported or substituted in the actual runtime. No guest-memory source is changed by this work.
- `main_thread_adopt` logs an error and returns 0 on Linux/Android. Console affinity and priority changes log errors and
  return false. Workers explicitly warn that they use default host scheduling. Priority ordering **within the existing
  kernel wait queues** remains intact, but host CPU scheduling/boosting is not emulated.
- The POSIX join timeout bounds guest dispatch work. After completion, native `pthread_join` must drain native TLS and
  destructor cleanup without a deadline: Bionic has no timed pthread join. Concurrent join callers can likewise wait for
  that native drain. Arbitrarily blocking host TLS destructors are therefore outside the timeout guarantee.
- `thread_exit` unregisters diagnostics, marks the kernel thread exited, releases its keepalive and calls `pthread_exit`.
  Glibc may use forced unwinding; Bionic has different native exit cleanup. Do not rely on Windows SEH/APCs, portable
  unwinding of arbitrary host RAII frames, or catching all exceptions around this exit. The lifted explicit-exit fixture
  passes on both tested libc paths; general guest C++ exception/catch-resume integration is not covered.
- `cancel_synchronization` cancels a current/next `wait_synchronization`, **not** pthread execution or address/mutex waits.
  No asynchronous cancellation, thread suspension, APC injection or forced thread termination is introduced.
- Reset requires a quiescent caller and no external host waiters. It joins threads by their objects, even when their guest
  handles were closed; it refuses to clear kernel state if a worker fails to finish. Reset from an active guest worker is
  rejected. Like the existing Windows code, created-but-unstarted threads are allowed to be forgotten.
- Non-Windows waits use `steady_clock`, not the Windows deterministic virtual-tick tooling. Host stack size follows
  `[threads] host_stack_mb`; the pre-existing unused `ThreadParams::host_stack_bytes` override is not added here.
- The full `runtime/CMakeLists.txt` still deliberately rejects non-Windows targets. Use this isolated build seam;
  Android main-thread/lifecycle integration, real memory mapping, diagnostics, service dispatch and scheduling remain.

Windows OS operations stay on the original conditional paths, with only lock/CV calls routed through thin host wrappers.
The configured Windows SDK cache was unavailable, so no Windows compile/run check was performed; Windows runtime
behavior is not re-proven by the NDK fixture.
