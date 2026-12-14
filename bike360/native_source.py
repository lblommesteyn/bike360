"""Validate the native resource-manager raw protocol and poll its nonblocking stream.

Native and Python processes must be on the same host/monotonic clock domain.
This adapter does not synchronize remote clocks.
"""
import errno
import json
import math
import os
import re
import time


class NativeProtocol:
    def __init__(self):
        self.buffer=bytearray()
        self.epoch=None
        self.sequence=0

    def record(self,value,consumed_ms=None):
        if not isinstance(value,dict) or value.get('schema')!='bike360.raw.v1':
            raise ValueError('expected native raw protocol bike360.raw.v1')
        epoch=value.get('epoch')
        if not isinstance(epoch,str) or re.fullmatch(r'[0-9a-f]{16}',epoch) is None:
            raise ValueError('native epoch must contain 16 lowercase hexadecimal digits')
        sequence,dropped=value.get('sequence'),value.get('dropped_before')
        if any(type(v) is not int or not 0<=v<=2**53-1 for v in (sequence,dropped)) or sequence==0:
            raise ValueError('invalid native sequence/drop counters')
        received,monitor=value.get('received_ms'),value.get('monitor_ms')
        if any(type(v) not in (int,float) or not math.isfinite(v) or v<0 for v in (received,monitor)) or monitor<received:
            raise ValueError('invalid native source/consumer timestamps')
        if consumed_ms is not None:
            if type(consumed_ms) not in (int,float) or not math.isfinite(consumed_ms) or consumed_ms<monitor:
                raise ValueError('native source and consumer must share a monotonic clock')
            monitor=consumed_ms
        raw=value.get('hex')
        if not isinstance(raw,str) or len(raw)>1024 or len(raw)%2 or re.fullmatch(r'[0-9a-f]*',raw) is None:
            raise ValueError('native chunk must contain at most 512 hex-encoded bytes')
        reason=value.get('discontinuity')
        if reason not in (None,'source_disconnected','source_error'):
            raise ValueError('unsupported native source event')
        changed=self.epoch is not None and epoch!=self.epoch
        expected=1 if epoch!=self.epoch else self.sequence+1
        if sequence<expected or dropped!=sequence-expected:
            raise ValueError('native sequence/drop accounting is inconsistent')
        rows=[]
        if changed or dropped:
            rows.append(dict(received_ms=received,monitor_ms=monitor,hex='',
                             discontinuity='source_reset' if changed else 'recording_gap'))
        chunk=dict(received_ms=received,monitor_ms=monitor,hex=raw,
                   source_epoch=epoch,source_sequence=sequence,dropped_before=dropped)
        if reason:
            chunk['discontinuity']=reason
        rows.append(chunk)
        self.epoch,self.sequence=epoch,sequence
        return rows

    def feed(self,data,consumed_ms=None):
        if not isinstance(data,bytes):
            raise ValueError('native input must be bytes')
        result=[]
        for byte in data:
            self.buffer.append(byte)
            if len(self.buffer)>2048:
                raise ValueError('native JSON line exceeds 2048 bytes')
            if byte==10:
                result.extend(self.record(json.loads(self.buffer),consumed_ms))
                self.buffer.clear()
        return result

    def finish(self):
        if self.buffer:
            raise ValueError('native source ended with a partial JSON record')


