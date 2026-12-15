# Bike360: the bike alarm that can't crash

**Demo video:** https://youtu.be/47tqxiumK-0  
**Code:** https://github.com/lblommesteyn/bike360  
**Runs on:** QNX SDP 8.0 (QNX Everywhere), x86_64 QEMU target, toolchain `qcc -Vgcc_ntox86_64` (GCC 12.2). Also cross-compiles for aarch64.

## In 30 seconds

A ~$30 rear close-pass alarm for cyclists, built like car safety software on QNX 8.0. A real-time safety core owns the sensor and the buzzer; the phone dashboard is sandboxed and allowed to crash. Measured on QNX:

| | |
|---|---|
| Dashboard crashed 6 times and frozen once on the real hardware, alarm going | safety core never restarted, alarm never stopped |
| Dashboard sandbox: unprivileged user, abilities locked, `procnto -P20` | 6 of 6 attacks on the safety core refused by the kernel |
| Sensor read through QNX's own serial driver (`/dev/ser2`) | frame in to buzzer byte out 92 µs median, 385 µs max |
| CPU storm on every core (kernel trace) | 0.0% of the storm on the safety CPU, worst safety-loop delay 3.4 ms, 0 deadlines missed |
| `kill -9` the safety core 100 times | 100/100 re-armed, 16 ms median, 34 ms worst |
| Alarm change to a `/dev/bike360` client waking up (pulse-driven) | 0.32 ms median |
| Safety core frozen (alive but silent) | supervisor replaces it in 0.32 s (median), 10 of 10 |
| Safety core and supervisor both frozen | hardware watchdog resets the machine; alarm live again in 11 s |
| Armed after kernel start (boot image) | 0.92 s |

**Where to look in 5 minutes:** `qnx/safety.c` (`pulse_loop`), `qnx/sandbox.c`, `qnx/isolation.c`, `qnx/resmgr.c`, `qnx/qnx-image/`, raw data in `docs/results/`, and the QNX system log of a boot in `docs/results/slog2_boot.txt`.

## Clips

