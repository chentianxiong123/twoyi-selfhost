# Binder business-communication verification for the Android 13 Twoyi guest

**2026-12-15 update.** The separate [guest test](#guest-test) passed registration,
remote lookup, synchronous reply and a death callback on Debian/QEMU. It uses
Android 13's own `libbinder_ndk.so` in the M5 slice. Sections 1–7 below document
the older raw kernel probe only.

**Status: independent diagnostic (Debian/QEMU + host), 2026-12-14. Result: a real
Binder device is absent in every diagnostic environment tried, so the full
register/query/transaction/death chain cannot be completed here. Nothing is
faked: each step stops at the first real errno and says so.**

This task is deliberately independent of the main line. It reads the guest
image read-only, builds a small self-written ARM64 binder probe, and records
exactly how far it gets. It does not run the guest's servicemanager, does not
touch the phone, and does not use Waydroid, proot, ptrace, any upstream
binary, or any existing loader.

## 1. What the guest image actually contains

From `system/build.prop` + `system/etc/init/hw/init.twoyi.rc` + the extracted
tree itself (`~/twoyi-work/extract/ios/erofs_out`, Debian; read-only):

- No `/dev/binder`, no `/dev/vndbinder` anywhere in the image. There is no
  binderfs mount directive either.
- `init.twoyi.rc` creates two **empty directories**:
  `mkdir /dev/hwbinder` and `mkdir /dev/vbinder` (both `0711`).
- One service: `service twoyi-binder-manager /system/bin/servicemanager
  /dev/vbinder` (`disabled`, `oneshot`, `user/group system`). The argument is
  a *directory*, not a device node.
- The ready gate is a *property*: `wait_for_prop servicemanager.ready true`.
  In the M5 diagnostic run the log said `Wait for property
  'servicemanager.ready=true' took 266ms` — but the servicemanager back-end
  underneath was a unix-socket emulation (see §3), not a kernel binder
  device. **Property-ready ≠ binder-ready** is the central distinction of
  this task.
- `system/lib64/libbinder.so` (849,944 B) is a guest-customized build:
  `DT_NEEDED` = liblog/libcutils/libutils/libc++/libc/libm/libdl, SONAME
  `libbinder.so`. Extra strings compared with stock exist:
  `VBINDER`, `/dev/vbinder`, `/data/anr/vbinder-trace-%u.bin`,
  `ro.twoyi.vbinder_trace`, and the two-log-line personality:
  `guest functional profile: Binder backing has no FUTURE_WRITE guarantee`,
  `guest functional profile: FUTURE_WRITE is not required by memfd probe`.
  The companion `servicemanager` binary adds
  `twoyi servicemanager: explicit no-MAC UID/PID profile`.
- `libbinder_ndk.so` (90,296 B) and `libbinderdebug.so` (101,408 B) exist as
  stock companions.

### Evidence boundary — what is proven from the image

- **Proven (image bytes/strings)**: service name, binary, argv `/dev/vbinder`,
  the mkdir lines, the presence and size of the binder libraries, and the
  vbinder strings above.
- **Not proven by static reading**: how the guest's `libbinder`/`servicemanager`
  turn `open("/dev/vbinder")` into a usable binder. `libbinder.so` and
  `servicemanager` are closed binaries; the M5 QEMU trace (§3) is the only
  behavioural evidence, and it shows unix sockets. The exact wire format on
  `bcs`/`bis` is **undeciphered here** and is listed as an open question.

## 2. The probe: `diagnostic/binder_probe.c`

A self-written, static ARM64 binary speaking raw kernel binder protocol
(no libbinder link, no Android framework). Steps:

1. `open(path, O_RDWR|O_CLOEXEC)` — path is a CLI argument.
2. `BINDER_VERSION` ioctl; requires protocol version 8 (`BINDER13_VERSION`).
3. `mmap(1 MiB, PROT_READ, MAP_PRIVATE)` — prints `BINDER13_MMAP_OK`.
4. `--consts` mode prints the ABI constants and struct sizes for ABI checks;
   `_Static_assert` pins `binder_write_read=48`, `binder_transaction_data=64`,
   `flat_binder_object=24`.
5. `open-only` mode (default): one client transaction to handle 0, code 7,
   value 41, and dumps the `BR_*` reply if any arrives.
6. `full` mode: `BINDER_SET_CONTEXT_MGR_EXT` (falling back to the legacy
   `BINDER_SET_CONTEXT_MGR` while recording both errnos), `BC_ENTER_LOOPER`,
   then fork: child opens a second fd, `BC_REQUEST_DEATH_NOTIFICATION` on
   handle 0 (cookie `0xDEAD001`), transacts code 7 / value 41; parent serves
   incoming `BR_TRANSACTION`s with value+1 replies and exits → child should
   observe `BR_DEAD_BINDER` with cookie `0xDEAD001` and print
   `BINDER13_CHILD_DEATH_NOTIFIED`.

The probe never claims success on a failed step: each failure prints the
stage marker, the errno, and (for ioctls) the request number, then exits
non-zero (3 = open, 4 = version, 5 = version mismatch, 6 = mmap, 7 = setctx).

## 3. Runs (all recorded; see `evidence/` logs)

### 3.1 ABI check — PASSES

`binder_probe --consts` (ARM64 under qemu-user) compared against a native
compile of the host kernel UAPI (`linux/android/binder.h`, linux-headers
`6.12.95+deb13-common`):

```
BINDER13_ABI WRITE_READ=0xc0306201 VERSION=0xc0046209 SETCTX=0x40046207
  SETCTX_EXT=0x4018620d TRANSACTION=0x40406300 REPLY=0x80407203
  BR_DEAD_BINDER=0x8008720f
BINDER13_ABI_SIZES wwr=48 txn=64 fbo=24 ver=4
ABI_MATCH=yes
```

Note `SETCTX_EXT = 0x4018620d = 1075339789` — exactly the number the M5
servicemanager ioctl was rejected with (`VBINDER binder ioctl unknown:
:1075339789`). The probe's numbers are the kernel's numbers.

### 3.2 Host view, amd64 (Debian bare Linux) — FAILS at open

```
BINDER13_OPEN path=/dev/binder      mode=open-only
BINDER13_OPEN_FAIL errno=2            (ENOENT)
BINDER13_OPEN path=/dev/vndbinder   mode=open-only
BINDER13_OPEN_FAIL errno=2
BINDER13_OPEN path=/dev/hwbinder    mode=open-only
BINDER13_OPEN_FAIL errno=2
BINDER13_OPEN path=/dev/vbinder     mode=open-only
BINDER13_OPEN_FAIL errno=2
BINDER13_OPEN path=/dev/binderfs/binder mode=open-only
BINDER13_OPEN_FAIL errno=2
BINDER13_OPEN path=/dev/anbox-binder   mode=open-only
BINDER13_OPEN_FAIL errno=13            (EACCES)
BINDER13_OPEN path=/dev/anbox-hwbinder mode=open-only
BINDER13_OPEN_FAIL errno=13
BINDER13_OPEN path=/dev/anbox-vndbinder mode=open-only
BINDER13_OPEN_FAIL errno=13
```

The host kernel has `binder_linux` loaded with devices
`anbox-binder,anbox-vndbinder,anbox-hwbinder` (Waydroid's nodes, `0600 root`).
The probe runs as uid 1000 and cannot open them. Root may open them; that is
the host's Waydroid instance, which this task explicitly does not use, and
even if opened it would only prove the **host** kernel binder, not the
guest's vbinder. No transaction was attempted against them.

### 3.3 Guest view — FAILS at open (EISDIR)

Directly opening the paths inside the extracted guest image:

```
$ qemu-aarch64 /tmp/binder_probe.arm64 $EROFS/dev/vbinder open-only
BINDER13_OPEN path=/home/a1/.../erofs_out/dev/vbinder mode=open-only
BINDER13_OPEN_FAIL errno=21        (EISDIR)

$ qemu-aarch64 /tmp/binder_probe.arm64 $EROFS/dev/hwbinder open-only
BINDER13_OPEN_FAIL errno=21        (EISDIR)
```

In a bwrap-isolated empty `/dev` (mirroring the M5 slice's `--dev /dev`):

```
/dev/binder    errno=2  (ENOENT)
/dev/vndbinder errno=2
/dev/hwbinder  errno=2
/dev/vbinder   errno=2
```

So even with a binder systemd the guest view has **no device at all**: the
`dev/vbinder` and `dev/hwbinder` entries are empty directories. The guest's
own stack is responsible for creating whatever stands behind them — and in
M5 it created unix sockets (below).

### 3.4 M5 trace evidence (re-read, not re-run by this task)

From `~/twoyi-work/selfhost-research/m5.mEGxkkcV/slice.trace.d/`:

- `servicemanager.9.trace`: `bind(8,"/dev/vbinder/bcs") = 0`,
  `bind(9,"/dev/vbinder/bis") = 0`, both `listen(...,128)`, `fchmodat 0666`,
  `accept4` on both. Traffic on them is `sendmmsg`/`recvmsg` with
  `MSG_NOSIGNAL`, 16–56 byte frames.
- `logdw`: `VBINDER /dev/vbinder running, pid: 9`,
  `guest functional profile: Binder backing has no FUTURE_WRITE
  guarantee`, `VBINDER binder ioctl unknown: :1075339789` (= SETCTX_EXT).
  So the guest servicemanager **rejected the kernel binder ioctl** and fell
  back to its socket pair. `servicemanager.ready=true` was still published —
  a property was set, but no kernel binder transaction ever happened.
- `app_process64.21.trace` loads `libbinder.so` and `libbinder_ndk.so`.
  There is no recorded `BR_*`/`BC_*` kernel transaction anywhere in the
  slice.

Conclusion on the main line: the M5 run proves the **property** path and the
unix-socket fallback; it does not prove any `:binder` kernel transaction.

### 3.5 What did NOT pass anywhere

| Step | Result |
|---|---|
| open a binder device | PASS only for completeness in `--consts`-adjacent cases; FAILS everywhere real (ENOENT/EACCES/EISDIR) |
| BINDER_VERSION | NOT REACHED (open fails first) |
| mmap | NOT REACHED |
| register (BINDER_SET_CONTEXT_MGR_EXT) | NOT REACHED; guest's own servicemanager rejects this ioctl with ENOTTY in M5 |
| query service | NOT REACHED |
| cross-process transaction | NOT REACHED |
| return value / death notify | NOT REACHED |

### 3.6 Prior art re-checked (not used as proof)

`docs/a0-tools/android81_binder_probe.c` (8.1 probe) wraps
`virtual_binder_open`/`virtual_binder_ioctl`/`virtual_binder_mmap` — providers
that do not exist on this host. Its recorded output
`VBINDER_OPEN_VERSION_MMAP_OK` is evidence that an 8.1 virtual binder answered
open+version+mmap under a driver that was installed at the time. It is **not**
evidence about the 13 guest: the 13 image contains no vbinder driver, and the
probe here deliberately does not link those symbols.

## 4. Interpretation (what this means for the route)

1. **The 13 guest's binder is not a kernel binder.** It is a framework-level
   emulation over unix sockets (`/dev/vbinder/bcs` + `bis`) with the binder
   protocol re-implemented in `libbinder.so`, plus two custom log lines and
   an explicit trace file (`/data/anr/vbinder-trace-%u.bin`,
   `ro.twoyi.vbinder_trace`). The kernel ioctl is rejected by design
   ("ioctl unknown").
2. **For our own loader-based route**, a real binder device must exist in the
   guest's `/dev` before any stock `libbinder` code can work — or the vbinder
   socket pair must be provided and the guest `libbinder` must speak to it.
   The M5 evidence suggests the second is the guest's intended design.
3. **On the phone**, the host kernel provides `/dev/binderfs/binder` (stock
   Android). The guest image ships no such node, so *our* layer would have to
   route `libbinder`'s opens of its chosen path to a real device, or stand up
   the vbinder socket service ourselves. That decision belongs to the main
   line; this task only proves the environment lacks the device today.
4. **QEMU caveat** (mandatory): QEMU user mode forwards guest syscalls to the
   host kernel; a QEMU "pass" would only have proved the host binder, not
   the phone. Conversely the failures above are real failures of *this*
   environment. Nothing here is evidence the problem is solved on a phone.

## 5. Reproduction

```sh
# 本机 (Linux + qemu-user + aarch64 gcc + bwrap):
cd /home/a1/twoyi-selfhost
aarch64-linux-gnu-gcc-14 -O2 -static -Wall -Wextra -Wno-comment \
  -o /tmp/binder_probe.arm64 binder13/diagnostic/binder_probe.c
gcc -O2 -Wall -Wextra -o /tmp/uapi_check binder13/tools/uapi_check.c
/tmp/uapi_check

# Full sweep (per-machine qemu path differences are auto-detected):
EROFS=/home/a1/twoyi-work/extract/ios/erofs_out \
  sh binder13/tools/repro.sh | tee binder13/evidence/$(date +%F)-binder-probe.log

# Direct guest-view checks (Debian):
ssh debian 'E=$HOME/twoyi-work/extract/ios/erofs_out
Q=$HOME/twoyi-work/tools/qemu-user-10.0.13/qemu-aarch64
$Q /home/a1/binder_probe.arm64 $E/dev/vbinder open-only
$Q /home/a1/binder_probe.arm64 $E/dev/hwbinder open-only'
```

Env knobs: `PREBUILT` (skip ARM build), `X86PREBUILT`, `QEMU=...`,
`SRC=...`, `UAPI_SRC=...`, `EROFS=...`, `BINDER13_WORK=...`.

## 6. Unresolved questions (open, not silently assumed)

1. **vbinder wire format.** What exactly flows on `bcs`/`bis`? The M5 trace
   shows `sendmmsg` batches of tiny frames and a 56-byte `sendto` payload.
   Decoding it needs dynamic capture against a running guest, which this
   task did not do (no loader, no guest run). The trace file
   `/data/anr/vbinder-trace-%u.bin` (when `ro.twoyi.vbinder_trace` is on)
   is the natural next artefact to capture.
2. **Who creates the sockets at boot?** The trace only shows servicemanager
   binding them. Whether an earlier guest binary (or host driver) creates
   the directory entries in the real product is unknown from static strings.
3. **Real phone behaviour.** Nothing here runs on the phone. On a stock
   Android 13 phone `/dev/binderfs/binder` exists and is a kernel binder
   device; whether the guest `libbinder` would accept it (it selects
   `/dev/vbinder` first) is untested. `/data`-only experiments would be
   needed, under a separate authorization.
4. **Death notification semantics.** The probe's `full` mode implements
   `BC_REQUEST_DEATH_NOTIFICATION` → `BR_DEAD_BINDER` against a kernel device.
   Against the guest's unix-socket emulation the equivalent is a
   socket-close/EOF event — unverified either way (see 1).
5. **Multithreaded transaction pool.** The guest `libbinder` expects a
   thread pool (`ProcessState thread pool max count is %zu...` string).
   Untouched by this probe; matters for anything beyond the single-transaction
   check.

## 7. Evidence boundary summary

- **Proven**: guest image has no binder device nodes; `init` creates empty
  `/dev/vbinder` + `/dev/hwbinder` dirs; `libbinder.so` is customized and
  falls back to unix sockets; the M5 servicemanager rejects
  `BINDER_SET_CONTEXT_MGR_EXT` and still sets `servicemanager.ready`.
- **Proven (probe)**: self-built ARM64 binary, ABI constants identical to
  the host kernel UAPI, `SETCTX_EXT=1075339789` matches M5's rejected ioctl.
- **Proven (negative)**: no register/query/transaction/death step completed
  anywhere in this task. Exit codes and errnos are printed, never masked.
- **Not proven**: vbinder protocol on the wire; phone-side behaviour;
  anything requiring a running guest.

## Guest test

`diagnostic/vbinder_launch.c` runs inside the disposable bwrap environment. It
starts two extra ARM64 processes and execs the normal M5 init command. The
probe waits for the guest servicemanager, then uses the guest platform exports
from `libbinder_ndk.so`. Each process opened that library, found `/dev/vbinder`
and connected to Unix sockets. The server registered `selfhost.vbinder.echo`.
The client required a remote object, subscribed to death, sent an integer and
checked the returned server PID and XOR result. A second one-way request made
the test server exit. PASS requires the client's `AIBinder_DeathRecipient`
callback. A ready property alone cannot pass the test.

From the repository root, use the variables and prepared 892-entry replay from
[the M5 instructions](../docs/2026-12-15-m5-system-server.md). The launcher is
a static x86_64 Linux executable. The probe is an Android ARM64 PIE.

```bash
cc -static -O2 -Wall -Wextra -Werror binder13/diagnostic/vbinder_launch.c -o "$build13/vbinder-launch"
"$cc13" "${flags13[@]}" binder13/diagnostic/vbinder_probe.c -lbinder_ndk -ldl -o "$build13/vbinder-probe"
scp "$build13"/vbinder-{launch,probe} "debian:$run13/"
ssh debian "cd $run13 && python3 trace_guest13_init.py replay shim binder.trace --ids init.so --qemu-zygote zygote.so --capture-logdw --cpu cortex-a76 --seconds 12 --vbinder-probe vbinder-launch vbinder-probe"
ssh debian "grep -E '^client pid=[0-9]+ death callback received PASS$' $run13/binder.trace.d/vbinder"
```

The outer capture normally times out with 124. Check the PASS line separately.
The recorded run also enabled the M5 display and Vulkan diagnostics. Debian
`~/twoyi-work/selfhost-research/display13.BJEehL66/binder.trace.d/vbinder`
(SHA-256 `cd7bcc7396bf58bc764ff8e5b822922a8aafdc36aa7a2895a50721c39e81892e`)
contained the following output.

```text
client pid=4 started
server pid=3 started
server pid=3 registered selfhost.vbinder.echo
server pid=3 received=1193042
client pid=4 remote=3 sent=1193042 reply=1192257
server pid=3 exit requested
client pid=4 death callback received PASS
```

Both probe processes used the same namespace UID. Cross-UID policy, FD transfer,
other Android services and phone operation remain untested. This uses the image's
existing transport. It does not implement a replacement vbinder backend.
