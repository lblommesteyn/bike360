# Give your safety loop its own CPU core on QNX 8.0

You have one loop that must never be late, such as an alarm, a motor controller or a watchdog, and other software on the same machine that can misbehave. This tutorial shows how to:

1. reserve a CPU core for the critical process,
2. cap a noisy process with a CPU budget,
3. start the critical process from the boot image,
4. prove it with a kernel trace, and
5. lock the noisy process out with least privilege, and test that the kernel enforces it.

Everything here runs on the free QNX Everywhere SDP 8.0 with a QEMU x86_64 target. It comes from building [Bike360](https://github.com/lblommesteyn/bike360), where we measured every step. Numbers below are from that project: QNX 8.0 in QEMU with KVM, 4 vCPUs, on Windows/WSL2.

**You need:** QNX SDP 8.0 installed (QNX Everywhere license), a Linux host or WSL2 with QEMU (KVM if available), and about an hour.

## 1. Build a 4-CPU QEMU image

```sh
source ~/qnx800/qnxsdp-env.sh
mkdir ~/qnxvm && cd ~/qnxvm
mkqnximage --type=qemu --arch=x86_64
```

`mkqnximage` creates `local/snippets/` for your customizations and `output/` with the image. Give the VM at least 2 CPUs; we used 4 so one can be reserved and three remain for everything else. If you run QEMU yourself, pass `-smp 4` (add `-enable-kvm -cpu host` when `/dev/kvm` is available; your user needs to be in the `kvm` group).

Cross-compile with the x86_64 variant:

```sh
qcc -Vgcc_ntox86_64 -O2 -o myapp myapp.c -lsocket -lm
```

## 2. Pin the critical process to one CPU

QNX controls CPU placement with a **runmask** per thread. `ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, buf)` sets both the thread's runmask and the inherit mask that threads and children created later will get. The buffer layout is defined in `<sys/neutrino.h>`:

```
int      size;                 /* exactly RMSK_SIZE(_syspage_ptr->num_cpu) */
unsigned runmask[size];
unsigned inherit_mask[size];
```

The header comment says `size` "must be the precise value", so compute it from the system page:

```c
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>

/* Pin the calling thread, and anything it creates later, to the CPUs in mask. */
static int pin_to(unsigned mask) {
    int sz = RMSK_SIZE(_syspage_ptr->num_cpu);   /* 1 for up to 32 CPUs */
    int buf[1 + 2 * 8] = {0};
    if (sz > 8) sz = 8;
    buf[0] = sz;
    unsigned *run = (unsigned *)(buf + 1), *inherit = run + sz;
    run[0] = mask;
    inherit[0] = mask;
    if (ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, buf) == -1) {
        fprintf(stderr, "runmask 0x%x: %s\n", mask, strerror(errno));
        return -1;
    }
    return 0;
}

int main(void) {
    int last = _syspage_ptr->num_cpu - 1;
    pin_to(1u << last);          /* the safety loop gets the last CPU */
    /* ... your loop ... */
}
```

Run the critical loop at a real-time priority as well, for example `SCHED_FIFO` 40 with `pthread_setschedparam`.

## 3. The gotcha: QNX 8.0 runmasks must match a scheduler cluster

The obvious next step is to keep everything else off the reserved CPU by giving it the mask of all the other CPUs (`0x7` for CPUs 0 to 2 on a 4-CPU VM). On QNX 8.0 that failed for us:

```
runmask 0x7: Invalid argument
```

Both `_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT` and the simpler `_NTO_TCTL_RUNMASK` returned `EINVAL` for `0x7`, while a single-CPU mask such as `0x8` worked. QNX 8.0 schedules in **clusters**, and a runmask has to match a defined cluster. On our default image the clusters that worked were each single CPU and all CPUs together. A 3-CPU mask is neither.

**What we did:** pin every non-critical process to a single CPU from the remaining set, spread by pid:

```c
#include <unistd.h>

/* Everything that is not the safety loop goes on one of CPUs 0 .. last-1. */
static int pin_noncritical(void) {
    int last = _syspage_ptr->num_cpu - 1;
    return pin_to(1u << (getpid() % last));
}
```

With this, nothing we start ever lands on the reserved CPU. If you need a multi-CPU group for the non-critical side, the QNX 8.0 documentation on scheduler clusters describes defining your own at startup. We did not try that, so check the docs for the exact syntax.

## 4. Cap a noisy process with SCHED_SPORADIC

Pinning protects the reserved CPU. A budget protects everything else from a runaway process, such as a UI stuck in a loop. With `SCHED_SPORADIC` a thread runs at its normal priority until it has used its budget within the replenishment period, then drops to a low priority until the budget comes back:

```c
#include <pthread.h>
#include <sched.h>
#include <string.h>

/* 15 ms of CPU every 100 ms at priority 12, then priority 1 until replenished. */
static int cap_this_thread(void) {
    struct sched_param p;
    memset(&p, 0, sizeof p);
    p.sched_priority = 12;
    p.sched_ss_low_priority = 1;
    p.sched_ss_max_repl = 8;
    p.sched_ss_repl_period.tv_sec = 0;
    p.sched_ss_repl_period.tv_nsec = 100 * 1000000L;
    p.sched_ss_init_budget.tv_sec = 0;
    p.sched_ss_init_budget.tv_nsec = 15 * 1000000L;
    return pthread_setschedparam(pthread_self(), SCHED_SPORADIC, &p);
}
```

`pthread_setschedparam` returns an error number instead of setting `errno`, so check its return value.

## 5. Start the critical process from the boot image

Processes launched from the normal startup scripts start after filesystems and networking are up. In our VM that meant the alarm was armed **2.88 s** after the kernel started. To start earlier, put the binary in the boot image (IFS) and launch it from the IFS startup script.

`local/snippets/ifs_files.custom` adds files to the IFS (they appear under `/proc/boot`):

```
[uid=0 gid=0 perms=755] myapp=/home/you/myapp/build/myapp
```

`local/snippets/ifs_start.custom` runs from the IFS startup script, before the main startup script:

```
display_msg "---> safety loop (boot image)"
myapp --log /data/var/myapp/events.jsonl &
```

Rebuild with `mkqnximage --build` and boot. Two things to check:

- **Libraries.** A dynamically linked binary needs its libraries in the IFS. Ours needed `libc.so.6`, `libm.so.3`, `libsocket.so.4` and `libgcc_s.so.1`, which the default IFS already contained. Check yours with `ntox86_64-readelf -d myapp | grep NEEDED` and compare against `output/build/ifs.build`. (`-static` was not an option for us because the SDP has no `libsocket.a`.)
- **Nothing else is up yet.** There is no network stack and no `/data` this early. Don't exit when `socket()`, `bind()` or `fopen()` fails: run the critical loop anyway and retry the optional parts every few hundred milliseconds.

To measure it, read `CLOCK_MONOTONIC` when your loop starts. On QNX it counts from kernel start:

```c
struct timespec ts;
clock_gettime(CLOCK_MONOTONIC, &ts);
printf("armed %.3f s after boot\n", ts.tv_sec + ts.tv_nsec / 1e9);
```

Ours went from 2.88 s to **0.93 to 0.97 s** across several boots.

## 6. Prove it with a kernel trace

QNX 8.0's default QEMU image uses the instrumented kernel (`procnto-smp-instr`) and includes `tracelogger`. Start some load, then record 3 seconds in wide mode:

```sh
tracelogger -w -s 3 -f /data/var/storm.kev
```

Copy the `.kev` to the host and decode it with the SDP's `traceprinter`:

```sh
traceprinter -f storm.kev > storm.txt
```

Each scheduling event names the CPU, process and thread:

```
t:0x1ca625b6f2 CPU:01 THREAD          :THRUNNING          pid:569365 tid:1 priority:10 policy:2
t:0x1ca62af461 CPU:00 THREAD          :THREADY            pid:565251 tid:6 priority:10 policy:2
```

- `THRUNNING` on `CPU:n` means that thread started running on CPU n. The next `THRUNNING` on the same CPU ends that slice. Summing slices per process per CPU gives CPU share.
- `THREADY` means the thread became ready to run. The gap between a thread's `THREADY` and its next `THRUNNING` is how long it waited for a CPU.
- `pid:1` with priority 0 is the idle thread. Process names come from `PROCCREATE_NAME` events, and the header line `TRACE_CYCLES_PER_SEC` converts timestamps to seconds.

Our script that does this, and picks the busiest 100 ms window for a per-CPU timeline, is `tools/kev_timeline.py` in the Bike360 repo.

**What we measured** during a 3 s storm with 8 CPU-burning processes:

| | Result |
|---|---|
| Storm time on the reserved CPU 3 | 0.0% |
| Storm time on CPUs 0 to 2 | 98 to 100% |
| Safety loop wake-ups | 5,841 |
| Ready to running: p50 / p99 / max | 0.2 µs / 11.2 µs / 97.2 µs |
| Worst loop delay under the storm (measured by the loop itself) | 2.6 to 3.8 ms |

For comparison, the same code on macOS (no CPU reservation, default priority) had a worst loop delay of 12.1 ms under the same storm. These numbers come from a VM, so some of the QNX delay is the hypervisor's. Expect tighter results on real hardware.

## 7. Lock the noisy process out (least privilege)

A CPU reservation stops the noisy process from *starving* the critical one. It doesn't stop it from *attacking* it: a root process can still write the critical process's memory, signal it, or raise its own priority. QNX 8 lets a process give up those powers for good.

**Do the privileged setup first, then drop.** Map shared memory, set the budget, bind sockets, and only then become an ordinary user and lock the abilities you'll never need again:

```c
#include <sys/procmgr.h>
#include <unistd.h>

#define DENY (PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK)

int drop_privileges(uid_t uid, gid_t gid) {
    if (setgid(gid) || setuid(uid)) return -1;          /* setuid first: it needs the SETUID ability */
    return procmgr_ability(0,
        DENY | PROCMGR_AID_PRIORITY, DENY | PROCMGR_AID_SIGNAL, DENY | PROCMGR_AID_PATHSPACE,
        DENY | PROCMGR_AID_MEM_PHYS, DENY | PROCMGR_AID_IO, DENY | PROCMGR_AID_INTERRUPT,
        DENY | PROCMGR_AID_SETUID, DENY | PROCMGR_AID_SETGID,
        DENY | PROCMGR_AID_SPAWN_SETUID, DENY | PROCMGR_AID_SPAWN_SETGID,
        PROCMGR_AID_EOL) == EOK ? 0 : -1;
}
```

`PROCMGR_AOP_LOCK` makes the denial permanent, for this process and anything it spawns. The critical process can do the same with the abilities *it* doesn't need after start-up (`FORK`, `SPAWN`, `SETUID`, `PATHSPACE`...), even though it stays root.

**Give the critical state its own object.** Put what the critical process publishes in a separate shared-memory object, created by root with mode 0644. Only the critical process opens it `O_RDWR`; everyone else maps it `PROT_READ`. A read-only mapping of a read-only open can't be `mprotect`ed to writable.

**Test it, don't assume it.** Right after dropping, try each forbidden action and expect the kernel to refuse:

| Attempt | Expect |
|---|---|
| `shm_open(critical, O_RDWR)` | `EPERM` / `EACCES` |
| `mprotect()` the read-only mapping to `PROT_WRITE` | `EACCES` |
| `pthread_setschedparam(..., SCHED_FIFO, 41)` (above the critical loop) | `EPERM` |
| `kill(critical_pid, 0)` | `EPERM` |
| `setuid(0)` | `EPERM` |
| `ThreadCtl(_NTO_TCTL_IO, 0)` | `EPERM` |

**The gotcha we hit:** on the first run, the FIFO 41 check *succeeded*. Denying `PROCMGR_AID_PRIORITY` only covers priorities above the system's limit for unprivileged threads, which is 63 by default. Lower that limit with the kernel's `-P` option in the boot image:

```sh
mkqnximage --build --proc="procnto-smp-instr -P20"
```

Now no unprivileged thread can use a priority above 20, and all six checks are refused. In Bike360 the dashboard runs this self-test at every start and shows "6 of 6 refused" on its System screen; see `qnx/sandbox.c`.

## Recap

- One CPU for the critical loop: `ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT)` with a single-CPU mask.
- Everything else on single CPUs from the rest, because QNX 8.0 runmasks must match a cluster.
- `SCHED_SPORADIC` budgets for anything that might run away.
- Start from the IFS and tolerate missing network and disk.
- `tracelogger` plus `traceprinter` to show it worked.
- Drop to an ordinary user, deny and lock abilities with `procmgr_ability()`, cap unprivileged priorities with `procnto -P`, and test the sandbox from inside it.
