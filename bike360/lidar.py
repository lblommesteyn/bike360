"""Independent STL-19P/LD19 standard-frame parser; see docs/protocol.md.

No vendor implementation is copied. Extended 0xEC frames are deliberately
unsupported. CRC validity is not proof of correct device selection or coverage.
"""
from dataclasses import asdict, dataclass
import math
import struct

PACKET_SIZE = 47


def crc8(data):
    value = 0
    for byte in data:
        value ^= byte
        for _ in range(8):
            value = ((value << 1) ^ (0x4D if value & 0x80 else 0)) & 0xFF
    return value


def decode_packet(data):
    if len(data) != PACKET_SIZE or data[:2] != b'\x54\x2c':
        raise ValueError('expected 47-byte standard 54 2C frame')
    if crc8(data[:-1]) != data[-1]:
        raise ValueError('CRC mismatch')
    speed, start = struct.unpack_from('<HH', data, 2)
    end, timestamp = struct.unpack_from('<HH', data, 42)
    span = (end - start) % 36000
    # Conservative input sanity gates, not manufacturer performance guarantees.
    if not 0 < speed <= 10000 or start >= 36000 or end >= 36000 or span > 3000:
        raise ValueError('invalid speed/angles or packet arc exceeds 30 degrees')
    points = []
    for index in range(12):
        distance, confidence = struct.unpack_from('<HB', data, 6 + index * 3)
        points.append(dict(sensor_angle_deg=(start + index * span / 11) / 100 % 360,
                           range_m=distance / 1000, confidence=confidence,
                           valid=30 <= distance <= 12000 and confidence > 0))
    return dict(speed_dps=speed, sensor_timestamp_ms=timestamp,
                start_angle_deg=start / 100, end_angle_deg=end / 100, points=points)


@dataclass
class Stats:
    packets: int = 0
    crc_errors: int = 0
    invalid_packets: int = 0
    discarded_bytes: int = 0
    trailing_bytes: int = 0


class StreamDecoder:
    """Byte-wise bounded framing; arbitrary split points and corrupt headers recover."""
    def __init__(self):
        self.buffer = bytearray()
        self.stats = Stats()
        self.discontinuity = 0

    def feed(self, data):
        result = []
        for byte in data:
            self.buffer.append(byte)
            while self.buffer:
                if self.buffer[0] != 0x54:
                    del self.buffer[0]
                    self.stats.discarded_bytes += 1
                    self.discontinuity += 1
                elif len(self.buffer) == 1:
                    break
                elif self.buffer[1] != 0x2C:
                    del self.buffer[0]
                    self.stats.discarded_bytes += 1
                    self.discontinuity += 1
                elif len(self.buffer) < PACKET_SIZE:
                    break
                else:
                    try:
                        packet = decode_packet(bytes(self.buffer))
                    except ValueError as exc:
                        if str(exc) == 'CRC mismatch':
                            self.stats.crc_errors += 1
                        else:
                            self.stats.invalid_packets += 1
                        del self.buffer[0]
                        self.stats.discarded_bytes += 1
                        self.discontinuity += 1
                    else:
                        packet['discontinuity'] = self.discontinuity
                        result.append(packet)
                        self.stats.packets += 1
                        self.buffer.clear()
        return result

    def finish(self):
        self.stats.trailing_bytes += len(self.buffer)
        self.buffer.clear()
        return asdict(self.stats)


class ScanAssembler:
    """Wait for a full revolution; never label a 12-point packet a full scan.

    Host receipt is a timing proxy, not synchronized sensor acquisition time.
    Assumes a fixed level mount; real IMU fusion is intentionally absent.
    """
    def __init__(self, yaw_deg=0, max_points=2048):
        if not math.isfinite(yaw_deg):
            raise ValueError('yaw must be finite')
        self.yaw = yaw_deg
        self.last_angle = None
        self.last_received = None
        self.epoch = None
        self.synced = False
        self.points = []
        self.started = None
        self.dropped_revolutions = 0
        self.sequence = 0
        if type(max_points) is not int or not 100<=max_points<=20000:
            raise ValueError('max_points must be in 100..20000')
        self.max_points=max_points
        self.overflows=0

    def reset(self):
        if self.points:
            self.dropped_revolutions += 1
        self.points = []
        self.synced = False
        self.last_angle = None
        self.started = None

    def feed(self, packet, received_ms):
        if not math.isfinite(received_ms) or received_ms < 0:
            raise ValueError('receipt time must be finite and nonnegative')
        if self.last_received is not None and received_ms < self.last_received:
            raise ValueError('raw chunk receipt times must be monotonic')
        if (self.epoch is not None and packet['discontinuity'] != self.epoch
                or self.last_received is not None and received_ms - self.last_received > 250):
            self.reset()
        self.epoch = packet['discontinuity']
        self.last_received = received_ms
        scans = []
        for point in packet['points']:
            angle = point['sensor_angle_deg']
            if self.last_angle is not None:
                step = (angle - self.last_angle) % 360
                if step > 5 or step == 0:
                    self.reset()
                elif angle < self.last_angle:
                    if self.synced and len(self.points) >= 100:
                        scans.append(dict(type='scan', t_ms=self.started, received_ms=received_ms,
                                          tilt_deg=0, points=self.points, sequence=self.sequence,
                                          timing_basis='host_receipt_proxy',
                                          tilt_basis='assumed_fixed_level_mount',
                                          scan_duration_ms=received_ms-self.started))
                        self.sequence += 1
                    self.points = []
                    self.synced = True
                    self.started = received_ms
            self.last_angle = angle
            if self.synced:
                if len(self.points)>=self.max_points:
                    self.overflows+=1
                    self.reset()
                    continue
                self.points.append(dict(angle_deg=(self.yaw - angle) % 360,
                                        range_m=point['range_m'], confidence=point['confidence'],
                                        valid=point['valid']))
        return scans
