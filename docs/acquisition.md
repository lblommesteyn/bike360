# Incremental and live acquisition

`AcquisitionStream` is the shared byte-to-observation path for raw-file conversion, serial input and the native raw protocol. It retains a bounded partial packet, waits for complete revolutions and rejects oversized scan accumulation. Defaults limit chunks to 64KiB and scan storage to 2,048 points. A partial packet expires after 250ms even when independent empty monitor ticks keep arriving.

Known byte corruption/resynchronization emits an immediate `invalid_stream` discontinuity. It closes active candidates as incomplete even if the gap is shorter than the missing-data timeout. Explicit source disconnect, source errors, recorder gaps and source epochs also prevent silent track stitching. Start-up noise therefore produces an unavailable/corrupt state until a valid complete scan arrives.

## Serial capture and monitoring

On a supported POSIX host exposing the required serial baud constant:

```sh
python3 -m bike360.live --device /dev/ttyUSB0 --output-dir runs/bench-session --seconds 15 --fixed-level-mount
```

No device enumeration or motor commands occur. The explicit device is configured for 230400/8N1, with nonblocking reads and independent silence ticks. Terminal configuration is restored on normal context exit; a disconnected device may reject restoration and that error is recorded in `source-cleanup.json`. Darwin's `PENDIN` bit is runtime pending-input state; host tests compare every other configuration bit, speed and control character exactly.

For tests only, `--test-pty` skips physical baud configuration and accepts only pseudo-terminal device names. Do not use it to claim hardware baud verification. Optional `--config` and `--calibration` accept validated detector and planar mount JSON settings. The fixed-level acknowledgement remains required because measured IMU orientation is absent.

## Replay raw input through the same pipeline

```sh
python3 -m bike360.live --input examples/wire-corrupt.raw.jsonl --output-dir runs/raw-input-session --fixed-level-mount
```

This is fast fixture processing, not a live-time simulation or latency benchmark. Default recording queue capacity is 32; a producer faster than storage may legitimately cause counted drops. Use a larger explicit `--queue-size` for an archival fixture run if needed.

For native protocol fixtures from `qnx/build/lidar-core`, add `--input-format native`. For actual local resource-manager polling use `--resource /dev/lidar0`. See `qnx/README.md` for build and target limitations.

## Timing contract

Raw `received_ms` is source receipt time. Optional `monitor_ms` is when the consumer can inspect those bytes, in the same monotonic clock domain and no earlier than receipt. Consumer times and data receipt times must each be ordered; an idle monitor tick can precede delivery of an older queued data chunk without falsely relabeling that chunk as current.

Full-scan acquisition `t_ms` remains the first retained source receipt, a proxy rather than a synchronized acquisition clock. Monitor events use consumer time; scan age therefore includes queue/transport delay. A test with every scan delayed by one second verifies that none becomes sensor-ready. Native source/consumer processes must share the host monotonic clock; this is not a remote timestamp protocol.

## Recording and recovery

Each raw chunk and all observations derived from it form one queue/journal record. Monitoring processes all those observations even if the recorder cannot retain the batch. `records_processed` counts handoff units, while `observations_processed` counts normalized timer/scan/discontinuity observations. Recoverable raw bytes and normalized data therefore share sequence/drop accounting.

```sh
python3 -m bike360.journal recover runs/bench-session --output recovered.bike360.json --raw-output recovered.raw.jsonl
python3 -m bike360.decode recovered.raw.jsonl --fixed-level-mount --output redecoded.bike360.json
```

Recovery adds explicit markers for missing batches to both normalized and raw exports. Source journals are not repaired or overwritten. Without a supervisor manifest, a valid prefix cannot establish trailing completeness.

## Evidence retained for this milestone

The native stdin harness produced 1,620 JSONL raw messages from the deliberately corrupt fixture. `runs/native-acquisition-verified/acquisition.json` records 76,140 input bytes, 1,584 accepted packets, 36 checksum failures, 41 full scans, and 1,697 monitored observations. All 1,620 handoffs were acknowledged with zero recorder drops in that run. Recovery and re-decoding yielded an identical normalized-observation hash. Replay exposes two candidate intervals, one interrupted by `invalid_stream`.

These are deterministic fixture counters and host transport tests. They do not validate a real sensor, QNX timing, live target stability, outdoor performance or a moving wearable.

## Native reconnect policy

`--resource` retries missing/disconnected transports every 250ms for the requested session duration. Independent 50ms ticks continue during outages. Every successful open emits `source_reset`, discarding partial packets and track continuity even if the service epoch is unchanged. EOF, source-disconnect records and selected transport errors trigger reopening. Invalid protocol, clock violations and permission errors stop the run explicitly rather than being hidden in retries. `source-cleanup.json` preserves connection attempts, failures and the last transport error. This reconnects the consumer; it does not launch or restart the QNX service. Host tests validate the bridge policy and missing-resource deadline, not target process supervision.
