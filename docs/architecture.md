# Implementation plan

Sensor UART -> acquisition + checksum decoder -> normalized timestamped scans -> proximity candidate detector -> append-only recorder -> post-session replay.

QNX target: acquisition resource manager `/dev/lidar0`, independent monitor, independent recorder. Use bounded buffers and count dropped observations. Recorder backpressure must never block acquisition or monitoring. The monitor uses an independent periodic timer so sensor silence is detected without new input. Process restart must produce an explicit session discontinuity; never silently stitch tracks across restart.

The host monitoring/recording split is implemented in `bike360.pipeline`: detector remains independent of a spawned recorder, with bounded nonblocking handoff, fsync acknowledgements, explicit overflow/uncertainty counters, separate recorder generations and hash-chained journals. Recovery inserts discontinuity ticks for known retained-data gaps. This is host-level evidence; it has not yet been ported to QNX IPC or integrated with live serial acquisition.

Initial normalized JSONL scan: `type`, `t_ms`, `received_ms`, `tilt_deg`, `points` containing `angle_deg`, `range_m`, optional `valid`. This is a replay contract, not the D500 wire format. IMU freshness, sample confidence, sequence numbers and timestamp uncertainty must be added before live fusion. A tick carries `type: tick` and `received_ms`.

The protocol adapter now preserves confidence, raw sensor timestamps at packet level, normalized scan sequence, timing basis and fixed-mount assumption. `docs/protocol.md` documents the binary standard-frame decoder, full-revolution assembly and gaps. The portable C acquisition core and serial reader build and run on the host. The QNX resource-manager wrapper is implemented in source but awaits SDK compilation and target execution. `docs/recordings.md` specifies versioned integrity-checked export bundles. Shared incremental acquisition now connects serial/native input to monitoring and recoverable recording. The native bridge retries transport outages with independent ticks and explicit connection resets. No physical UART or sensor has been validated.

Proposed budgets (not measured guarantees): 150ms maximum accepted observation age, 250ms scan-loss threshold, 15 degree maximum tilt. Tune using full scan duration and measured transport behavior. A nominal 10Hz scanner has a 100ms revolution: OS scheduling cannot eliminate that acquisition delay. Scan-level timestamps do not imply simultaneous points. Add per-point timing when the vendor protocol permits it.

Geometry: mount x forward, y left, z up. Calibrate yaw, sensor-to-body offset and occluded sectors. Do not claim lane width or legal passing clearance from uncalibrated radial range. Tilt rejection reduces questionable readings but creates coverage gaps, which must be shown to the reviewer.

Hardware gates: confirm QNX SDP 8 image on exact Pi revision; confirm available UART and 230400 baud; check D500 voltage levels and pinout against vendor documentation (5V supply does not mean 5V UART logic); confirm USB bridge support if using USB; bench-test sustained battery output with sensor attached. Avoid assuming arbitrary USB adapters or cameras work on QNX.

QNX references:
- https://qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.interfacing/topic/rpi/rpi_GPIO_UART.html
- https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/overview.html

Hardware trial progression: measured stationary surfaces, moving target with stationary wearer, controlled walking pass, controlled cycling capture. Use reference measurements and synchronized footage to determine false triggers and missing coverage. Current code does not identify vehicles or estimate approach velocity.
