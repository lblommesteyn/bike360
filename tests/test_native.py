import itertools
import os
import json
from pathlib import Path
import random
import pty
import termios
import threading
import time
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch
from bike360.acquisition import AcquisitionStream
from bike360.native_source import NativeProtocol, NativeSource, ReconnectingNativeSource
from bike360.replay import Detector
from bike360.wire_demo import wire_chunks


def record(sequence=1,received=10,monitor=10,epoch='0000000000000168',dropped=0,data=b''):
    return dict(schema='bike360.raw.v1',epoch=epoch,sequence=sequence,received_ms=received,
                monitor_ms=monitor,dropped_before=dropped,hex=data.hex())


class NativeProtocolTests(unittest.TestCase):
    def test_supervision_recovers_missing_path_and_disconnect(self):
        attempts=[]
        class Connection:
            def __init__(self,*args):pass
            def __enter__(self):
                attempts.append(1)
                if len(attempts)==1:raise FileNotFoundError(2,'missing resource')
                return self
            def __exit__(self,*args):pass
            def chunks(self,seconds):
                now=time.monotonic()*1000
                if len(attempts)==2:
                    yield dict(received_ms=now,monitor_ms=now,hex='',discontinuity='source_disconnected')
                else:
                    yield dict(received_ms=now,monitor_ms=now,hex='542c')
        with patch('bike360.native_source.NativeSource',Connection):
            source=ReconnectingNativeSource('/explicit',retry_seconds=.05,tick_seconds=.01)
            rows=list(source.chunks(.5))
        self.assertEqual(source.stats['open_attempts'],3)
        self.assertEqual(source.stats['connections'],2)
        self.assertEqual(source.stats['transport_failures'],2)
        self.assertEqual(sum(r.get('discontinuity')=='source_reset' for r in rows),2)
        self.assertEqual(rows[-1]['hex'],'542c')
        self.assertTrue(any(not r['hex'] and 'discontinuity' not in r for r in rows))

    def test_supervision_does_not_retry_invalid_protocol_or_permissions(self):
        for error in (ValueError('bad protocol'),PermissionError(13,'denied')):
            with self.subTest(error=error):
                with patch('bike360.native_source.NativeSource.__enter__',side_effect=error):
                    source=ReconnectingNativeSource('/explicit')
                    with self.assertRaises(type(error)):list(source.chunks(.2))
                    self.assertEqual(source.stats['open_attempts'],1)

    def test_missing_resource_keeps_ticking_and_stops_at_deadline(self):
        with tempfile.TemporaryDirectory() as root:
            source=ReconnectingNativeSource(str(Path(root)/'missing'),retry_seconds=.05,tick_seconds=.01)
            start=time.monotonic();rows=list(source.chunks(.13))
            self.assertLess(time.monotonic()-start,.5)
            self.assertGreaterEqual(source.stats['open_attempts'],2)
            self.assertEqual(sum(r.get('discontinuity')=='source_disconnected' for r in rows),1)
            self.assertTrue(all(not r['hex'] for r in rows))

    def test_all_json_split_boundaries(self):
        value=record(data=b'\x54\x2c')
        wire=(json.dumps(value)+'\n').encode()
        for split in range(len(wire)+1):
            source=NativeProtocol()
            rows=source.feed(wire[:split])+source.feed(wire[split:])
            self.assertEqual(rows[0]['hex'],'542c')
            source.finish()

    def test_gap_and_epoch_change_are_explicit(self):
        source=NativeProtocol()
        self.assertEqual(source.record(record())[0]['source_sequence'],1)
        rows=source.record(record(sequence=3,dropped=1))
        self.assertEqual(rows[0]['discontinuity'],'recording_gap')
        rows=source.record(record(epoch='0000000000000169',received=20,monitor=20))
        self.assertEqual(rows[0]['discontinuity'],'source_reset')

    def test_invalid_sequences_limits_and_partial_json(self):
        for value in (record(sequence=2),record(dropped=1),record(monitor=9),record(data=b'x'*513),
                      dict(record(),schema='wrong'),dict(record(),epoch='bad')):
            with self.subTest(value=value),self.assertRaises(ValueError):
                NativeProtocol().record(value)
        source=NativeProtocol();source.feed(b'{')
        with self.assertRaises(ValueError):source.finish()
        with self.assertRaises(ValueError):NativeProtocol().feed(b'x'*2049)

    def test_consumer_delay_is_not_hidden_by_source_timestamps(self):
        source=AcquisitionStream()
        detector=Detector()
        states=[]
        chunks=list(itertools.islice(wire_chunks(),36*5))
        for chunk in chunks:
            for row in source.push(bytes.fromhex(chunk['hex']),chunk['received_ms'],monitor_ms=chunk['received_ms']+1000):
                states.extend(e['state'] for e in detector.step(row) if e['type']=='health')
        self.assertIn('stale_or_invalid_time',states)
        self.assertNotIn('ok',states)
        self.assertFalse(detector.active)

    def test_timer_before_backlogged_source_data_is_supported(self):
        source=AcquisitionStream()
        source.push(b'',1000,monitor_ms=1000)
        source.push(bytes.fromhex(next(wire_chunks())['hex']),900,monitor_ms=1001)
        self.assertEqual(source.last_monitor_ms,1001)
        self.assertEqual(source.decoder.stats.packets,1)

    def test_nonblocking_resource_polling_includes_independent_ticks(self):
        with tempfile.TemporaryDirectory() as root:
            path=Path(root)/'raw-resource';os.mkfifo(path)
            guard=os.open(path,os.O_RDWR|os.O_NONBLOCK)
            errors=[]
            packet=bytes.fromhex(next(wire_chunks())['hex'])
            def writer():
                try:
                    for seq in (1,2):
                        received=time.monotonic()*1000
                        time.sleep(.08)
                        os.write(guard,(json.dumps(record(sequence=seq,received=received,monitor=received,data=packet))+'\n').encode())
                except OSError as exc:errors.append(exc)
            thread=threading.Thread(target=writer,daemon=True)
            try:
                with NativeSource(str(path)) as source:
                    thread.start();chunks=list(source.chunks(.3))
                thread.join(1)
                self.assertFalse(errors)
                self.assertEqual(sum(bool(c['hex']) for c in chunks),2)
                self.assertTrue(any(not c['hex'] for c in chunks))
                acquisition=AcquisitionStream()
                for c in chunks:acquisition.push(bytes.fromhex(c['hex']),c['received_ms'],c.get('discontinuity'),c['monitor_ms'])
                self.assertEqual(acquisition.decoder.stats.packets,2)
                self.assertIsNone(source.fd)
            finally:
                thread.join(1);os.close(guard)


class NativeCoreTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cc=shutil.which('cc')
        if cls.cc is None:raise unittest.SkipTest('C compiler unavailable')
        cls.temp=tempfile.TemporaryDirectory()
        cls.binary=str(Path(cls.temp.name)/'lidar-core')
        subprocess.run([cls.cc,'-std=c11','-Wall','-Wextra','-Werror','-Iqnx',
                        'qnx/lidar_packet.c','qnx/lidar_core.c','qnx/lidar_core_cli.c','-lm','-o',cls.binary],check=True)
        cls.serial_binary=str(Path(cls.temp.name)/'lidar-serial')
        subprocess.run([cls.cc,'-std=c11','-Wall','-Wextra','-Werror','-Iqnx',
                        'qnx/lidar_packet.c','qnx/lidar_core.c','qnx/serial_reader.c','qnx/lidar_serial_cli.c',
                        '-lm','-o',cls.serial_binary],check=True)

    @classmethod
    def tearDownClass(cls):cls.temp.cleanup()

    def test_native_framing_and_python_parity(self):
        rng=random.Random(360)
        wire=bytes(rng.randrange(256) for _ in range(1000))
        wire+=b''.join(bytes.fromhex(c['hex']) for c in itertools.islice(wire_chunks(),36*5))
        for chunk_size in (1,17,47,512):
            with self.subTest(size=chunk_size):
                result=subprocess.run([self.binary,'--chunk-size',str(chunk_size)],input=wire,capture_output=True,check=True)
                chunks=[json.loads(line) for line in result.stdout.splitlines()]
                status=json.loads(result.stderr)
                self.assertEqual(b''.join(bytes.fromhex(c['hex']) for c in chunks),wire)
                protocol=NativeProtocol();normalized=[]
                for chunk in chunks:normalized.extend(protocol.record(chunk))
                source=AcquisitionStream()
                for chunk in normalized:source.push(bytes.fromhex(chunk['hex']),chunk['received_ms'],monitor_ms=chunk['monitor_ms'])
                self.assertEqual(status['valid_packets'],source.decoder.stats.packets)
                self.assertEqual(status['crc_errors'],source.decoder.stats.crc_errors)
                self.assertEqual(status['discarded_bytes'],source.decoder.stats.discarded_bytes)

    def test_bounded_core_under_address_and_undefined_sanitizers(self):
        binary=str(Path(self.temp.name)/'native-core-check')
        subprocess.run([self.cc,'-std=c11','-Wall','-Wextra','-Werror','-Iqnx',
                        '-fsanitize=address,undefined','-fno-omit-frame-pointer',
                        'qnx/lidar_packet.c','qnx/lidar_core.c','tests/native_core_test.c','-lm','-o',binary],check=True)
        result=subprocess.run([binary],capture_output=True,text=True,check=True)
        self.assertIn('checks passed',result.stdout)

    def test_native_serial_reader_against_real_pseudo_terminal(self):
        master,slave=pty.openpty();original=termios.tcgetattr(slave)
        data=b''.join(bytes.fromhex(c['hex']) for c in itertools.islice(wire_chunks(),108))
        process=None;writer=None
        try:
            process=subprocess.Popen([self.serial_binary,'--device',os.ttyname(slave),'--test-pty','--seconds','1'],
                                     stdout=subprocess.PIPE,stderr=subprocess.PIPE)
            deadline=time.monotonic()+2
            while time.monotonic()<deadline and process.poll() is None and termios.tcgetattr(slave)[3]&termios.ICANON:
                time.sleep(.005)
            self.assertEqual(termios.tcgetattr(slave)[3]&termios.ICANON,0)
            def send():
                for i in range(0,len(data),47):
                    os.write(master,data[i:i+47]);time.sleep(.002)
            writer=threading.Thread(target=send,daemon=True);writer.start()
            stdout,stderr=process.communicate(timeout=4)
            writer.join(1)
            self.assertEqual(process.returncode,0,stderr.decode())
            status=json.loads(stderr)
            self.assertEqual(status['valid_packets'],108)
            chunks=NativeProtocol().feed(stdout)
            self.assertEqual(b''.join(bytes.fromhex(c['hex']) for c in chunks),data)
            restored=termios.tcgetattr(slave);mask=getattr(termios,'PENDIN',0)
            original[3]&=~mask;restored[3]&=~mask
            self.assertEqual(restored,original)
        finally:
            if process is not None and process.poll() is None:
                process.kill();process.communicate()
            if writer is not None:writer.join(1)
            os.close(master);os.close(slave)