**iPhone app on the live QNX stream** (SwiftUI, `ios/`): the radar during a pass, the logged passes, the QNX screen (sandbox 6 of 6, timer-pulse tick, push latency), then a dashboard crash: the app shows "Dashboard restarted in 0.4 s. Safety core never stopped." [Full 47 s recording](https://raw.githubusercontent.com/lblommesteyn/bike360/main/docs/media/ios-app-demo.mp4)

![iPhone app on live QNX data](https://raw.githubusercontent.com/lblommesteyn/bike360/main/docs/img/ios-app.gif)

**Dashboard crash on QNX:** the dashboard process dies and is back in 0.3 s; the alarm card stays live.

![Dashboard crash and recovery](https://raw.githubusercontent.com/lblommesteyn/bike360/main/docs/img/dashboard-crash.gif)

**The real sensor and buzzer**, driven by the QNX safety core (sound in the demo video):

![Real hardware](https://raw.githubusercontent.com/lblommesteyn/bike360/main/docs/img/real-hardware.gif)

## Inspiration

I ride Toronto's bike share all the time, next to delivery riders who are on the road all day, and the car that worries me is the one behind me. A Western University review of 131 Ontario cycling deaths found that in **43% of the crashes involving a motor vehicle, the cyclist was struck from behind** ([CBC](https://www.cbc.ca/amp/1.4587054), [Western News](https://news.westernu.ca/?p=27667)). Ontario has required drivers to leave **1 m when passing a cyclist** since 2015, but a close pass leaves no evidence, so the law is hard to enforce ([CBC, 2015](https://amp.cbc.ca/lite/story/1.3102128)).

I wanted to see how cheaply a bike could get a rear warning that you can actually trust: about $30 of parts, with the alarm built the way a car maker builds safety software, so it keeps working even when everything around it fails.

## What it does

- **Rear radar.** A sensor on the back of the helmet or bike reads distance about 16 times a second. A detector tracks the closing speed of anything behind the rider, raises a caution at 3 m and an alarm at 1.5 m, and drives a buzzer on the helmet.
- **Phone app.** A live 3D view of the road behind you: the approaching car, its distance and how fast it's closing. On a close pass the whole card turns red so it reads at a glance. There's also a native SwiftUI iPhone app on the same stream, with haptics and a QNX screen.
- **Evidence.** Every pass under 1.5 m is logged with minimum distance, closing speed and duration, and one tap shares a ride report that cites the 1 m law. (A companion tool, `tools/clip_recorder.py`, can save a labelled video clip per pass from a camera on the host; it runs outside the QNX system.)
- **Mixed criticality you can test.** The System screen lets you crash the dashboard, freeze it, start a CPU storm or record a kernel trace, while the alarm keeps working.
- **Honest failure.** If the sensor goes quiet the app shows "Sensor lost", never "Clear", and the board signals on its own if QNX stops answering.

## How we built it

![Bike360 system architecture: the alarm path runs from the sensor through QNX's serial driver to the safety core alone on CPU 3 and back to the buzzer; the dashboard, /dev/bike360 and supervisor run on CPUs 0 to 2](https://raw.githubusercontent.com/lblommesteyn/bike360/main/docs/img/system-diagram.png)

Four processes, started by one binary (`bike360 run`):

| Process | Role | Criticality |
|---|---|---|
| Safety core (`qnx/safety.c`) | reads sensor frames, runs the detector, writes the buzzer state back to the board, publishes its state | safety: SCHED_FIFO 40, alone on CPU 3, root but locked down |
| Dashboard (`qnx/dash.c`) | HTTP and server-sent events for the phone, chaos tools | allowed to fail: uid 1000, abilities locked, 15% CPU budget |
| `/dev/bike360` (`qnx/resmgr.c`) | resource manager: any app can read or `select()` on the alarm | normal priority |
| Supervisor (`qnx/super.c`) | restarts anything that dies, kills a frozen dashboard, runs the storm and the kernel trace | |

The safety core never waits on anyone. Its state lives in its own shared-memory object that only it can write; everyone else, the dashboard included, maps it read-only, so the kernel rejects any write from outside.

The sensor speaks the D500/LD06 lidar wire format: 47-byte frames, CRC-8, 12 points per frame (`qnx/lidar_packet.c`). For this build an Arduino Uno with an HC-SR04 ultrasonic sensor (`arduino/bike360_sonar/`) emits those frames, so a real lidar can drop in without changing the QNX side. The phone UI is a single page with a Three.js scene (`web/src/`).

We built this with Claude Code as a coding assistant; the design decisions, the hardware and the testing are ours.

## QNX-specific technology (where to look)

| Feature | What it does here | Code |
|---|---|---|
| QNX serial driver on the alarm path | The sensor arrives on the VM's second UART; QNX's `devc-ser8250` presents it as `/dev/ser2` and the safety core reads it with `ionotify` pulses. The network stack is not on the alarm path at all. Frame in to buzzer byte out: 92 µs median, 385 µs max | `qnx/qnx-image/runvm.sh`, `ifs_start.custom` |
| Hardware watchdog | A minimal QNX driver for the (QEMU-emulated) iBASE 700 watchdog: I/O privilege with `ThreadCtl(_NTO_TCTL_IO)` before the lockdown, `mmap_device_io()` and `out8()`. The safety core kicks it on every 10 ms tick. If the safety core hangs, the supervisor replaces it in about 0.32 s; if the supervisor hangs too, 2 s without a kick resets the machine and the boot image re-arms the alarm | `qnx/safety.c`: `wdt_init`, `wdt_kick`; `qnx/super.c` |
| Memory locking | `mlockall(MCL_CURRENT \| MCL_FUTURE)` plus a prefaulted stack: the alarm path never waits on a page fault | `qnx/safety.c` |
| QNX system logger | Every process logs to the `slog2` buffer set `bike360`, so `slog2info -b bike360` shows the whole system; the dashboard serves it at `/slog2.txt` | `qnx/main.c`: `b360_log` |
| Pulse-driven safety core | The safety core is one thread blocked in `MsgReceivePulse()` on a private channel. A `timer_create(SIGEV_PULSE)` kernel timer delivers the 10 ms tick, and `ionotify()` turns "sensor data ready" into pulses on the same channel (events registered with `MsgRegisterEvent`). Pulses carry priority 40, so the kernel runs it the moment either happens | `qnx/safety.c`: `pulse_loop`, `arm` |
| Least privilege: dashboard sandbox | After setup the dashboard becomes `qnxuser` (uid 1000) and denies and locks the `PRIORITY`, `SIGNAL`, `PATHSPACE`, `MEM_PHYS`, `IO`, `INTERRUPT` and `SETUID` abilities with `procmgr_ability()`. The boot image runs `procnto -P20`, so no unprivileged thread can use a priority above 20. A self-test then attempts six attacks on the safety core; the kernel refuses all six | `qnx/sandbox.c`, `qnx/qnx-image/build-image.sh` |
| Least privilege: safety core lockdown | The safety core stays root (it needs FIFO 40 and its CPU) but locks away fork, spawn, setuid, pathspace, physical memory, I/O and interrupt abilities after start-up | `qnx/sandbox.c`: `b360_lockdown_safety` |
| Core isolation (thread runmask) | Safety core runs alone on CPU 3; everything else is pinned to CPUs 0 to 2 | `qnx/isolation.c` via `ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT)` |
| Sporadic scheduling | Dashboard gets 15 ms of CPU per 100 ms at priority 12, then drops to priority 1 | `qnx/isolation.c`: `b360_set_sporadic` |
| Boot customization | Safety core is in the boot image (IFS) and starts from the first boot script, before filesystems and networking. Armed 0.92 s after kernel start | `qnx/qnx-image/ifs_files.custom`, `ifs_start.custom` |
| Resource manager + native message passing | `/dev/bike360`: `cat` it or `select()` on it. The safety core pushes a `MsgSendPulse()` to it on every alarm change (a pulse never blocks the sender); a low-priority helper thread owns the connection, so the safety loop never waits on the resource manager | `qnx/resmgr.c`, `qnx/safety.c`: `notify_send` |
| Kernel tracing | One button records a 3 s `tracelogger` capture during a CPU storm; the app draws per-CPU lanes from the real kernel events and offers the `.kev` for download | `qnx/super.c`, `tools/kev_timeline.py` |
| Microkernel isolation | Dashboard crash (SIGSEGV) and freeze are contained to that process; the supervisor replaces it while the safety core keeps running | `qnx/super.c` |

## Measured results

All QNX numbers come from QNX 8.0 in a QEMU/KVM virtual machine (4 vCPUs) on Windows/WSL2, so they include VM jitter. Unless noted, they come from one campaign on the final build; raw data is in `docs/results/` (files ending in `_final`).

**Least privilege.** Dashboard self-test, run as uid 1000 after locking its abilities: write the safety state (refused), make its read-only mapping writable (refused), switch itself to SCHED_FIFO 41 (refused), signal the safety core (refused), become root (refused), take I/O privileges (refused). The first run without `procnto -P20` caught a real gap: an unprivileged thread could still pick FIFO 41. Capping unprivileged priorities at 20 closed it.

**Push instead of poll.** Alarm change to `/dev/bike360` handling the safety core's pulse: **209 µs** median, 759 µs max. Alarm change to a `select()` client reading the new state: **320 µs** median, 492 µs max (15 changes timed, before the fault tests). The previous design polled every 10 ms.

**Through the serial driver.** With the sensor on `/dev/ser2`: frame in to buzzer byte out **92 µs** median and **385 µs** max. After a safety-core kill, sensor data is flowing again in **49 ms** median; the slowest of 100 took 2.4 s.

**CPU storm.** 8 runaway processes while the simulator drives close passes: the pass is still caught (0.76 m), worst safety-loop delay **0.93 ms** in that test and **3.36 ms** in the 20 s comparison below. From a separate 3 s kernel trace: **0.0%** of the storm's work ran on CPU 3, and the safety core's ready-to-running time was **6.6 µs** p50, **81 µs** p99, 127 µs worst.

**With and without the protections** (`tools/isolation_ab.py`, same 20 s storm, safety core restarted in each configuration):

| Configuration | Worst tick delay | Ticks more than 10 ms late |
|---|---:|---:|
| Core isolation + SCHED_FIFO 40 | 3.36 ms | 0 of 2,001 |
| SCHED_FIFO 40 only | 5.67 ms | 0 of 2,001 |
| Neither | 145 ms | 257 of 2,001 |

Real-time priority is what keeps every deadline on QNX; core isolation keeps the safety CPU free of storm work; take both away and 13% of deadlines are missed.

**We corrected our own numbers.** Our first version of this table said the unprotected loop missed only 4 deadlines. A re-run showed a storm delay of exactly 0.00 ms, which was too good to be true: after one long stall, our code shifted its expected-time baseline and hid the delays that followed. Lateness is now measured against a fixed 10 ms schedule and every deadline is counted once, and we re-ran everything. (The demo video's "over five hundred missed" and its other timings are from an earlier build, before the pulse-driven loop.)

**Freezing it instead of killing it.** A hung process is worse than a dead one: nothing tells you it died. `tools/watchdog_test.py` sends SIGSTOP to the safety core; the supervisor notices the missing heartbeat and replaces it: **10 of 10**, **316 ms** median, 334 ms worst from freeze to a new core armed. Then it freezes the safety core and the supervisor together, so no software is left to help: the hardware watchdog resets the machine and the alarm is live again **10.6 s** after the freeze (armed 0.25 s after the new kernel started). The first version of this test also caught a race: a new safety core published its pid before its first heartbeat, so the supervisor saw a "new" core with an old heartbeat and killed it again. The heartbeat is now stamped in the same update as the pid.

**Killing the safety core itself.** `kill -9` 100 times in a row: re-armed **100 of 100** times, **16.0 ms** p50 and **33.9 ms** worst from kill to the new core's loop running (including memory locking and its lockdown). That is far inside the board's own 700 ms watchdog, so the buzzer never notices.

**On the real hardware.** With the Arduino sensor and buzzer bridged into QNX and the alarm going, we crashed the dashboard 6 times and froze it once from its own System tab. Each crash took it down for about 0.2 s and the freeze for 2.8 s. The safety core stayed the same process the whole time, the alarm held ALERT through every outage, and sensor frames kept arriving; unplugging the board then showed SENSOR_LOST.

**Automated proof.** `tools/chaos_test.py` crashes the dashboard, freezes it, storms every core, then kills the safety core 100 times, and checks the guarantees: 10/10 on QNX. GitHub Actions runs the same whole-system test on every push against the simulated sensor.

## Potential impact

- **The danger is real and local.** Toronto recorded 6 cyclist deaths by September 2024, up from 1 in all of 2023, which Cycle Toronto called the deadliest year since the city started counting under Vision Zero ([CBC](https://www.cbc.ca/1.7316837)).
- **Close passes are common.** In the UK Near Miss Project, regular cyclists reported a "very scary" incident about once a week on average, and the authors named very close passes as a priority ([road.cc summary of Aldred's study](https://road.cc/content/news/154392-cyclists-experience-scary-near-miss-once-week-according-study), [TRID](https://trid.trb.org/View/1366585)).
- **The law needs evidence.** Ontario's 1 m rule (HTA s.148(6.1)) requires drivers to keep at least 1 m from a cyclist until safely past ([City of Toronto](https://www.toronto.ca/services-payments/streets-parking-transportation/cycling-in-toronto/cycling-and-the-law/)), but enforcement depends on proving the distance. Bike360 logs each pass with a timestamp, the minimum distance and the closing speed.
- **People already pay for rear radar.** Garmin's Varia RearVue 820 radar tail light launched at US$299.99 ([BikeRadar](https://www.bikeradar.com/news/garmin-varia-rearvue-820)), and Trek and BBB sell competing units. Garmin's RCT715 adds a camera that records continuously and saves footage when it detects an incident ([BikeRadar](https://www.bikeradar.com/news/garmin-varia-rct715/)). Bike360 goes after a different gap: it logs the measured distance of every close pass, and its alarm is built and tested to survive its own software failing.
- **Why QNX.** A rear alarm is safety software: a late alarm is a failed alarm. Running the alarm, the phone link and the evidence on one small computer is the same mixed-criticality problem as a car cockpit, and QNX enforces the split: separate processes, a reserved CPU, budgets, least privilege, locked memory, a real serial driver, a hardware watchdog, early boot and kernel tracing. The obvious customers are e-bike makers and delivery fleets, where the computer is already on the bike.

## Challenges we ran into

- **QNX 8 cluster rule.** Pinning the non-critical processes to CPUs 0 to 2 returned `EINVAL`: QNX 8.0 only accepts runmasks that match a scheduler cluster. We pin each non-critical process to one CPU instead.
- **Our own sandbox test found a hole.** Denying `PROCMGR_AID_PRIORITY` doesn't stop an unprivileged thread from using priorities up to the system's unprivileged limit (63 by default), so the dashboard could still pick FIFO 41. The fix is the kernel option `procnto -P20`.
- **Booting before the world exists.** Starting from the boot image means no network and no data disk yet. The safety core and dashboard keep running and retry until both appear.
- **A fake 1,281 m/s pass.** After a VM reboot the sensor bridge flushed a backlog in one burst and the closing-speed fit produced an absurd value. The fit now needs 200 ms of real time spread and rejects impossible speeds, with a regression test.
- **Checking our own alarms.** A "Sensor lost" after a storm turned out to be the simulator's scripted dropout, not the network stack; we kept the link counters on the System screen so this is easy to verify.

## Accomplishments we're proud of

- On real hardware, the buzzer kept going through 6 dashboard crashes and a freeze.
- The kernel itself refuses every attack the dashboard tries on the safety core.
- The alarm is armed under a second after kernel start, and the kernel trace shows the safety CPU untouched by a storm.
- It's a complete product, from a $30 sensor to a phone app and ride report, with every number reproducible from the repo.

## What we learned

QNX makes the safety boundary something you configure and then measure: which CPU a process may run on, its budget, its privileges, when it starts, how it is woken, and a kernel trace of what actually happened. Testing our own sandbox was the most useful part: it found the one gap we hadn't thought about.

## What's next

- QNX on the Raspberry Pi on the helmet, with no VM. (Our Pi got soaked in the Toronto rain; the build already cross-compiles for aarch64.)
- A real 360 degree lidar (LD06/D500) in place of the ultrasonic stand-in; the wire format is already the same.
- QNX's System Launch and Monitor (SLM) in place of our own supervisor.

## Build and run (summary)

Full steps are in the repo README and `docs/submission/tutorial.md`.

1. Install QNX SDP 8.0 (QNX Everywhere license), then `source ~/qnx800/qnxsdp-env.sh`.
2. `./qnx/qnx-image/build-image.sh` cross-compiles with `qcc -Vgcc_ntox86_64`, builds the QEMU image (`procnto -P20`, Bike360 in the boot image, sensor on COM2) and boots it.
3. Feed the sensor into the VM's COM2 (`/dev/ser2`, TCP 7001 on the host): an Arduino running `arduino/bike360_sonar` through `tools/sonar_bridge.py`, or the simulator `tools/fake_sonar.py`.
4. Open `http://<host>:8080` on a phone. Optional proof: `tools/chaos_test.py` and `tools/isolation_ab.py`.
