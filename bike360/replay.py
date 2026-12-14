"""Replay normalized observations; deliberately independent of sensor protocol."""
import argparse
import json
import math
from dataclasses import dataclass
from .recording import parse_text
from .tracking import Tracker
from .calibration import Calibration


@dataclass
class Config:
    distance_m: float = 1.5
    sector_start: float = 45
    sector_end: float = 135
    min_points: int = 3
    confirm_frames: int = 2
    max_age_ms: float = 150
    max_gap_ms: float = 250
    max_tilt_deg: float = 15
    cluster_gap_m: float = 0.65
    cluster_angle_gap_deg: float = 12
    tracking_range_m: float = 12
    association_margin_m: float = 0.75
    max_track_speed_mps: float = 12
    max_missed_frames: int = 2
    min_confidence: int = 1

    def __post_init__(self):
        for name in ('distance_m', 'max_age_ms', 'max_gap_ms', 'max_tilt_deg',
                     'cluster_gap_m', 'cluster_angle_gap_deg', 'tracking_range_m',
                     'association_margin_m', 'max_track_speed_mps'):
            value = getattr(self, name)
            if not isinstance(value, (float, int)) or not math.isfinite(value) or value <= 0:
                raise ValueError(f'{name} must be finite and positive')
        if not 0 <= self.sector_start < self.sector_end <= 360:
            raise ValueError('sector must satisfy 0 <= start < end <= 360')
        for name in ('min_points', 'confirm_frames'):
            value = getattr(self, name)
            if type(value) is not int or value < 1:
                raise ValueError(f'{name} must be a positive integer')
        if type(self.max_missed_frames) is not int or not 0 <= self.max_missed_frames <= 20:
            raise ValueError('max_missed_frames must be an integer in 0..20')
        if type(self.min_confidence) is not int or not 0 <= self.min_confidence <= 255:
            raise ValueError('min_confidence must be an integer in 0..255')
        if self.distance_m > self.tracking_range_m:
            raise ValueError('tracking range must include the proximity threshold')


class Detector:
    def __init__(self, config=None, calibration=None):
        self.c = config or Config()
        self.calibration = calibration if isinstance(calibration, Calibration) else Calibration.from_dict(calibration)
        self.observation = None
        self.last_scan = None
        self.last_now = None
        self.health = None
        self.streak = 0
        self.active = False
        self.minimum = None
        self.tracker = Tracker(self.c)

    @property
    def tracks(self):
        return self.tracker.snapshot()

    def _aggregate(self):
        self.active = any(t.active for t in self.tracker.bank.values())
        self.minimum = min((t.minimum for t in self.tracker.bank.values() if t.minimum is not None), default=None)
        self.streak = max((t.streak for t in self.tracker.bank.values()), default=0)

    def step(self, row):
        # Validate structure before mutating state, including frames rejected for age.
        if not isinstance(row, dict):
            raise ValueError('observation must be an object')
        kind = row['type']
        if kind not in ('scan', 'tick'):
            raise ValueError('expected scan or tick')
        if 'discontinuity' in row and (kind != 'tick' or row['discontinuity'] not in ('recording_gap','process_restart','source_reset','source_disconnected','source_error','invalid_stream')):
            raise ValueError('unsupported observation discontinuity')
        for key in ('received_ms', 't_ms', 'tilt_deg') if kind == 'scan' else ('received_ms',):
            if type(row.get(key)) not in (int, float):
                raise ValueError(f'{key} must be a number')
        if kind == 'scan':
            float(row['t_ms'])
            float(row['tilt_deg'])
            if not isinstance(row['points'], list) or len(row['points']) > 20000:
                raise ValueError('points must be a list with at most 20000 entries')
            for point in row['points']:
                if not isinstance(point, dict):
                    raise ValueError('point must be an object')
                if any(type(point.get(key)) not in (int, float) for key in ('angle_deg', 'range_m')):
                    raise ValueError('point angle and range must be numbers')
                float(point['angle_deg']); float(point['range_m'])
                if type(point.get('valid', True)) is not bool:
                    raise ValueError('point validity must be boolean')
                confidence = point.get('confidence', 255)
                if type(confidence) is not int or not 0 <= confidence <= 255:
                    raise ValueError('point confidence must be an integer in 0..255')
        now = float(row['received_ms'])
        if not math.isfinite(now) or (self.last_now is not None and now < self.last_now):
            raise ValueError('receipt time must be finite and monotonic')
        row = self.calibration.apply(row)
        self.observation = row
        self.last_now = now
        out = []

        def emit(kind, **fields):
            out.append(dict(type=kind, t_ms=now, **fields))

        def close(reason):
            out.extend(self.tracker.reset(now, reason))
            self._aggregate()

        def health(state):
            if self.health != state:
                emit('health', state=state)
                self.health = state

        if row.get('discontinuity'):
            health(row['discontinuity'])
            close(row['discontinuity'])
            return out

        if ((self.last_scan is None and kind == 'tick')
                or (self.last_scan is not None and now - self.last_scan > self.c.max_gap_ms)):
            health('missing')
            close('missing')
        if kind == 'tick':
            return out
        acquired = float(row['t_ms'])
        age = now - acquired
        if not math.isfinite(acquired) or age < 0 or age > self.c.max_age_ms:
            health('stale_or_invalid_time')
            close('stale_or_invalid_time')
            return out
        if self.last_scan is not None and acquired <= self.last_scan:
            health('out_of_order')
            close('out_of_order')
            return out
        self.last_scan = acquired
        tilt = float(row['tilt_deg'])
        if not math.isfinite(tilt) or abs(tilt) > self.c.max_tilt_deg:
            health('excessive_tilt')
            close('excessive_tilt')
            return out
        if row['points'] and not any(
                point.get('valid', True) and math.isfinite(point['angle_deg'])
                and math.isfinite(point['range_m']) and point['range_m'] > 0
                for point in row['points']):
            reason = 'masked_coverage' if all(p.get('masked', False) for p in row['points']) else 'invalid_returns'
            health(reason)
            close(reason)
            return out
        health('ok')
        out.extend(self.tracker.update(row['points'], acquired, now, row.get('partial_coverage', False)))
        self._aggregate()
        return out

    def finish(self):
        """Close an unfinished recording without inventing a clear observation."""
        events = self.tracker.reset(self.last_now, 'end_of_recording')
        self._aggregate()
        return events


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('recording')
    args = parser.parse_args()
    try:
        with open(args.recording) as stream:
            rows, metadata = parse_text(stream.read())
        detector = Detector(Config(**metadata.get('detector_config', {})), calibration=metadata.get('calibration'))
        for number, row in enumerate(rows, 1):
            try:
                for event in detector.step(row):
                    print(json.dumps(event, allow_nan=False))
            except (ValueError, KeyError, TypeError) as exc:
                raise ValueError(f'observation {number}: {exc}') from exc
    except (ValueError, OSError) as exc:
        raise SystemExit(str(exc)) from exc
    # EOF does not imply a clear scan; preserve the distinction from a completed pass.
    for event in detector.finish():
        print(json.dumps(event))


if __name__ == '__main__':
    main()
