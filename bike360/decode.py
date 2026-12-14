"""Convert timestamped raw chunks to a fixed-mount replay bundle (not live validated)."""
import argparse
import hashlib
import json
from pathlib import Path
from .acquisition import AcquisitionStream
from .recording import bundle


def convert(chunks, yaw_deg=0):
    stream=AcquisitionStream(yaw_deg)
    rows = []
    for index, chunk in enumerate(chunks):
        now = chunk['received_ms']
        if type(now) not in (int, float) or now < 0 or now != now or abs(now) == float('inf'):
            raise ValueError(f'chunk {index + 1}: invalid receipt timestamp')
        raw = bytes.fromhex(chunk['hex'])
        if len(raw) > 65536:
            raise ValueError('raw chunk exceeds 64 KiB')
        # Every receipt also advances the independent health monitor. A silent
        # device requires empty chunks from the capture timer, not a blocking read.
        rows.extend(stream.push(raw,now,chunk.get('discontinuity'),chunk.get('monitor_ms')))
    return rows, stream.finish()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', help='JSONL of received_ms and hex byte chunks')
    parser.add_argument('--output', required=True)
    parser.add_argument('--yaw-deg', type=float, default=0, help='sensor forward yaw, positive to rider left')
    parser.add_argument('--fixed-level-mount', action='store_true', required=True,
                        help='explicitly acknowledge no measured IMU orientation')
    args = parser.parse_args()
    raw = Path(args.capture).read_bytes()
    if len(raw) > 32 * 1024 * 1024:
        parser.error('capture exceeds 32 MiB; split it into sessions')
    try:
        chunks = [json.loads(line) for line in raw.decode().splitlines() if line.strip()]
        rows, stats = convert(chunks, args.yaw_deg)
        result = bundle(rows, provenance='raw_capture_unverified', metadata=dict(
            sensor='STL-19P standard frames; device identity unverified',
            raw_sha256=hashlib.sha256(raw).hexdigest(), yaw_deg=args.yaw_deg,
            timing_basis='host_receipt_proxy; sensor clock not synchronized',
            orientation='assumed fixed level mount; not wearable validated', **stats))
        with open(args.output, 'x') as stream:
            json.dump(result, stream, indent=2, allow_nan=False)
        print(json.dumps(stats, indent=2))
    except (ValueError, KeyError, TypeError, OSError) as exc:
        parser.exit(1, f'{exc}\n')


if __name__ == '__main__':
    main()
