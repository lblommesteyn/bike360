# Bike360

[![ci](https://github.com/lblommesteyn/bike360/actions/workflows/ci.yml/badge.svg)](https://github.com/lblommesteyn/bike360/actions/workflows/ci.yml)

**Demo video (2:47):** https://youtu.be/47tqxiumK-0

**The alarm that can't crash.** A rear close-pass alarm for cyclists, built as a mixed-criticality system on QNX 8.0: a real-time safety core that owns the sensor and the buzzer, isolated from a crashable phone dashboard.

A rear-facing range sensor (an Arduino HC-SR04 standing in for a 360 degree lidar, speaking the D500/LD06 lidar wire format) streams frames to the safety core. It detects close passes and sensor loss, drives the buzzer on the bike, logs every pass as evidence, and publishes its state. Everything else (the 3D phone dashboard, the evidence recorder, any other app) can fail, freeze or hog the CPU without delaying the alarm.

Submitted to the QNX Global Hackathon, category **Automotive & Mobility**.

## What runs on QNX

Target: **QNX SDP 8.0** (QNX Everywhere), **x86_64 QEMU** image built with `mkqnximage --type=qemu`. Toolchain: `qcc -Vgcc_ntox86_64` (GCC 12.2). Measured with KVM on a 4 vCPU VM.

| QNX feature | Where | What it does |
|---|---|---|
| Boot image start | `qnx/qnx-image/ifs_files.custom`, `ifs_start.custom` | Safety core runs from the IFS before filesystems and networking. **Armed 0.96 s after kernel start.** |
| Core isolation (thread runmask) | `qnx/isolation.c` `b360_pin_safety`, `b360_pin_others` | Safety core alone on CPU 3; everything else on CPUs 0 to 2. Uses `ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT)` within QNX 8 scheduler clusters. |
| Sporadic scheduling | `qnx/isolation.c` `b360_set_sporadic` | Dashboard capped at 15 ms CPU per 100 ms at normal priority (`SCHED_SPORADIC`). |
| Real-time priority | `qnx/main.c` `b360_set_priority`, `qnx/safety.c` | Safety core `SCHED_FIFO` 40, 10 ms deterministic tick. |
| Resource manager + message passing | `qnx/resmgr.c` | `/dev/bike360`: `cat` it, or `select()` on it to wake on alarm changes. `bike360 watch` is a client. |
| Microkernel process isolation | `qnx/super.c`, `qnx/dash.c` | Supervisor restarts a crashed or frozen dashboard; the safety core never stops. |
| Kernel tracing | `qnx/super.c` (`tracelogger`), `qnx/dash.c` `/trace.kev`, `tools/kev_timeline.py` | Records a kernel trace during a CPU storm and shows per-CPU scheduling in the app. |

Measured on QNX (from the kernel trace during a CPU storm on all other cores): 0.0% of storm time on the reserved CPU, 98 to 100% on the others; 5,841 safety wake-ups in 3 s with ready-to-running p50 0.2 us, p99 11.2 us, max 97.2 us. Worst safety-loop delay during storms: 2.6 to 3.8 ms on QNX vs 12.1 ms on macOS (same code, no real-time priority on macOS). QNX runs in a VM on Windows, so absolute numbers include VM jitter.

## Build and run

### 1. Safety software on QNX 8.0 (QEMU)

On a Linux host (WSL2 works) with QNX SDP 8.0 installed:

```sh
source ~/qnx800/qnxsdp-env.sh
./qnx/qnx-image/build-image.sh        # cross-compiles, builds the QEMU image, boots it
```

`build-image.sh` runs `make -C qnx build/qnx/bike360 QNX_VARIANT=gcc_ntox86_64`, copies the image snippets in `qnx/qnx-image/` into the `mkqnximage` project (`~/qnxvm`), rebuilds and boots it headless with port forwards for the dashboard (8080) and the sensor link (7000). Serial console: `~/qnxvm/output/qemu.out`. The web page is built ahead of time and committed (`web/index.html`); to rebuild it: `cd web/src && npm install && npm run build`.

### 2. Sensor

No hardware (simulated sonar with close passes, wide passes and scripted sensor dropouts):

```sh
python3 tools/fake_sonar.py                       # prints a pty, e.g. /dev/ttys009
python3 tools/sonar_bridge.py /dev/ttys009 <qnx-host>:7000
```

Real board: flash `arduino/bike360_sonar` (`arduino-cli compile --fqbn arduino:avr:uno` then `upload`), then bridge its serial port the same way. Wiring (Uno): HC-SR04 VCC 5V, GND GND, TRIG D9, ECHO D10. Buzzer (passive or active, driven with a tone) + D8, - GND. Point the sensor backward. The board beeps fast on ALERT, blinks on CAUTION, and signals on its own if the monitor stops answering for 700 ms.

### 3. Phone

Open `http://<qnx-host>:8080` in Safari. Tap the sound button to arm audio alerts. Add `?mock=0.9` to pin a car at 0.9 m for screenshots.

### Same code on a POSIX host (for development)

```sh
make -C qnx build/bike360 build/detector-test && ./qnx/build/detector-test
./qnx/build/bike360 run --serial /dev/ttys009 --web web/index.html --log events.jsonl
```

QNX-only features (runmask, sporadic budget, `/dev/bike360`, tracelogger) report "not available" and the system runs priority-only.

## Alarm states

CLEAR, CAUTION (under 3 m), ALERT (under 1.5 m for 2 readings, released after 3 readings above 1.8 m), SENSOR_LOST (no valid frame for 300 ms; never shown as clear). Every pass is logged with minimum distance, peak closing speed and duration. The ride report cites Ontario's 1 m passing law (HTA s.148(6.1)).

## Chaos test

`tools/chaos_test.py <dashboard-url>` crashes the dashboard, freezes it, runs a CPU storm on every core, then kills the safety core itself with `kill -9` (`--kills N`). It checks that the safety core never restarted during the first three, a close pass was still detected during the storm, the safety-loop delay stayed bounded, and every killed safety core was re-armed. Result on the QNX VM: 10/10 checks; dashboard back 295 ms after a crash; worst storm loop delay 1.11 ms; close pass caught mid-storm at 0.73 m; 100 of 100 safety-core kills re-armed in 14.3 ms p50, 23.5 ms max. CI runs the same test on every push against the simulated sensor (`tools/system_test.sh`).

`tools/isolation_ab.py <dashboard-url>` runs the same storm three times, restarting the safety core with core isolation + `SCHED_FIFO`, `SCHED_FIFO` only, and neither:

| Configuration | p99 tick lateness | Worst | Ticks more than 10 ms late |
|---|---:|---:|---:|
| Core isolation + `SCHED_FIFO` 40 | 0.2 ms or less | 2.09 ms | 0 of 2,002 |
| `SCHED_FIFO` 40 only | 1 ms or less | 1.88 ms | 0 of 2,001 |
| Neither | 20 ms or less | 143 ms | 534 of 1,345 (about 650 more never ran) |

On the real Arduino sensor and buzzer: 6 dashboard crashes and 1 freeze while the alarm was active, safety core never restarted, alarm held ALERT, sensor frames never stopped (`docs/results/hardware_crash_qnx.json`).

Raw results are in `docs/results/`. The hardware build guide is `docs/hardware/index.html`.

## Chaos panel

The System screen can crash the dashboard (SIGSEGV), freeze it (infinite loop, killed after 1.5 s without a heartbeat), start a CPU storm (2 busy processes per CPU), or record a kernel trace during a storm. The status card stays live throughout.

## Repository

- `qnx/`: C system (safety core, dashboard, supervisor, resource manager, isolation, detector, D500 decoder) and `qnx/qnx-image/` QNX image snippets.
- `arduino/`: HC-SR04 sketch speaking the D500 frame format.
- `web/`: phone UI (`web/src`, three.js scene bundled into one file).
- `tools/`: simulator, serial bridge, evidence clip recorder, kernel-trace timeline.
- `docs/submission/`: Devpost text, video script, tutorial.
- Below: the earlier Python lidar research prototype this grew from.

License: MIT.

---

## Earlier lidar research prototype

Wearable close-pass research recorder. First milestone: replay synthetic lidar observations, flag nearby passing-object candidates, and expose missing/stale data explicitly. No hardware purchases required to run this milestone.

## Run locally

Python 3.9+, no third-party packages:

```sh
python3 -m bike360.replay examples/pass.jsonl
python3 -m unittest discover -s tests -v
python3 -m bike360.server
```

Open http://127.0.0.1:8765 for the replay lab. Select a scene or fault, play/pause, scrub the recording, and click timeline markers or event timestamps to inspect them. Change the proximity threshold to rerun the same detector. Export plain JSONL, a versioned recording with metadata, or an event report. Import JSONL or `.bike360.json` recordings. Input is limited to 8 MB and 10,000 observations. Imported data is marked as provenance-unverified, not assumed to be real hardware data. The viewer needs the Python server; opening the HTML directly is not supported. No external assets, packages or network services required.

Open **Packet tests → Load packet recording** to run synthetic binary packets through the actual decoder, full-revolution assembler, coordinate adapter and detector. Enable **Corrupt packets** to watch checksum failures interrupt a candidate. Held scan displays are explicitly marked and are cleared when health becomes unavailable. This is a protocol test, not a real sensor recording. Import is in the top bar; the Export menu offers a metadata bundle, plain JSONL, and an event report. Recording provenance and timing assumptions are available under **About this recording**.

CLI output is JSON Lines: candidate starts/ends and sensor-health transitions. The example includes a nearby object, a missing-data interval, recovery, and excessive tilt. Replay is logical time, not a latency benchmark.

Generate a repeatable 12-second recording:

```sh
python3 -m bike360.simulate --scenario close_pass --fault disconnect > recording.jsonl
python3 -m bike360.replay recording.jsonl
```

Scenes: close pass, wide pass, two passes, wall and sparse returns. Faults: disconnect, delayed timestamps, excessive tilt and invalid returns. The wall intentionally triggers: the software detects nearby surfaces, not vehicles. Export/import roundtrips preserve normalized observations. P99 observation age comes from input timestamps, not measured processing latency.

## Current implementation

- Normalized lidar-point replay with explicit receipt and acquisition timestamps.
- Spatial surface clustering, bounded multi-target association, per-track proximity confirmation and explicit ambiguous/held tracks.
- Freshness, scan-gap and tilt checks invalidate observations; a gap closes an active event as incomplete.
- Deterministic synthetic fixtures and regression tests.
- Local browser scan viewer, timeline, seeking, playback speed, recording import/export and event-report export, backed by the same Python detector.
- Independent Python streaming decoder and portable C packet decoder; CRC, corruption recovery, bounded framing and full-revolution assembly.
- Raw UART capture utility (hardware untested), offline conversion, explicit coordinate/timing assumptions, integrity-checked metadata bundles.
- Planar mount calibration, excluded sectors, optional body proxy and local video-reference alignment.
- Separate recorder process with bounded handoff, durable write acknowledgement, counted drops, hash-chained journals and verified-prefix recovery.
- Incremental live acquisition, shared serial/native raw input, and paired raw/normalized journal recovery; host pseudo-terminal tests.
- Portable native acquisition core plus QNX resource-manager implementation and build targets in `qnx/` (SDK build still unverified).

## Limits

The detector produces proximity candidates, not vehicle classifications, calibrated cyclist clearance, or collision warnings. A wall can trigger it. Minimum observed range is distance from the lidar origin, not from the rider. The optional body proxy is an unvalidated planar estimate. IMU tilt currently rejects observations; it does not correct 3D geometry. No radar, automatic camera synchronization, hardware-validated live capture, or measured real-time guarantees yet. The QNX wrapper has not compiled against the SDK or run on a target; only the portable native core/serial transport have host evidence. Standard packets only; extended 0xEC frames are unsupported. Raw conversion explicitly assumes a fixed level mount and uses host-receipt timing proxies, not synchronized acquisition time. All-invalid nonempty scans invalidate coverage, but empty scans are interpreted as valid no-return observations; the live adapter must distinguish genuine no-return data from transport/decoder failure. Small numbers of returns or partial corruption can still hide a surface. Greedy surface association can be ambiguous through overlap/occlusion; track IDs do not guarantee vehicle identity.

## Coordinates and timestamps

0 degrees = forward, 90 = rider's left, 180 = rear, 270 = right. Default passing sector 45–135 degrees, inclusive. Driver mounting must be calibrated to this convention. `t_ms` is acquisition time mapped to host monotonic time; `received_ms` is host receipt time. A future driver must document mapping uncertainty and scan duration. Do not substitute wall-clock time. Replay `tick` rows model a monitor timer when scans stop.

## Next milestones

1. Confirm exact Pi model: original Pi B+ is incompatible with QNX 8. See `docs/hardware.md`.
2. Validate the standard-frame implementation against real bytes and exact D500 revision; confirm target image, serial device, electrical levels and power.
3. Feed normalized scans into this detector and compare distances with measured stationary targets.
4. Add IMU acquisition, mount calibration, controlled passing trials and synchronized video.
5. Separate acquisition, monitoring and recording processes on QNX. Measure distributions and worst observed latency under load, and demonstrate recorder failure and sensor loss.

See `docs/costs.md` for the purchase budget and `docs/architecture.md` for the implementation boundaries.

## Wire fixtures and evidence

```sh
python3 -m bike360.replay examples/wire-corrupt.bike360.json
python3 -m bike360.validate --output docs/software-validation.json
# Generate your own NEW fixture pair (never overwrites existing files):
python3 -m bike360.wire_demo --output-prefix my-wire-fixture --corrupt
```

`examples/wire-corrupt.raw.jsonl` and its recording bundle are synthetic and deliberately include checksum errors. `docs/software-validation.json` records fixture hashes, expected behavior outputs and host-only timing samples. See `docs/protocol.md` for binary format, raw capture/conversion commands and evidence; `docs/recordings.md` for metadata/integrity; `docs/validation.md` for test coverage and limits.

For the expanded system, see `docs/tracking.md`, `docs/calibration.md`, `docs/pipeline.md`, `docs/video.md` and the remaining-work checklist in `docs/implementation-plan.md`.

Live input and native transport instructions are in `docs/acquisition.md` and `qnx/README.md`. Start with `make -C qnx host` and the test suite; `make -C qnx qnx` requires an installed/configured QNX SDP 8 compiler.
