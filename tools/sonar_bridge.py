#!/usr/bin/env python3
"""Relay the Arduino's serial port to a Bike360 safety core running elsewhere (e.g. QNX).

  python3 tools/sonar_bridge.py /dev/cu.usbmodem1101 127.0.0.1:7001

Bytes are passed through unchanged in both directions: lidar frames to the
monitor, state bytes back to the board. The monitor validates every frame, so
the bridge adds no parsing. If either side drops, the bridge closes both and
reconnects, and the monitor reports the gap as sensor lost.
"""
import os, select, socket, sys, termios, time, tty


def open_serial(path, baud=termios.B115200):
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    tty.setraw(fd)
    attrs = termios.tcgetattr(fd)
    attrs[4] = attrs[5] = baud
    attrs[2] |= termios.CLOCAL | termios.CREAD
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    return fd


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    dev, target = sys.argv[1], sys.argv[2]
    host, port = target.rsplit(":", 1)
    while True:
        ser = sock = None
        try:
            ser = open_serial(dev)
            sock = socket.create_connection((host, int(port)), timeout=3)
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            sock.setblocking(False)
            print(f"bridging {dev} <-> {target}", flush=True)
            up = down = 0
            last_report = time.monotonic()
            while True:
                r, _, _ = select.select([ser, sock], [], [], 1.0)
                if ser in r:
                    data = os.read(ser, 4096)
                    if not data:
                        raise OSError("serial closed")
                    sock.sendall(data)
                    up += len(data)
                if sock in r:
                    data = sock.recv(4096)
                    if not data:
                        raise OSError("monitor closed the connection")
                    os.write(ser, data)
                    down += len(data)
                if time.monotonic() - last_report > 10:
                    print(f"  {up} bytes to monitor, {down} bytes back", flush=True)
                    last_report = time.monotonic()
        except (OSError, socket.error) as e:
            print(f"link down: {e}; retrying", flush=True)
        finally:
            for c in (ser,):
                if c is not None:
                    try: os.close(c)
                    except OSError: pass
            if sock is not None:
                sock.close()
        time.sleep(0.1)   # reconnect fast: a restarted safety core is listening again within ms


if __name__ == "__main__":
    main()
