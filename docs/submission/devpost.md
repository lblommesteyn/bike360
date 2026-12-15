# Bike360: the bike alarm that can't crash

Demo video: https://youtu.be/47tqxiumK-0

**Category:** Automotive & Mobility
**Repo:** https://github.com/lblommesteyn/bike360
**Runs on:** QNX SDP 8.0 (QNX Everywhere), x86_64 QEMU target built with `mkqnximage --type=qemu`, toolchain `qcc -Vgcc_ntox86_64` (GCC 12.2)

## Inspiration

Most cyclists killed by drivers never see the car coming. A Western University review of 131 Ontario cycling deaths found that in **43% of the crashes involving a motor vehicle, the cyclist was struck from behind** ([CBC](https://www.cbc.ca/amp/1.4587054), [Western News](https://news.westernu.ca/?p=27667)). Ontario has required drivers to leave **1 m when passing a cyclist** since 2015, but a close pass leaves no evidence, so the law is hard to enforce ([CBC, 2015](https://amp.cbc.ca/lite/story/1.3102128)).

We wanted a rear-facing radar that warns the rider and records the evidence, built the way a car maker builds safety software: the alarm keeps working even when everything around it fails.

## What it does

- **Rear radar.** A sensor on the back of the bike reads distance at about 16 Hz. A detector tracks the closing speed of anything behind the rider, raises a caution at 3 m and an alarm at 1.5 m, and drives a buzzer on the bike.
- **Phone app.** A live 3D view of the road behind you: the approaching car, its distance, how much faster it's going, and when it will reach you. On a close pass the whole card turns red so it reads at a glance.
- **Evidence.** Every pass under 1.5 m is logged with minimum distance, closing speed and duration, and a labeled video clip is saved. One tap shares a ride report that cites the 1 m law.
- **Mixed criticality.** The alarm path is isolated from everything else. The System screen lets you crash the dashboard, freeze it, or start a CPU storm, while the alarm keeps working and the kernel trace proves it.
- **Honest failure.** If the sensor goes quiet the app shows "Sensor lost", never "Clear".

## How we built it

Three processes, each with one job, started by one binary (`bike360 run`):

| Process | Role | Criticality |
|---|---|---|
| Safety core (`qnx/safety.c`) | reads sensor frames, runs the detector (`qnx/detector.c`), writes the buzzer state back to the board in well under a millisecond, publishes a snapshot | safety, SCHED_FIFO 40, own CPU |
| Dashboard (`qnx/dash.c`) | HTTP and server-sent events for the phone, chaos endpoints | allowed to fail, budget-capped |
| Supervisor (`qnx/super.c`) | creates shared memory, restarts dead children, kills a frozen dashboard, runs the storm and the kernel trace | |

The safety core never waits on the dashboard. It publishes through POSIX shared memory guarded by a seqlock (`qnx/bike360_shm.c`), so a crashed or frozen reader can't block the writer.

The sensor speaks the D500/LD06 lidar wire format: 47-byte frames, CRC-8, 12 points per frame (`qnx/lidar_packet.c`). For this build an Arduino Uno with an HC-SR04 ultrasonic sensor (`arduino/bike360_sonar/`) emits those frames, so a real lidar can drop in without changing the QNX side. The phone UI is a single page with a Three.js scene (`web/src/`).

We built this with Claude Code as a coding assistant; the design decisions, the hardware and the testing are ours.

## QNX-specific technology (where to look)

| Feature | What it does here | Code |
|---|---|---|
| **Core isolation (thread runmask)** | Safety core runs alone on CPU 3; dashboard, supervisor and storm processes are pinned to CPUs 0 to 2 | `qnx/isolation.c`: `b360_pin_safety`, `b360_pin_others` via `ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT)` |
| **Sporadic scheduling** | Dashboard gets 15 ms of CPU per 100 ms at priority 12, then drops to priority 1. A runaway dashboard can't take more than its budget | `qnx/isolation.c`: `b360_set_sporadic` (`SCHED_SPORADIC`) |
| **Real-time priority** | Safety core runs SCHED_FIFO priority 40 | `qnx/main.c`: `b360_set_priority` |
| **Boot customization** | Safety core is in the boot image (IFS) and starts from the first boot script, before filesystems and networking. Armed **0.96 s** after kernel start | `qnx/qnx-image/ifs_files.custom`, `qnx/qnx-image/ifs_start.custom` |
| **Resource manager and message passing** | The alarm is a QNX device: `cat /dev/bike360` from any process for the current state, or `select()` on it to be woken on the next alarm change. Every open, read and select is a native QNX message to a small resource manager that reads the safety core's published snapshot, so clients never share memory with the safety core and a misbehaving client cannot delay it. `bike360 watch` is a client that prints each change to the console | `qnx/resmgr.c` (`b360_resmgr_main`, `io_read`, `io_notify`, `b360_watch_main`) |
| **Kernel tracing** | One button records a 3 s `tracelogger` capture during a CPU storm; the app shows per-CPU lanes from the real kernel events and offers the `.kev` for download | `qnx/super.c` (trace request), `qnx/dash.c` (`/chaos/trace`, `/trace.kev`), `tools/kev_timeline.py` |
| **Microkernel isolation** | Dashboard crash (SIGSEGV) and freeze are contained to that process; the supervisor restarts it while the safety core keeps running | `qnx/super.c` |

## Measured results

All QNX numbers come from QNX 8.0 in a QEMU/KVM virtual machine (4 vCPUs) on Windows/WSL2.

| | QNX 8.0 (isolated) | macOS, same code |
|---|---|---|
| Worst safety-loop delay during a CPU storm | 2.6 to 3.8 ms | 12.1 ms (20.2 ms worst overall) |
| Alarm path, frame in to buzzer byte out (p50) | 76 to 89 µs | 15 µs |
| Safety core restarts during chaos | 0 | 0 |
| `kill -9` the safety core: kill to re-armed | 14.3 ms p50, 23.5 ms max (100/100) | 5.3 ms p50 |

From the kernel trace (3 s of `tracelogger` during a storm):

- **0.0%** of storm time landed on the reserved CPU 3; CPUs 0 to 2 were 98 to 100% storm.
- The safety core woke **5,841** times. Ready-to-running time: **0.2 µs** p50, **11.2 µs** p99, **97.2 µs** max.

Automated proof: `tools/chaos_test.py` crashes the dashboard, freezes it, storms every core, then kills the safety core itself 100 times, and checks the guarantees. On the QNX VM it passes 10/10 (close pass caught mid-storm at 0.73 m, worst loop delay 1.11 ms, safety core restarts 0 during the dashboard and storm tests). GitHub Actions runs the same whole-system test on every push against the simulated sensor.

**With and without QNX's protections** (`tools/isolation_ab.py`, same 20 s storm of 8 busy processes each time; the safety core times every 10 ms tick):

| Configuration | p99 tick lateness | Worst | Ticks more than 10 ms late |
|---|---:|---:|---:|
| Core isolation + `SCHED_FIFO` 40 (shipping) | 0.2 ms or less | 2.09 ms | **0 of 2,002** |
| `SCHED_FIFO` 40 only | 1 ms or less | 1.88 ms | **0 of 2,001** |
| Neither (safety core at the load's priority) | 20 ms or less | 143 ms | **534 of 1,345**, and about 650 ticks never ran |

Priority alone already keeps every deadline on QNX. Core isolation tightens the tail (p99 0.2 ms instead of 1 ms) and keeps the safety CPU completely free of storm time, which the kernel trace shows as 0.0%. Raw data: `docs/results/isolation_ab_qnx.json`.

**Killing the safety core itself.** The safety core is designed never to need a restart, so we killed it anyway: `kill -9` 100 times in a row on QNX. The supervisor re-armed it **100 of 100** times, in **14.3 ms** p50 and **23.5 ms** worst from kill to the new core's detector loop running. That is far inside the board's own 700 ms watchdog, so the buzzer never even notices; if the core stayed down, the board would switch to its own "monitor lost" signal instead of going silent. Raw data: `docs/results/chaos_qnx.json`.

**On the real hardware.** With the Arduino sensor and buzzer bridged into QNX and the alarm going, we crashed the dashboard 6 times and froze it once from its own System tab. Each crash took it down for about 0.2 s and the freeze for 2.8 s. The safety core stayed the same process the whole time, the alarm stayed in ALERT before and after every outage, and sensor frames kept arriving through all of them; unplugging the board then showed SENSOR_LOST. Raw log: `docs/results/hardware_crash_qnx.json`.



Other results: alarm armed **0.96 s** after kernel start (down from 2.88 s when started from the normal startup scripts). On QNX a crashed dashboard is serving again in about **0.36 s** (measured end to end from a client, including a 150 ms port-release wait); a frozen one is killed within **1.5 s** of its last heartbeat. The safety core restart count stays at 0.

## Potential impact

- **The danger is real and local.** Toronto recorded 6 cyclist deaths by September 2024, up from 1 in all of 2023, which Cycle Toronto called the deadliest year since the city started counting under Vision Zero ([CBC](https://www.cbc.ca/1.7316837)).
- **Close passes are common.** In the UK Near Miss Project, regular cyclists reported a "very scary" incident about once a week on average, and the authors named very close passes as a priority ([road.cc summary of Aldred's study](https://road.cc/content/news/154392-cyclists-experience-scary-near-miss-once-week-according-study), [TRID](https://trid.trb.org/View/1366585)).
- **The law needs evidence.** Ontario's 1 m rule (HTA s.148(6.1)) carries a $110 fine and 2 demerit points ([Durham Region](https://durham.ca/en/news/onemetre-of-clearance-required-when-travelling-alongside-or-passing-cyclists.aspx)), but enforcement depends on proving the distance. Bike360 logs it with a timestamp, the minimum distance, the closing speed and a clip.
- **People already pay for rear radar.** Garmin's newest radar tail light sells for US$419.99 ([Garmin](https://www.garmin.com/en-US/newsroom/press-release/sports-fitness/garmin-unveils-varia-rearvue-820-its-brightest-and-most-powerful-radar-tail-light-for-cyclists/)), and Trek and BBB sell competing units. None of them records evidence or isolates the alarm from the app.
- **Why QNX.** A rear alarm is safety software: a late alarm is a failed alarm. Running the alarm, the phone link and the evidence pipeline on one small computer is the same mixed-criticality problem as a car cockpit. QNX gives that split real enforcement through process isolation, CPU reservation, budgets, early boot and kernel tracing. The obvious customers are e-bike makers and delivery fleets, where the computer is already on the bike.

## Challenges we ran into

- **QNX 8 cluster rule.** Pinning the non-critical processes to CPUs 0 to 2 returned `EINVAL`. QNX 8.0 only accepts runmasks that match a scheduler cluster, and by default those are each single CPU or all CPUs. We pin each non-critical process to one CPU instead.
- **Booting before the world exists.** Starting from the boot image means no network and no data disk yet. The safety core and dashboard now keep running and retry until both appear, instead of exiting.
- **A fake 1,281 m/s pass.** After a VM reboot the sensor bridge flushed a backlog in one burst, and the closing-speed fit produced an absurd value. The fit now needs 200 ms of real time spread and rejects speeds no vehicle can reach. There's a regression test.
- **Checking our own alarms.** After a storm we saw "Sensor lost" and suspected the network stack sharing CPUs with the storm. The link counters showed 0 drops: it was the simulator's scripted 2.5 s dropout, which runs every 24 s to exercise the sensor-lost path. We kept the counters on the System screen so this is easy to verify.

## Accomplishments we're proud of

- The alarm keeps working through a dashboard crash, a dashboard freeze and a full CPU storm, and the kernel trace shows why.
- The alarm is armed under a second after kernel start.
- It's a full product: hardware, detector, phone app, evidence clips and a ride report, not just a demo loop.

## What we learned

QNX makes the safety boundary something you can configure and then measure: which CPU a process may run on, how much budget it gets, when it starts, and a kernel trace showing what actually happened.

## What's next

- A real 360° lidar (LD06/D500) in place of the ultrasonic stand-in. The wire format is already the same.
- QNX on a Raspberry Pi 4 mounted on the bike, with no VM.
- Adaptive partitioning, if it becomes available for QNX 8.0.
- An on-bike camera feeding the evidence clips directly.

## Build and run (summary)

Full steps are in the repo README.

1. Install QNX SDP 8.0 (QNX Everywhere license), then `source ~/qnx800/qnxsdp-env.sh`.
2. Cross-compile: `make -C qnx build/qnx/bike360 QNX_VARIANT=gcc_ntox86_64`.
3. Build the image: `mkqnximage --type=qemu --arch=x86_64` with the snippets in `qnx/qnx-image/`, and run QEMU with `-smp 4`.
4. Feed the sensor: an Arduino running `arduino/bike360_sonar` through `tools/sonar_bridge.py`, or the simulator `tools/fake_sonar.py`.
5. Open `http://<host>:8080` on a phone.
