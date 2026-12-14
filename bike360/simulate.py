"""Deterministic geometry fixtures, not evidence of real-world detection accuracy."""
import argparse
import json
import math
import random

SCENARIOS = ('close_pass', 'wide_pass', 'wall', 'two_passes', 'sparse_returns')
FAULTS = ('none', 'disconnect', 'delay', 'tilt', 'invalid_returns')


def generate(scenario='close_pass', fault='none', seed=360):
    if scenario not in SCENARIOS or fault not in FAULTS:
        raise ValueError('unknown scenario or fault')
    rng = random.Random(seed)
    rows = []
    for t in range(0, 12001, 100):
        # Fault window intersects the first pass. Ticks represent an independent monitor.
        broken = 4500 <= t < 5600
        if fault == 'disconnect' and broken:
            rows.append(dict(type='tick', received_ms=t + 5))
            continue
        points = []
        # Sparse far background gives the viewer a stable visual reference.
        for a in range(0, 360, 6):
            points.append(dict(angle_deg=a, range_m=5.5 + rng.uniform(-.03, .03)))
        windows = [(2500, 6500)]
        if scenario == 'two_passes':
            windows = [(1800, 4800), (7200, 10200)]
        if scenario == 'wall':
            # Persistent surface intentionally demonstrates a proximity false positive.
            for x in range(-15, 16):
                forward, lateral = x / 10, 1.0
                points.append(dict(angle_deg=math.degrees(math.atan2(lateral, forward)),
                                   range_m=math.hypot(forward, lateral)))
        else:
            for begin, end in windows:
                if begin <= t <= end:
                    center = -3.5 + 7 * (t - begin) / (end - begin)
                    lateral = 2.3 if scenario == 'wide_pass' else 1.05
                    for j in range(17):
                        forward = center + (j - 8) * .13
                        if scenario == 'sparse_returns' and j != 8:
                            continue
                        points.append(dict(angle_deg=math.degrees(math.atan2(lateral, forward)),
                                           range_m=math.hypot(forward, lateral) + rng.uniform(-.01, .01)))
        if fault == 'invalid_returns' and broken:
            for point in points:
                point['valid'] = False
        rows.append(dict(type='scan', t_ms=t - 300 if fault == 'delay' and broken else t,
                         received_ms=t + 5, tilt_deg=25 if fault == 'tilt' and broken else 2,
                         points=points))
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--scenario', choices=SCENARIOS, default='close_pass')
    parser.add_argument('--fault', choices=FAULTS, default='none')
    args = parser.parse_args()
    for row in generate(args.scenario, args.fault):
        print(json.dumps(row, allow_nan=False))


if __name__ == '__main__':
    main()
