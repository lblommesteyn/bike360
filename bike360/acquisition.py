"""Incremental byte-to-scan path shared by live and offline acquisition."""
from dataclasses import asdict
import math
from .lidar import ScanAssembler, StreamDecoder


class AcquisitionStream:
    def __init__(self, yaw_deg=0, gap_ms=250):
        if type(gap_ms) not in (int,float) or not math.isfinite(gap_ms) or gap_ms<=0:
            raise ValueError('gap_ms must be finite and positive')
        self.decoder=StreamDecoder()
        self.assembler=ScanAssembler(yaw_deg)
        self.gap_ms=gap_ms
        self.last_ms=None
        self.last_monitor_ms=None
        self.last_data_ms=None
        self.pending_since=None
        self.bytes_received=0
        self.chunks=0
        self.scans=0
        self.finished=False

    def discard_pending(self):
        if self.decoder.buffer:
            self.decoder.stats.discarded_bytes+=len(self.decoder.buffer)
            self.decoder.buffer.clear()
            self.decoder.discontinuity+=1
        self.pending_since=None
        self.assembler.reset()

    def push(self,data,received_ms,discontinuity=None,monitor_ms=None):
        if self.finished:
            raise ValueError('acquisition stream has already finished')
        if not isinstance(data,(bytes,bytearray)) or len(data)>65536:
            raise ValueError('chunk must contain at most 65536 bytes')
        monitor_ms=received_ms if monitor_ms is None else monitor_ms
        if (any(type(v) not in (int,float) or not math.isfinite(v) or v<0 for v in (received_ms,monitor_ms))
                or monitor_ms<received_ms or self.last_monitor_ms is not None and monitor_ms<self.last_monitor_ms
                or data and self.last_data_ms is not None and received_ms<self.last_data_ms):
            raise ValueError('data timestamps and consumer timestamps must be finite, ordered and monotonic')
        if discontinuity not in (None,'recording_gap','source_reset','process_restart','source_disconnected','source_error'):
            raise ValueError('unsupported raw stream discontinuity')
        if (discontinuity or self.last_data_ms is not None and data and received_ms-self.last_data_ms>self.gap_ms
                or self.pending_since is not None and monitor_ms-self.pending_since>self.gap_ms):
            self.discard_pending()
        self.last_ms=received_ms
        self.last_monitor_ms=monitor_ms
        if data:
            self.last_data_ms=received_ms
        self.bytes_received+=len(data)
        self.chunks+=1
        tick=dict(type='tick',received_ms=monitor_ms)
        if discontinuity:
            tick['discontinuity']=discontinuity
        rows=[tick]
        before=self.decoder.discontinuity
        packets=self.decoder.feed(data)
        if self.decoder.buffer:
            if self.pending_since is None or packets or before!=self.decoder.discontinuity:
                self.pending_since=received_ms
        else:
            self.pending_since=None
        epoch=before
        for packet in packets:
            if packet['discontinuity']!=epoch:
                rows.append(dict(type='tick',received_ms=monitor_ms,discontinuity='invalid_stream'))
                epoch=packet['discontinuity']
            scans=self.assembler.feed(packet,received_ms)
            for scan in scans:
                if monitor_ms!=received_ms:
                    scan['source_received_ms']=scan['received_ms']
                    scan['received_ms']=monitor_ms
            rows.extend(scans)
            self.scans+=len(scans)
        if self.decoder.discontinuity!=epoch:
            rows.append(dict(type='tick',received_ms=monitor_ms,discontinuity='invalid_stream'))
            self.assembler.reset()
        return rows

    def snapshot(self):
        return dict(decoder=asdict(self.decoder.stats),dropped_revolutions=self.assembler.dropped_revolutions,
                    scan_overflows=self.assembler.overflows,bytes_received=self.bytes_received,
                    raw_chunks=self.chunks,scans=self.scans,last_received_ms=self.last_ms,last_monitor_ms=self.last_monitor_ms)

    def finish(self):
        if not self.finished:
            self.decoder.finish()
            if self.assembler.points:
                self.assembler.dropped_revolutions+=1
            self.assembler.points=[]
            self.finished=True
        return self.snapshot()
