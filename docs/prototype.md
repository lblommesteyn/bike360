# Earlier lidar research prototype

The Python research recorder Bike360 grew out of. Paths below are relative to the repository root.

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
