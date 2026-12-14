"""Construct synthetic standard frames to exercise the entire byte-to-replay path."""
import math
import struct
from .lidar import crc8
from .decode import convert


def wire_chunks(corrupt=False):
    for i in range(36 * 45):
        start = (i % 36) * 1000
        now = i * 100 / 36
        data = struct.pack('<BBHH', 0x54, 0x2c, 3600, start)
        center = -3.5 + 7 * (now - 700) / 2500
        for j in range(12):
            angle = (start + j * 917 / 11) / 100
            rider_angle = (-angle) % 360
            rad = math.radians(rider_angle)
            distance = 5500
            if 700 <= now <= 3200 and math.sin(rad) > .01:
                projected = 1.05 / math.sin(rad)
                forward = projected * math.cos(rad)
                if abs(forward - center) < 1.1:
                    distance = round(projected * 1000)
            data += struct.pack('<HB', distance, 200)
        data += struct.pack('<HH', start + 917, int(now) % 30000)
        data += bytes([crc8(data)])
        if corrupt and 1850 <= now < 1950:
            # Damage CRCs; do not forge a valid empty scan.
            data = data[:-1] + bytes([data[-1] ^ 0xff])
        yield dict(received_ms=now + 5, hex=data.hex())


def demo(corrupt=False):
    rows, stats = convert(wire_chunks(corrupt))
    return rows, dict(provenance='synthetic_wire_fixture', sensor='simulated STL-19P standard frames',
                      timing_basis='host_receipt_proxy', orientation='assumed fixed level mount',
                      **stats)


def main():
    import argparse
    import hashlib
    import json
    from .recording import bundle
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-prefix', required=True)
    parser.add_argument('--corrupt', action='store_true')
    args = parser.parse_args()
    chunks = list(wire_chunks(args.corrupt))
    raw = ''.join(json.dumps(row) + '\n' for row in chunks)
    rows, metadata = demo(args.corrupt)
    provenance = metadata.pop('provenance')
    recording = bundle(rows, provenance=provenance, metadata=dict(
        raw_sha256=hashlib.sha256(raw.encode()).hexdigest(), **metadata))
    # New outputs only; do not overwrite recordings.
    from contextlib import ExitStack
    with ExitStack() as stack:
        raw_file = stack.enter_context(open(args.output_prefix + '.raw.jsonl', 'x'))
        recording_file = stack.enter_context(open(args.output_prefix + '.bike360.json', 'x'))
        raw_file.write(raw)
        json.dump(recording, recording_file, allow_nan=False)
    print(f'Wrote {len(chunks)} synthetic packets and {len(rows)} normalized observations')


if __name__ == '__main__':
    main()
