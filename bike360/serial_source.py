"""Read only the explicitly selected POSIX serial source; no device enumeration."""
import errno
import math
import os
import re
import select
import termios
import time


class SerialSource:
    def __init__(self,path,*,baud=230400,test_pty=False,tick_seconds=.05):
        if type(baud) is not int or baud<=0:
            raise ValueError('baud must be a positive integer')
        if not math.isfinite(tick_seconds) or not .001<=tick_seconds<=.1:
            raise ValueError('monitor tick must be between 1 and 100 milliseconds')
        self.path,self.baud,self.test_pty,self.tick_seconds=path,baud,test_pty,tick_seconds
        self.fd=None
        self.original=None
        self.state='closed'
        self.restore_error=None

    def __enter__(self):
        self.fd=os.open(self.path,os.O_RDONLY|os.O_NOCTTY|os.O_NONBLOCK)
        try:
            name=os.ttyname(self.fd)
            if self.test_pty and not (name.startswith('/dev/pts/') or re.fullmatch(r'/dev/ttys\d+',name)):
                raise ValueError('test_pty is restricted to pseudo-terminal paths')
            self.original=termios.tcgetattr(self.fd)
            attrs=termios.tcgetattr(self.fd)
            attrs[0]=attrs[1]=attrs[3]=0
            attrs[2]=termios.CLOCAL|termios.CREAD|termios.CS8
            if not self.test_pty:
                speed=getattr(termios,'B'+str(self.baud),None)
                if speed is None:
                    raise ValueError(f'this Python host exposes no B{self.baud}; use a supported serial host')
                attrs[4]=attrs[5]=speed
            attrs[6][termios.VMIN]=0
            attrs[6][termios.VTIME]=0
            termios.tcsetattr(self.fd,termios.TCSANOW,attrs)
            self.state='open'
            return self
        except Exception:
            os.close(self.fd)
            self.fd=None
            raise

    def chunks(self,seconds):
        if type(seconds) not in (int,float) or not math.isfinite(seconds) or not 0<seconds<=3600:
            raise ValueError('duration must be in (0,3600] seconds')
        if self.fd is None:
            raise ValueError('serial source must be opened first')
        start=time.monotonic_ns()
        while True:
            elapsed=(time.monotonic_ns()-start)/1e9
            if elapsed>=seconds:
                self.state='duration_complete'
                return
            try:
                ready,_,_=select.select([self.fd],[],[],min(self.tick_seconds,seconds-elapsed))
                data=os.read(self.fd,4096) if ready else b''
                if ready and not data:
                    self.state='disconnected'
                    yield dict(received_ms=(time.monotonic_ns()-start)/1e6,hex='',discontinuity='source_disconnected')
                    return
            except (OSError,termios.error) as exc:
                code=getattr(exc,'errno',None)
                if code is None and exc.args:
                    code=exc.args[0]
                if code in (errno.EINTR,errno.EAGAIN,errno.EWOULDBLOCK):
                    continue
                self.state='disconnected' if code in (errno.EIO,errno.ENXIO,errno.EBADF) else 'error'
                yield dict(received_ms=(time.monotonic_ns()-start)/1e6,hex='',
                           discontinuity='source_disconnected' if self.state=='disconnected' else 'source_error')
                return
            yield dict(received_ms=(time.monotonic_ns()-start)/1e6,hex=data.hex())

    def __exit__(self,*args):
        try:
            if self.fd is not None and self.original is not None:
                try:
                    termios.tcsetattr(self.fd,termios.TCSANOW,self.original)
                except (OSError,termios.error) as exc:
                    self.restore_error=str(exc)
        finally:
            if self.fd is not None:
                os.close(self.fd)
                self.fd=None
