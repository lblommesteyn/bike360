"""Manual affine video alignment. No automatic clock synchronization is implied."""
from dataclasses import asdict, dataclass
import math


@dataclass
class VideoAlignment:
    offset_seconds: float = 0
    rate: float = 1
    file_name: object = None

    def __post_init__(self):
        for name in ('offset_seconds','rate'):
            if type(getattr(self,name)) not in (int,float) or not math.isfinite(getattr(self,name)):
                raise ValueError(f'video {name} must be finite')
        if abs(self.offset_seconds)>86400 or not .5<=self.rate<=2:
            raise ValueError('video alignment requires offset within one day and rate in 0.5..2')
        if self.file_name is not None and (not isinstance(self.file_name,str) or len(self.file_name)>255):
            raise ValueError('video file_name must be a string of at most 255 characters')

    @classmethod
    def from_dict(cls,value=None):
        if value is None:
            return cls()
        if not isinstance(value,dict):
            raise ValueError('video_sync must be an object')
        try:
            return cls(**value)
        except TypeError as exc:
            raise ValueError(f'invalid video alignment: {exc}') from exc

    def to_dict(self):
        return asdict(self)

    def at(self,replay_seconds,duration_seconds):
        if any(type(v) not in (int,float) or not math.isfinite(v) for v in (replay_seconds,duration_seconds)):
            raise ValueError('replay and video duration must be finite')
        target=replay_seconds*self.rate+self.offset_seconds
        return target if 0<=target<duration_seconds else None
