# D500 standard-frame adapter

Implemented November 3, 2026. This is a protocol-based implementation, not a validated hardware driver.

## Evidence and boundaries

Waveshare's D500 documentation identifies the sensor as STL-19P and links an LD19-family SDK. The vendor-linked SDK's `lipkg.hpp` and `lipkg.cpp` confirm standard-frame structure, CRC and angle interpolation. The independent Python and C implementations here use those protocol facts without copying the vendor implementation or ROS dependency. Only standard `54 2C` frames are accepted; the SDK also recognizes `54 EC`, which this prototype rejects. Extended/glass-detection frames require further documentation and hardware captures.

Sources:
- D500 documentation and SDK link: https://www.waveshare.com/wiki/D500_LiDAR_Kit
- Manufacturer STL-19P datasheet: https://files.waveshare.com/wiki/D500-LiDAR-Kit/LDROBOT_STL-19P_Datasheet_EN_v1.0(1).pdf
- Vendor-linked SDK archive: https://files.waveshare.com/upload/9/99/Ldrobot-lidar-ros2.zip
- Inspected archive SHA-256: `70a28573c807b53869ba9b4d1eddf3f951a0bd0018ac20099b93628470997dba`
- Independent published shared-format example used as CRC oracle: https://www.waveshare.com/wiki/D200_LiDAR_Kit (not a D500 capture).

The D500 wiki and datasheet disagree about the PWM pin state for internal speed control. Follow the exact kit revision's vendor guidance; we issue no motor-control commands. No serial hardware was connected or tested.

## Standard packet

| Offset | Bytes | Meaning |
|---|---:|---|
| 0 | 1 | Header 0x54 |
| 1 | 1 | Standard format/version and 12 points, 0x2C |
| 2 | 2 | Speed, degrees/second, little endian |
| 4 | 2 | First angle, hundredths of a degree |
| 6 | 36 | 12 x (distance uint16 mm, confidence uint8) |
| 42 | 2 | Last angle, hundredths of a degree |
| 44 | 2 | Raw device timestamp, retained without host synchronization |
| 46 | 1 | CRC-8 over bytes 0–45; polynomial 0x4D, init/xor-out 0, non-reflected |

Interpolate clockwise across angle wrap using `(end - start) mod 36000`, divided over 11 intervals. Preserve confidence. Mark distances outside 0.03–12m or zero confidence invalid. Confidence is not a calibrated probability. Additional parser sanity gates are 0 < speed <= 10000 degrees/s and <=30 degree packet arc; these are implementation policies, not published operating guarantees.

## Recovery and scan assembly

Stream parser retains fewer than 47 bytes between calls, accepts arbitrary chunk splits, and searches again after bad headers/checksums. A discontinuity counter prevents scan assembly from bridging discarded bytes. A >250ms raw chunk gap also drops partial packets. `finish()` counts trailing incomplete bytes.

Scan assembler waits for one wrap to establish the beginning, then requires another wrap before emitting a revolution. It rejects angle gaps >5 degrees and duplicate angles, drops scans intersecting byte discontinuities or packet-receipt gaps, and requires >=100 points. It never fabricates missing angles. First and last partial revolutions are discarded. These checks cannot establish coverage on all real scan rates/materials; tune them with real recordings.

Coordinate conversion: `rider_angle = (mount_yaw - clockwise_sensor_angle) mod 360`. Positive mount yaw points toward rider left. At zero yaw, sensor 270 degrees becomes rider 90 degrees (left). Mounting yaw must be measured; pitch/roll are not corrected.

## Timing and orientation

The sensor clock is NOT synchronized or unwrapped. The raw 16-bit field remains available in decoded packets; do not subtract it from a host clock. Scan `t_ms` uses the host receipt of its first retained point, and `received_ms` uses the final packet receipt. This yields a **receipt-span proxy**, not calibrated acquisition latency. Chunk buffering can hide timing; multiple packets in one chunk share a receipt timestamp. Metadata labels this explicitly.

Conversion requires `--fixed-level-mount`: `tilt_deg=0` is an explicit fixture/bench assumption, not an IMU reading. This path cannot validate a moving wearable. Production integration needs synchronized per-point timing, measured IMU orientation and freshness.

## Commands

```sh
# Capture on a supported POSIX host that exposes termios.B230400:
python3 -m bike360.capture --device /dev/ttyUSB0 --output bench.raw.jsonl --seconds 15

# Offline conversion; does not overwrite existing output:
python3 -m bike360.decode bench.raw.jsonl --fixed-level-mount --yaw-deg 0 --output bench.bike360.json
python3 -m bike360.replay bench.bike360.json

# Compile portable packet decoder locally; no QNX SDK needed:
cc -std=c11 -Wall -Wextra -Werror -DBIKE360_DECODER_MAIN qnx/lidar_packet.c -o /tmp/bike360-packet
```

Raw chunk JSONL contains `received_ms` from session-relative monotonic time and `hex` (empty on timer ticks). Raw bytes are always retained for audit. Capture opens only the explicitly supplied device, configures 230400/8N1/no flow control, emits timer records during silence, restores terminal attributes on normal exit and writes a new file exclusively. Hot unplug, sustained throughput, driver behavior and power-loss persistence require hardware tests. Some macOS Python builds do not expose B230400; the capture command exits with an explanation in that case.

The portable C core now includes bounded raw buffering, incremental framing, per-reader drop accounting and a tested POSIX serial reader. The QNX resource-manager source exposes raw and status endpoints; its SDK build and runtime remain unverified because local `qcc` is unavailable. See `qnx/README.md` and `docs/acquisition.md`.
