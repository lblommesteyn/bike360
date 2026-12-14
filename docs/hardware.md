# Target compatibility and bench plan

The user may own a Pi B+. Exact board identity is not confirmed.

- Original Raspberry Pi 1 Model B+ (2014): BCM2835, 700MHz 32-bit ARM11, 512MB. It cannot run the 64-bit QNX 8 target.
- Raspberry Pi 3 Model B+: a different 64-bit board. Do not assume the Pi 4 image or BSP works on it.
- Current project target: Raspberry Pi 4 Model B with the QNX SDP 8 BSP and exact serial interface validated.

Sources:
- https://www.raspberrypi.com/documentation/computers/sbcs.html
- https://developers.qnx.com/developers/docs/relnotes8.0/com.qnx.doc.release_notes/topic/sdp8_rn.html
- https://qnx.software/en/developers/get-started/board-support-packages

If Linux is already running on the board, read `/proc/device-tree/model` to identify it. A B+ could potentially serve as a Linux raw-byte logger using the capture utility, but its supported OS/Python/serial adapter and throughput would need testing. That would not satisfy the QNX target milestone. Keep the existing Pi allocation in the CAD budget until a supported board is confirmed. No new purchases made.

First bench session: inspect exact kit/revision and vendor pinout; boot the supported image; validate UART/USB bridge; preserve a short raw capture; decode and inspect CRC/drop statistics; measure fixed matte targets; check coordinate orientation using one target to the rider's left; test disconnect/reconnect and retained files. Only then attempt controlled moving-target recordings. Full body-relative clearance, wearable field of view and IMU fusion remain hardware work.
