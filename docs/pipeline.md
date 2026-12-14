# Monitoring and recording pipeline

The host prototype keeps detection in the monitoring process and disk writes in a separate spawned recorder process. A bounded queue carries observation snapshots to the recorder. `put_nowait` never waits for disk or free queue capacity; full queues and dead recorders increment drop counters while monitoring continues.

The supervisor distinguishes accepted handoffs, acknowledged writes, pending records, dropped handoffs and unacknowledged records at stop/restart. Accepted does not mean durable: acknowledgement occurs only after journal flush plus `fsync` succeeds. Unacknowledged records may still be recoverable; they are uncertain, not automatically counted as lost. Errors and source sequence gaps are explicit. A bounded monitor-event deque counts any evicted audit events.

Every recorder generation creates a new file exclusively. Journals contain a metadata header, sequence-numbered observations/events and an optional clean end marker, connected by SHA-256 hashes. Metadata includes detector configuration, calibration and session identity. Hash chains detect accidental edits and torn tails; they are not authentication or proof against a malicious rewrite.

Recovery verifies a prefix and never changes the original. It stops at the first broken entry rather than skipping corrupt data. It merges source sequences across generations, reports interior gaps, and inserts explicit discontinuity observations so replay cannot stitch tracks over known losses. A supervisor manifest is needed to identify losses after the last retained observation. Without it, a recovered prefix cannot prove completeness.

## Reproduce

```sh
# Choose a NEW output directory for each run.
python3 -m bike360.pipeline --output-dir runs/my-restart-test --recover
python3 -m bike360.pipeline --output-dir runs/my-overload-test --queue-size 2 --writer-delay-ms 30 --recover
python3 -m bike360.journal inspect runs/my-overload-test/part-0001.journal.jsonl
python3 -m bike360.journal recover runs/my-overload-test --output recovered.bike360.json
```

CLI default injects a recorder restart at source observation 45. Set `--crash-at -1` to disable it. `manifest.json` records processed observations, write/drop/uncertainty counters, bounded monitor events and generation file names. Recovered bundles can be imported into the lab. Existing session directories and output recordings are never overwritten.

## Evidence from local runs

`runs/recorder-failure-demo/manifest.json`: 121 monitored observations, two recorder generations, all 121 acknowledged, zero dropped handoffs in that particular run. This tests an abrupt restart, not guaranteed losslessness on every restart.

`runs/recorder-overload-demo/manifest.json`: 121 monitored observations, 20 accepted handoffs, 17 acknowledged, 101 counted drops and 3 unacknowledged at stop/restart. Monitor events continued through recorder failure. Actual recovery evidence is in the accompanying bundle and journal inspections.

Tests separately verify queue overflow with continued detection, injected write errors, abrupt restart without live-monitor identity reset, immutable observation snapshots, torn tails, middle-record tampering, mixed-session rejection, and explicit interior/trailing recovery gaps.

## Limits

This is a Python host implementation, not a QNX scheduling or hard-real-time result. Process start/restart and graceful shutdown are control operations and may block; call them outside a time-critical monitor loop. The pipeline demo CLI paces synthetic observations; `bike360.live` connects the same recorder to serial or native-resource acquisition. A single host OS or storage/device failure can still affect the whole application. Directory-entry durability, sustained throughput, power loss and actual Pi storage behavior need target testing. Host acquisition and native reconnect handling are implemented and tested. QNX ABI/runtime, process supervision on target and SDK build validation remain outstanding.
