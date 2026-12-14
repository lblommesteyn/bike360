"""POSIX UART capture: preserve raw bytes and monotonic receipt times. Hardware untested."""
import argparse
import json
import os
import select
import termios
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device', required=True, help='explicit serial device path')
    parser.add_argument('--output', required=True, help='new .raw.jsonl file; never overwritten')
    parser.add_argument('--seconds', type=float, default=15)
    args = parser.parse_args()
    if not 0 < args.seconds <= 3600:
        parser.error('duration must be between 0 and 3600 seconds')
    if not hasattr(termios, 'B230400'):
        parser.error('this host exposes no B230400; use a supported Linux/QNX serial host')
    fd = os.open(args.device, os.O_RDONLY | os.O_NOCTTY | os.O_NONBLOCK)
    old = None
    try:
        old = termios.tcgetattr(fd)
        attrs = termios.tcgetattr(fd)
        attrs[0] = 0
        attrs[1] = 0
        attrs[2] = termios.CLOCAL | termios.CREAD | termios.CS8
        attrs[3] = 0
        attrs[4] = attrs[5] = termios.B230400
        attrs[6][termios.VMIN] = 0
        attrs[6][termios.VTIME] = 0
        termios.tcsetattr(fd, termios.TCSANOW, attrs)
        start = time.monotonic_ns()
        with open(args.output, 'x') as stream:
            while (time.monotonic_ns() - start) / 1e9 < args.seconds:
                ready, _, _ = select.select([fd], [], [], .05)
                data = os.read(fd, 4096) if ready else b''
                now = (time.monotonic_ns() - start) / 1e6
                stream.write(json.dumps(dict(received_ms=now, hex=data.hex())) + '\n')
                if ready and not data:
                    raise OSError('serial device returned EOF/disconnected')
    finally:
        try:
            if old is not None:
                termios.tcsetattr(fd, termios.TCSANOW, old)
        finally:
            os.close(fd)


if __name__ == '__main__':
    main()
