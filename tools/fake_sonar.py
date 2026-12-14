#!/usr/bin/env python3
"""Pretend to be the Arduino sonar on a virtual serial port (test only).

Writes the same D500-format frames as arduino/bike360_sonar, through a
pseudo-terminal, so bike360d's real serial path is exercised. It prints the
device path to pass to `bike360d --serial`, and echoes the alert bytes the
service sends back.

Scenario loop: empty road, a car approaches and passes, a far car, then the
sensor goes silent (unplugged) and comes back. --corrupt flips bits in some
frames to exercise checksum rejection.
"""
import argparse, math, os, pty, random, select, struct, sys, time, tty


def crc8(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ (0x4D if crc & 0x80 else 0)) & 0xFF
    return crc


def frame(distance_mm: int, t_ms: int) -> bytes:
    conf = 200 if distance_mm > 0 else 0
    body = struct.pack("<BBHH", 0x54, 0x2C, 360, 17500)
    body += b"".join(struct.pack("<HB", distance_mm, conf) for _ in range(12))
    body += struct.pack("<HH", 18500, t_ms % 30000)
    return body + bytes([crc8(body)])


def scenario(t: float):
    """Return range in metres (None = no echo, 'silent' = unplugged) at t seconds."""
    t %= 24.0
    if t < 3:
        return None
    if t < 7:                       # close pass: 4.5 m -> 0.6 m -> gone
        p = (t - 3) / 4
        return 0.6 + 3.9 * abs(math.cos(p * math.pi)) if p < 0.85 else None
    if t < 10:
        return None
    if t < 13:                      # wide pass: never below 2.2 m
        p = (t - 10) / 3
        return 2.2 + 2.0 * abs(math.cos(p * math.pi))
    if t < 16:
        return None
    if t < 18.5:
        return "silent"
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--hz", type=float, default=16)
    ap.add_argument("--corrupt", type=float, default=0.0, help="fraction of frames to corrupt")
    ap.add_argument("--noise", type=float, default=0.03, help="range noise, metres")
    args = ap.parse_args()

    master, slave = pty.openpty()
    tty.setraw(slave)
    print(os.ttyname(slave), flush=True)
    start = time.monotonic()
    period = 1.0 / args.hz
    nxt = start
    last_cmd = None
    while True:
        now = time.monotonic()
        r, _, _ = select.select([master], [], [], max(0, nxt - now))
        if r:
            data = os.read(master, 64)
            if data and data[-1:] != last_cmd:
                last_cmd = data[-1:]
                print(f"{now - start:6.2f}s  service says {last_cmd.decode(errors='replace')}", file=sys.stderr, flush=True)
            continue
        nxt += period
        rng = scenario(now - start)
        if rng == "silent":
            continue
        mm = 0 if rng is None else max(30, int((rng + random.gauss(0, args.noise)) * 1000))
        f = bytearray(frame(mm, int((now - start) * 1000)))
        if args.corrupt and random.random() < args.corrupt:
            f[random.randrange(2, len(f) - 1)] ^= 0x10
        os.write(master, f)


if __name__ == "__main__":
    main()
