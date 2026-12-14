"""Explicit mounting assumptions; this is planar calibration, not motion correction."""
from dataclasses import asdict, dataclass, field
import math


@dataclass
class Calibration:
    yaw_deg: float = 0
    sensor_forward_m: float = 0
    sensor_left_m: float = 0
    body_half_length_m: float = 0.5
    body_half_width_m: float = 0.3
    body_proxy_enabled: bool = False
    blocked_sectors: list = field(default_factory=list)

    def __post_init__(self):
        for name in ('yaw_deg', 'sensor_forward_m', 'sensor_left_m', 'body_half_length_m', 'body_half_width_m'):
            value = getattr(self, name)
            if type(value) not in (int, float) or not math.isfinite(value):
                raise ValueError(f'{name} must be a finite number')
        if abs(self.yaw_deg) > 360 or abs(self.sensor_forward_m) > 5 or abs(self.sensor_left_m) > 5:
            raise ValueError('mount yaw/offset exceeds supported calibration range')
        if not 0 < self.body_half_length_m <= 3 or not 0 < self.body_half_width_m <= 3:
            raise ValueError('body half dimensions must be in (0, 3] metres')
        if type(self.body_proxy_enabled) is not bool:
            raise ValueError('body_proxy_enabled must be boolean')
        if not isinstance(self.blocked_sectors, list) or len(self.blocked_sectors) > 16:
            raise ValueError('blocked_sectors must be a list of at most 16 intervals')
        for interval in self.blocked_sectors:
            if (not isinstance(interval, (list, tuple)) or len(interval) != 2
                    or any(type(v) not in (int, float) or not math.isfinite(v) or not 0 <= v <= 360 for v in interval)
                    or interval[0] == interval[1]):
                raise ValueError('each blocked sector requires distinct start/end degrees in 0..360')

    @classmethod
    def from_dict(cls, value=None):
        if value is None:
            return cls()
        if not isinstance(value, dict):
            raise ValueError('calibration must be an object')
        try:
            return cls(**value)
        except TypeError as exc:
            raise ValueError(f'invalid calibration: {exc}') from exc

    def to_dict(self):
        return asdict(self)

    def blocked(self, angle):
        for start, end in self.blocked_sectors:
            if start < end and start <= angle <= end or start > end and (angle >= start or angle <= end):
                return True
        return False

    def apply(self, row):
        if row['type'] != 'scan':
            return row
        points = []
        for original in row['points']:
            point = dict(original)
            angle = (point['angle_deg'] + self.yaw_deg) % 360
            point['angle_deg'] = angle
            masked = math.isfinite(angle) and self.blocked(angle)
            point['masked'] = masked
            point['valid'] = original.get('valid', True) and not masked
            if self.body_proxy_enabled and math.isfinite(angle) and math.isfinite(point['range_m']):
                radians = math.radians(angle)
                x = point['range_m']*math.cos(radians) + self.sensor_forward_m
                y = point['range_m']*math.sin(radians) + self.sensor_left_m
                point['body_clearance_proxy_m'] = math.hypot(max(abs(x)-self.body_half_length_m, 0),
                                                            max(abs(y)-self.body_half_width_m, 0))
            points.append(point)
        return dict(row, points=points, partial_coverage=bool(self.blocked_sectors))
