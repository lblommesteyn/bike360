"""Shared replay service for the browser and automated verification."""
import math
from dataclasses import asdict
from .replay import Config, Detector


def replay(rows, config=None, calibration=None):
    if not isinstance(rows, list) or not rows or len(rows) > 10000:
        raise ValueError('recording must contain 1 to 10000 observations')
    detector = Detector(Config(**(config or {})), calibration=calibration)
    frames, events, ages = [], [], []
    for index, row in enumerate(rows):
        try:
            emitted = detector.step(row)
        except (ValueError, TypeError, KeyError, OverflowError) as exc:
            raise ValueError(f'observation {index + 1}: {exc}') from exc
        events.extend(emitted)
        if row['type'] == 'scan':
            age = float(row['received_ms']) - float(row['t_ms'])
            # Transport age of finite timestamps, not processing latency.
            if 0 <= age < float('inf'):
                ages.append(age)
        frames.append(dict(observation=row, events=emitted, health=detector.health,
                           active=detector.active, min_sensor_range_m=detector.minimum,
                           tracks=detector.tracks, display_observation=detector.observation))
    ending = detector.finish()
    events.extend(ending)
    # Include EOF closure in the last frame for parity with CLI results.
    frames[-1]['events'] = frames[-1]['events'] + ending
    ages.sort()
    return dict(frames=frames, events=events, config=asdict(detector.c), calibration=detector.calibration.to_dict(), summary=dict(
        observations=len(rows), scans=sum(r['type'] == 'scan' for r in rows),
        candidates=sum(e['type'] == 'candidate_start' for e in events),
        incomplete=sum(e['type'] == 'candidate_end' and e['incomplete'] for e in events),
        tracks=len({t['track_id'] for f in frames for t in f['tracks']}),
        max_concurrent_candidates=max(sum(t['active'] for t in f['tracks']) for f in frames),
        p99_observation_age_ms=ages[max(0, math.ceil(.99 * len(ages)) - 1)] if ages else None,
        synthetic=False))
