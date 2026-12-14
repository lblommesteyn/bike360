# Native acquisition and QNX interface

The portable parser, bounded ring, JSON protocol and serial I/O build and run on the host. The QNX resource-manager wrapper is implemented but **has not compiled or run against QNX SDP 8**: the local build attempt fails because `qcc` is unavailable. Host sanitizer or pseudo-terminal tests do not satisfy that gate.

## Build

```sh
make -C qnx host
# After sourcing a licensed/configured QNX SDK environment:
make -C qnx qnx
```

Host outputs are `qnx/build/lidar-core` (binary stdin fixture harness) and `qnx/build/lidar-serial` (serial/PTY harness). QNX output is `qnx/build/lidar-resource-manager`, defaulting to the `gcc_ntoaarch64le` target. Change `QNX_VARIANT` for a different supported SDK target.

## Intended target use — not yet verified

Start the service in one target terminal, with the exact serial device verified for the board/image:

```sh
./lidar-resource-manager --device /dev/ser1
```

The service reads at 230400 baud, 8N1, no flow control. It does not send motor commands or auto-discover devices. It registers:

- `/dev/lidar0`: nonblocking JSONL raw chunks with timestamps, epoch, reader sequence and per-reader overwrite counts. Empty reads return `EAGAIN`; this prototype does not implement `io_notify`/blocking stream waits. Use the polling adapter, not a plain `cat` loop.
- `/dev/bike360-lidar-status`: one consistent JSON status snapshot per open. Small reads return slices of that same snapshot, then EOF. Reopen to refresh.

The source thread owns serial acquisition, including 50ms silence ticks. It does not write files. The main resource-manager thread services readers. A short mutex protects the fixed ring and counters; formatting raw messages happens outside the acquisition lock. Each reader has its own cursor and pending-message buffer, capped at 128 open clients. The ring retains 64 chunks of at most 512 bytes each. `ring_replacements` counts overwritten ring slots, not necessarily lost client data; `dropped_before` is the actual per-reader count of skipped chunks.

Python bridge use, on the same target/monotonic clock domain with the necessary Python packages available:

```sh
python3 -m bike360.live --resource /dev/lidar0 --output-dir runs/target-session --seconds 15 --fixed-level-mount
cat /dev/bike360-lidar-status
```

The Python bridge preserves raw input and feeds full-scan assembly, monitoring and the independent recorder. Source receipt time is separate from consumer time, so delayed ring data is not treated as fresh. Epoch changes/overwrites become explicit discontinuities. Remote clock synchronization is not implemented. Lost resource-manager connections currently end the capture explicitly; automatic reopen/supervision remains work.

## Host verification

`python3 -m unittest discover -s tests -v` includes:

- C core memory/undefined-behavior sanitizer checks, byte framing parity, malformed input, bounded storage, two independent cursors and overwritten-reader accounting.
- C serial reader exercising actual host pseudo-terminal file descriptors, plus terminal configuration restoration.
- Python serial reader tests for streaming, silence and disconnect.
- Nonblocking resource-protocol polling over a host FIFO, including monitor ticks and queued data older than the preceding timer tick.
- Slow-consumer rejection and epoch/drop/partial-message validation.

These tests cover the portable code and protocol, not QNX dispatch/OCB ABI, abilities, scheduling, native resource registration, shutdown behavior or hardware UART drivers. Target build and runtime tests are mandatory before using this as a demonstrated QNX acquisition service. No deadline guarantee is claimed.

The resource manager follows QNX's documented OCB/mount extension and read-handler model. References:
- https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/extend_ExtendingOCBstructures.html
- https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_attr_init.html
- https://qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.interfacing/topic/rpi/rpi_GPIO_UART.html
