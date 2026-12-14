# Replay milestone validation

Run `python3 -m unittest discover -s tests -v` from the project folder.

The suite covers all 25 combinations of five deterministic scenes and five fault settings, replay JSON roundtrip equivalence, expected scene counts, threshold changes, explicit incomplete closure and recovery after faults, EOF closure, CLI/service event parity, stale/duplicate/reversed time handling, invalid points, sector filtering and malformed observations. These checks validate implementation behavior against specified fixtures, not field detection accuracy.

Expected default-threshold fixture outcomes:

| Scene | Candidate count | Interpretation |
|---|---:|---|
| Close pass | 1 | Supported nearby surface |
| Wide pass | 0 | Outside 1.5m threshold |
| Two passes | 2 | Separated proximity intervals |
| Wall | 1, incomplete at EOF | Known vehicle-classification false positive |
| Sparse returns | 0 | Insufficient point support; known missed-object case |

Faults in the first close pass: disconnection closes an active candidate as missing; old data closes it as stale; excess tilt closes it as untrusted geometry; all-invalid returns close it as invalid. These closures are incomplete, never successful clear observations. Fresh valid data restores sensor health. A second candidate is possible after recovery and is not guaranteed: the object may already have left the sector.

Manual viewer checks: load close pass, inspect candidate marker; switch to disconnection, seek to missing health event; verify no retained scan during missing coverage, incomplete event marking and subsequent recovery; play/pause/restart; choose wide pass and change threshold to 2.5m; export and re-import JSONL; check invalid imports leave a useful error without replacing the previous session.

Not validated: QNX build/runtime, physical sensor protocol compatibility, actual timing/latency, real-world detection, noise distribution, outdoor range, sensor motion, timestamp synchronization, body-relative clearance, electrical compatibility or battery endurance. Fixture motion and returns are simplified 2D geometric examples, not a calibrated sensor model. Software remains a research prototype.

## Verification performed for this milestone

- 78 automated tests pass, including the 25 geometry fixture combinations, complete binary-to-replay wire cases, CLI/service parity, metadata integrity, settings/API roundtrips, surface tracking, calibration, recorder isolation/recovery and video mapping.
- All 376 possible single-bit corruptions of the published reference packet are rejected. All split boundaries and bytewise delivery parse correctly. Noise/insertion/deletion tests verify bounded recovery.
- Portable C builds with `-Wall -Wextra -Werror` and agrees with Python on 500 randomized packets plus the independent vendor CRC example. This is a host build, not a QNX SDK build.
- JavaScript syntax check passes (`node --check viewer/app.js`).
- Local HTTP simulation endpoint responds 200 with a disconnection-marked incomplete event.
- Browser verified scene/fault selection, sensor-missing display, incomplete timeline segment, event seeking, threshold recalculation and recording download.
- Browser import testing found a cross-language numeric-serialization hash mismatch; fixed by canonicalizing numeric values as binary64 values. Node JSON roundtrip regression coverage is included.
- Final browser check: imported `examples/wire-corrupt.bike360.json`, exported it through the metadata-bundle button, then re-imported that downloaded export successfully. Source remained synthetic/unverified with 36 CRC errors, two candidate intervals, one incomplete closure, and correct range/assumed-tilt display at the 1.40s candidate. Event seeking selects the scan after same-timestamp timer ticks.
- New wire-demo and corrupt-packet controls were verified in the browser. Held scans now persist between healthy timer ticks and clear on unavailable coverage. Manual speed-setting and touch-device checks remain unperformed.

## Still outside software-only validation

Original Pi B+ cannot run QNX 8. Local `qcc` is unavailable. The raw capture utility has not touched a physical device. No real sensor capture, timestamp synchronization, IMU integration or QNX process-restart demonstration has been performed. Portable acquisition and serial transport are host-tested; the QNX raw/status resource-manager wrapper is implemented in source but has not been compiled with its SDK.

## Tracking, recorder and media milestone

New automated coverage includes two simultaneous surfaces, independent confirmation, duplicate-ray rejection, ambiguous association reporting, relative velocity, fault-driven identity reset, yaw/offset/body proxy, zero-crossing masks and original-data preservation. The process tests launch actual recorder workers and inject queue overload, abrupt restart and write errors. Prefix recovery is checked against torn trailing entries and middle-record edits; explicit gaps reset replay tracking.

Host demonstrations are retained in `runs/recorder-failure-demo` and `runs/recorder-overload-demo`. The overload run processed 121 source observations, accepted 20 handoffs, acknowledged 17, counted 101 drops and retained 3 unacknowledged-at-stop records as uncertain. Independent journal recovery retained 17 observations and reported every known interior/trailing source-sequence gap. Source files were not repaired or overwritten. These counts are specific evidence from that run, not throughput guarantees.

Browser checks: surface badges/boxes and tracked timeline intervals render; calibration with a +0.1m left offset and body proxy displays 0.85m estimated proxy separately from 1.18m radial range at the fixture's 3.60s event. Masking 0:360 shows `Masked coverage`, zero candidates and an explicit coverage note. The sample local MP4 loads without upload. At replay 3.60s, +0.5s offset seeks the video to 4.10s; +2s offset shows `Outside video coverage`. Following playback starts the video; pausing/coverage limits stop it. Manual alignment and saved settings remain estimates; no actual ride-video synchronization has been validated.

Native acquisition and direct live-stream integration are host-tested. Tests cover retrying a missing resource, continued outage ticks, connection reset after disconnect, and fatal handling of malformed protocol or permission errors. These bridge tests do not demonstrate a QNX process restart. QNX runtime evidence remains outstanding; the implementation goal remains active.

## Acquisition evidence

See `docs/acquisition.md` for the reproducible native fixture: 1,620 retained input batches, 41 full scans, 36 checksum failures and 1,697 normalized observations. Recovered raw input reproduces the normalized recording exactly. Native C tests use address/undefined sanitizers and actual host pseudo-terminals; this does not validate physical baud, electrical compatibility or target scheduling.
