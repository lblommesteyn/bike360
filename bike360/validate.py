"""Produce a reproducible fixture report and explicitly host-only timing samples."""
import argparse
from dataclasses import asdict
from datetime import datetime, timezone
import json
import math
import platform
import time
from .recording import digest
from .replay import Config, Detector
from .session import replay
from .simulate import FAULTS, SCENARIOS, generate
from .wire_demo import demo


def report():
    cases = []
    processing = []
    for scene in SCENARIOS:
        for fault in FAULTS:
            rows = generate(scene, fault)
            result = replay(rows)
            result['summary']['synthetic'] = True
            detector = Detector()
            for row in rows:
                start = time.perf_counter_ns()
                detector.step(row)
                processing.append((time.perf_counter_ns() - start) / 1000)
            cases.append(dict(scene=scene, fault=fault, observations_sha256=digest(rows),
                              summary=result['summary']))
    wires = []
    for corrupt in (False, True):
        rows, metadata = demo(corrupt)
        summary = replay(rows)['summary']
        summary['synthetic'] = True
        wires.append(dict(corrupt=corrupt, summary=summary, metadata=metadata,
                          observations_sha256=digest(rows)))
    processing.sort()
    return dict(created_utc=datetime.now(timezone.utc).isoformat(), config=asdict(Config()),
                fixture_cases=cases, wire_cases=wires,
                host_timing=dict(python=platform.python_version(), os=platform.system(),
                                 architecture=platform.machine(), samples=len(processing),
                                 p99_step_us=processing[math.ceil(.99*len(processing))-1],
                                 max_step_us=processing[-1],
                                 meaning='One unisolated host run of Detector.step including validation; not QNX timing or a deadline guarantee'),
                limitations=['Synthetic fixtures only', 'No hardware capture', 'No vehicle classification',
                             'No measured body clearance', 'No synchronized IMU or sensor clock'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True)
    args = parser.parse_args()
    result = report()
    with open(args.output, 'w') as stream:
        json.dump(result, stream, indent=2, allow_nan=False)
    print(f'Wrote {len(result["fixture_cases"])} geometry cases and {len(result["wire_cases"])} wire cases to {args.output}')


if __name__ == '__main__':
    main()
