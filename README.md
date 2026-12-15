# Bike360

**The rear alarm that can't crash.** A close-pass warning for cyclists, built like car safety software on QNX 8.0: a real-time safety core owns the sensor and the buzzer on its own CPU, while the phone dashboard is allowed to crash, freeze or burn the CPU without delaying the alarm.

[![ci](https://github.com/lblommesteyn/bike360/actions/workflows/ci.yml/badge.svg)](https://github.com/lblommesteyn/bike360/actions/workflows/ci.yml)
[![QNX 8.0](https://img.shields.io/badge/QNX-8.0-2f4cff)](https://www.qnx.com/)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)

[![Watch the 2:47 demo on YouTube](docs/img/demo.jpg)](https://youtu.be/47tqxiumK-0)

Built for the QNX Global Hackathon 2026, **Automotive & Mobility**.

## Why

I ride Toronto's bike share all the time, next to delivery riders who are on the road all day. In Ontario, almost half of cyclist deaths involving a car were hit from behind: the one car you can't see. I wanted to know how cheaply a bike could warn you about it, and how to make that warning something you can actually trust.

A cheap sensor is easy. A warning that keeps working when the app crashes is the hard part, and that's what QNX is for.

## How it works

![Bike360 system architecture: the alarm path runs from the sensor through QNX's serial driver to the safety core alone on CPU 3 and back to the buzzer; everything else runs on CPUs 0 to 2](docs/img/system-diagram.png)

- **Safety core** (`qnx/safety.c`): the only process on the alarm path. Reads lidar-format frames from the sensor at 16 Hz, runs the close-pass detector, sends the alarm state straight back to the buzzer. `SCHED_FIFO` 40, alone on CPU 3, started from the QNX boot image, driven entirely by kernel pulses.
- **Dashboard** (`qnx/dash.c`): serves the 3D phone UI over HTTP and server-sent events. Capped at 15% CPU with `SCHED_SPORADIC`, runs as an unprivileged user with its abilities locked. Allowed to fail.
- **Supervisor** (`qnx/super.c`): owns shared memory, restarts anything that crashes, kills a dashboard that stops heartbeating, runs the chaos tools.
- **`/dev/bike360`** (`qnx/resmgr.c`): a QNX resource manager. `cat` it, or `select()` on it to wake on every alarm change.

The safety core reads nothing the dashboard writes, so a crashed, frozen or misbehaving dashboard can't stall or corrupt the alarm.

| QNX feature | Where | What it does |
|---|---|---|
| QNX serial driver on the alarm path | `qnx/qnx-image/runvm.sh`, `ifs_start.custom` | The sensor arrives on a UART that `devc-ser8250` presents as `/dev/ser2`; the network stack is not on the alarm path. Frame in to buzzer byte out: **92 µs** median, 385 µs max. |
| Hardware watchdog | `qnx/safety.c` `wdt_init`, `qnx/super.c` | A minimal driver for QEMU's iBASE 700 (`ThreadCtl(_NTO_TCTL_IO)`, `mmap_device_io`, `out8`), kicked every tick. A frozen safety core is replaced by the supervisor in about 0.32 s; if the supervisor freezes too, the watchdog resets the machine and the alarm is back in 11 s. |
| Memory locking | `qnx/safety.c` | `mlockall(MCL_CURRENT \| MCL_FUTURE)` and a prefaulted stack: the alarm path never waits on a page fault. |
| QNX system logger | `qnx/main.c` `b360_log` | Every process logs to the `slog2` buffer set `bike360` (`slog2info -b bike360`); the dashboard serves it at `/slog2.txt`. |
| Pulse-driven safety core | `qnx/safety.c` `pulse_loop` | One thread in `MsgReceivePulse()`: a `timer_create(SIGEV_PULSE)` 10 ms tick plus `ionotify()` pulses for sensor input, all at priority 40. |
| Least privilege | `qnx/sandbox.c`, `procnto -P20` | Dashboard runs as uid 1000 with `procmgr_ability()` locks; unprivileged threads capped at priority 20. Self-test: **6 of 6** attacks on the safety core refused. Safety core locks away fork, spawn and setuid after start-up. |
| Read-only safety state | `qnx/bike360_shm.c` | The safety core's state is its own root-owned shared-memory object; everyone else maps it read-only. |
| Boot image start | `qnx/qnx-image/ifs_files.custom`, `ifs_start.custom` | Safety core runs from the IFS before filesystems and networking. **Armed under 1 s after kernel start** (0.91 to 0.97 s). |
| Core isolation (thread runmask) | `qnx/isolation.c` `b360_pin_safety`, `b360_pin_others` | Safety core alone on CPU 3, everything else on CPUs 0 to 2, via `ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT)` within QNX 8 scheduler clusters. |
| Sporadic scheduling | `qnx/isolation.c` `b360_set_sporadic` | Dashboard gets 15 ms CPU per 100 ms at normal priority, then drops to background. |
| Real-time priority | `qnx/safety.c`, `qnx/main.c` | Safety core `SCHED_FIFO` 40 on a 10 ms deterministic tick. |
| Resource manager + message passing | `qnx/resmgr.c` | `/dev/bike360` with `read` and `ionotify`/`select`. The safety core pushes a `MsgSendPulse()` on every alarm change: clients wake **0.32 ms** (median) after it. |
| Microkernel process isolation | `qnx/super.c` | Crashed or frozen dashboard is replaced; the safety core never stops. |
| Kernel tracing | `qnx/super.c` (`tracelogger`), `tools/kev_timeline.py` | Records a kernel trace during a CPU storm and shows per-CPU scheduling in the app. |

## Results

Measured on QNX 8.0 (x86_64, QEMU with KVM, 4 vCPUs). Raw data in [`docs/results/`](docs/results).

| | Result |
|---|---|
| Sensor frame to alarm decision | **92 µs** p50, 385 µs max through QNX's serial driver (0.16 ms with the real Arduino over the network bridge) |
| Dashboard crash, then serving again | **0.3 to 1.4 s** across runs; safety core untouched |
| Frozen dashboard | killed and replaced in about 2 s |
| Close pass during a CPU storm on every core | caught (0.76 m); worst safety-loop delay 3.4 ms, 0 of 2,001 deadlines missed |
| Dashboard sandbox self-test | **6 of 6** attacks on the safety core refused by the kernel |
| Safety core frozen (SIGSTOP), 10 times | replaced by the supervisor in **0.32 s** (median), 10 of 10 |
| Safety core and supervisor both frozen | hardware watchdog resets the machine; alarm live again in **11 s** |
| Alarm change to a `/dev/bike360` client waking | **0.32 ms** median (was up to 10 ms with polling) |
| Kernel trace during the storm | **0.0%** of storm time on CPU 3; safety wake-up p99 **81 µs** |
| `kill -9` the safety core itself, 100 times | **100 / 100** re-armed, 16 ms p50, 34 ms worst; sensor data flowing again 49 ms p50 (2.4 s worst) |
| Real hardware, alarm active | 6 dashboard crashes + 1 freeze: safety core never restarted, alarm held, sensor frames never stopped |

**With and without the protections.** Same 20 s storm, safety core restarted in each configuration (`tools/isolation_ab.py`):

![Deadlines missed in 20 seconds: 0 with core isolation and real-time priority, 0 with priority only, 534 with neither](docs/img/isolation-ab.jpg)

The chart is from the earlier `poll()` loop. On the current build, with every deadline counted against a fixed schedule: **0 of 2,001** missed with core isolation and priority (worst 3.4 ms), **0 of 2,001** with priority only (5.7 ms), and **257 of 2,001** with neither (145 ms). Raw data: [`isolation_ab_qnx_final.json`](docs/results/isolation_ab_qnx_final.json).

`tools/chaos_test.py` runs the crash, freeze, storm and kill tests against any running system and passes 10/10 on QNX. GitHub Actions runs the whole-system chaos test on every push against the simulated sensor.

## Hardware

![The helmet build: distance sensor facing back, Arduino Uno, buzzer, Raspberry Pi and battery](docs/img/build.jpg)

About $30 of parts for the sensor unit, plus the computer running QNX:

| Part | Wiring (Uno) |
|---|---|
| HC-SR04 ultrasonic sensor, facing back | VCC 5V, GND GND, TRIG D9, ECHO D10 |
| Buzzer, passive or active (driven with a 2.7 kHz tone) | + D8, - GND |
| Arduino Uno | USB to the computer running QNX |

The HC-SR04 stands in for a 360 degree lidar: the sketch (`arduino/bike360_sonar`) speaks the D500/LD06 lidar wire format, so the safety core's lidar decoder runs unchanged. The board beeps fast on ALERT, blinks on CAUTION, and signals on its own if QNX stops answering for 700 ms, so it never goes silently dead.

For the demo, QNX runs in a VM; our Raspberry Pi got soaked in the Toronto rain. The same code already cross-compiles for QNX on ARM64 (`qcc -Vgcc_ntoaarch64le`), so the Pi on the helmet is the next step. Step-by-step wiring, flashing and mounting: [`docs/hardware/index.html`](docs/hardware/index.html) (download and open it in a browser).

## iPhone app

A native SwiftUI companion (`ios/`) on the same live QNX stream: radar, logged passes, and a QNX screen showing the sandbox, the pulse-driven tick and the push latency. Crash the dashboard from it and it confirms the safety core never stopped.

| iPhone app (live QNX data) | Dashboard crash, alarm untouched | Real sensor and buzzer |
|---|---|---|
| ![iPhone app](docs/img/ios-app.gif) | ![Dashboard crash](docs/img/dashboard-crash.gif) | ![Real hardware](docs/img/real-hardware.gif) |

## Quick start

**No QNX, no hardware** (any Linux or macOS machine):

```sh
make -C qnx build/bike360 build/detector-test && ./qnx/build/detector-test
python3 tools/fake_sonar.py                      # prints a pty, e.g. /dev/ttys009
./qnx/build/bike360 run --serial /dev/ttys009 --web web/index.html
```

Open http://localhost:8080. QNX-only features (runmask, sporadic budget, `/dev/bike360`, tracelogger) report "not available" and the system runs priority-only.

**On QNX 8.0** (Linux host, WSL2 works, with QNX SDP 8.0 installed):

```sh
source ~/qnx800/qnxsdp-env.sh
./qnx/qnx-image/build-image.sh        # cross-compiles, builds the QEMU image, boots it
python3 tools/sonar_bridge.py <serial-port-or-pty> <qnx-host>:7001   # into the VM's COM2 = /dev/ser2
```

`build-image.sh` builds `bike360` with `qcc -Vgcc_ntox86_64`, adds it to the image with the snippets in `qnx/qnx-image/`, and boots QEMU headless (`procnto -P20`) with the dashboard on port 8080 and the VM's second UART (COM2) on TCP 7001. QNX's `devc-ser8250` driver presents it as `/dev/ser2`, which the safety core reads: no network stack on the alarm path. Serial console: `~/qnxvm/output/qemu.out`.

**Real board:** `arduino-cli compile --fqbn arduino:avr:uno arduino/bike360_sonar`, then `upload`, then bridge its serial port to QNX as above.

**Break it on purpose:**

```sh
python3 tools/chaos_test.py http://<qnx-host>:8080 --kills 100
python3 tools/isolation_ab.py http://<qnx-host>:8080
python3 tools/watchdog_test.py http://<qnx-host>:8080 --hangs 10 --hang-all
```

Or use the dashboard's System tab: crash it, freeze it, start a CPU storm, or record a kernel trace. The status card stays live throughout.

Full walkthrough: [`docs/submission/tutorial.md`](docs/submission/tutorial.md).

## Alarm states

CLEAR; CAUTION under 3 m; ALERT under 1.5 m for 2 readings, released after 3 readings above 1.8 m; SENSOR_LOST after 300 ms without a valid frame, never shown as clear. Every pass is logged with minimum distance, peak closing speed and duration, and the ride report cites Ontario's 1 m passing law (HTA s.148(6.1)).

## Repository

| Path | What |
|---|---|
| `qnx/` | The C system: safety core, dashboard, supervisor, resource manager, isolation, detector, lidar decoder. `qnx/qnx-image/`: QNX image snippets and VM scripts. |
| `arduino/` | HC-SR04 sketch speaking the lidar frame format. |
| `web/` | Phone UI; `web/src` is the three.js source, bundled into one `web/index.html`. |
| `tools/` | Simulator, serial bridge, chaos test, isolation A/B, kernel-trace timeline. |
| `docs/results/` | Raw measurements behind every number above. |
| `docs/hardware/` | Hardware build guide. |
| `docs/submission/` | Devpost text, tutorial, video script. |
| `video/` | The demo video as code (Remotion), including the original score and sound effects (`video/audio/mix.py`). |
| `ios/` | SwiftUI iPhone app on the live QNX stream ([demo](docs/media/ios-app-demo.mp4)). |
| `bike360/`, `tests/`, `viewer/` | The earlier Python lidar research prototype this grew from: [`docs/prototype.md`](docs/prototype.md). |

## License

MIT. See [LICENSE](LICENSE).