class NativeSource:
    def __init__(self,path,tick_seconds=.05):
        if type(tick_seconds) not in (int,float) or not math.isfinite(tick_seconds) or not .001<=tick_seconds<=.1:
            raise ValueError('native poll tick must be between 1 and 100 ms')
        self.path,self.tick_seconds=path,tick_seconds
        self.fd=None

    def __enter__(self):
        self.fd=os.open(self.path,os.O_RDONLY|os.O_NONBLOCK)
        return self

    def __exit__(self,*args):
        if self.fd is not None:
            os.close(self.fd);self.fd=None

    def chunks(self,seconds):
        if self.fd is None or type(seconds) not in (int,float) or not math.isfinite(seconds) or not 0<seconds<=3600:
            raise ValueError('open native source and choose a duration in (0,3600] seconds')
        protocol=NativeProtocol()
        start=time.monotonic();last_emitted=start
        while time.monotonic()-start<seconds:
            try:
                data=os.read(self.fd,2048)
            except OSError as exc:
                if exc.errno in (errno.EAGAIN,errno.EWOULDBLOCK,errno.EINTR):
                    now=time.monotonic()
                    if now-last_emitted>=self.tick_seconds:
                        now_ms=now*1000
                        yield dict(received_ms=now_ms,monitor_ms=now_ms,hex='')
                        last_emitted=now
                    time.sleep(.005)
                    continue
                raise
            now=time.monotonic();now_ms=now*1000
            if not data:
                protocol.finish()
                yield dict(received_ms=now_ms,monitor_ms=now_ms,hex='',discontinuity='source_disconnected')
                return
            for chunk in protocol.feed(data,now_ms):
                yield chunk
                last_emitted=now
        protocol.finish()


def file_chunks(path):
    protocol=NativeProtocol()
    with open(path,'rb') as source:
        while True:
            data=source.read(2048)
            if not data:
                break
            yield from protocol.feed(data)
    protocol.finish()


class ReconnectingNativeSource:
    """Retry only transport failures; malformed protocol remains a fatal error.

    Each new open gets a fresh protocol cursor. An explicit reset prevents tracks
    or partial packets from crossing connections, including same-epoch reopens.
    """
    def __init__(self,path,retry_seconds=.25,tick_seconds=.05):
        if type(retry_seconds) not in (int,float) or not math.isfinite(retry_seconds) or not .05<=retry_seconds<=5:
            raise ValueError('retry interval must be between 50 ms and 5 seconds')
        NativeSource(path,tick_seconds)  # validate poll interval before starting
        self.path,self.retry_seconds,self.tick_seconds=path,retry_seconds,tick_seconds
        self.stats=dict(open_attempts=0,connections=0,transport_failures=0,last_error=None)

    def chunks(self,seconds):
        if type(seconds) not in (int,float) or not math.isfinite(seconds) or not 0<seconds<=3600:
            raise ValueError('choose a duration in (0,3600] seconds')
        deadline=time.monotonic()+seconds
        unavailable=False
        while time.monotonic()<deadline:
            self.stats['open_attempts']+=1
            try:
                with NativeSource(self.path,self.tick_seconds) as source:
                    self.stats['connections']+=1
                    now=time.monotonic()*1000
                    yield dict(received_ms=now,monitor_ms=now,hex='',discontinuity='source_reset')
                    unavailable=False
                    remaining=deadline-time.monotonic()
                    if remaining<=0:
                        return
                    disconnected=False
                    for chunk in source.chunks(remaining):
                        yield chunk
                        if chunk.get('discontinuity') in ('source_error','source_disconnected'):
                            disconnected=True
                            break
                    if not disconnected:
                        return
                    self.stats['transport_failures']+=1
                    unavailable=True
            except OSError as exc:
                # Permission/configuration errors must be fixed, not retried forever.
                if exc.errno not in (errno.ENOENT,errno.ENXIO,errno.EIO,errno.ENODEV,errno.EBADF):
                    raise
                self.stats['transport_failures']+=1
                self.stats['last_error']=f'{type(exc).__name__}: {exc}'
                if not unavailable:
                    now=time.monotonic()*1000
                    yield dict(received_ms=now,monitor_ms=now,hex='',discontinuity='source_disconnected')
                    unavailable=True
            retry_at=min(deadline,time.monotonic()+self.retry_seconds)
            while time.monotonic()<retry_at:
                time.sleep(min(self.tick_seconds,max(0,retry_at-time.monotonic())))
                now=time.monotonic()*1000
                yield dict(received_ms=now,monitor_ms=now,hex='')
