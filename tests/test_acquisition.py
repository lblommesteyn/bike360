import itertools
import json
import os
from pathlib import Path
import pty
import tempfile
import termios
import threading
import time
import unittest
from bike360.acquisition import AcquisitionStream
from bike360.decode import convert
from bike360.journal import recover
from bike360.lidar import ScanAssembler
from bike360.live import run_session
from bike360.serial_source import SerialSource
from bike360.replay import Detector
from bike360.wire_demo import wire_chunks


class IncrementalTests(unittest.TestCase):
    def test_incremental_and_offline_share_identical_results(self):
        chunks=list(itertools.islice(wire_chunks(),36*8))
        offline,stats=convert(chunks)
        source=AcquisitionStream()
        online=[row for chunk in chunks for row in source.push(bytes.fromhex(chunk['hex']),chunk['received_ms'])]
        self.assertEqual(online,offline)
        self.assertEqual(source.finish(),stats)

    def test_empty_monitor_ticks_cannot_keep_a_partial_packet_alive(self):
        data=bytes.fromhex(next(wire_chunks())['hex'])
        source=AcquisitionStream()
        source.push(data[:20],0)
        for t in range(50,351,50):
            source.push(b'',t)
        source.push(data[20:],400)
        self.assertEqual(source.decoder.stats.packets,0)
        self.assertGreaterEqual(source.decoder.stats.discarded_bytes,20)

    def test_explicit_raw_gap_discards_partial_packet(self):
        data=bytes.fromhex(next(wire_chunks())['hex'])
        source=AcquisitionStream();source.push(data[:20],0)
        source.push(b'',1,'recording_gap');source.push(data[20:],2)
        self.assertEqual(source.decoder.stats.packets,0)

    def test_scan_point_storage_is_bounded(self):
        source=ScanAssembler(max_points=100)
        points=[dict(sensor_angle_deg=359.99,range_m=1,confidence=200,valid=True)]
        points.extend(dict(sensor_angle_deg=i*.001,range_m=1,confidence=200,valid=True) for i in range(300))
        source.feed(dict(discontinuity=0,points=points),0)
        self.assertLessEqual(len(source.points),100)
        self.assertEqual(source.overflows,1)

    def test_brief_corruption_is_not_hidden_by_missing_data_timeout(self):
        source=AcquisitionStream();monitor=Detector();events=[]
        for index,chunk in enumerate(wire_chunks(True)):
            for row in source.push(bytes.fromhex(chunk['hex']),index):
                events.extend(monitor.step(row))
        ends=[e for e in events if e['type']=='candidate_end']
        self.assertTrue(any(e['reason']=='invalid_stream' and e['incomplete'] for e in ends))
        self.assertEqual(monitor.health,'ok')


class LiveSessionTests(unittest.TestCase):
    def test_raw_bytes_and_observations_are_recoverable_together(self):
        chunks=list(itertools.islice(wire_chunks(),36*8))
        with tempfile.TemporaryDirectory() as root:
            directory=Path(root)/'live'
            result=run_session(chunks,directory,capacity=4096,metadata=dict(provenance='synthetic_wire_fixture'))
            self.assertEqual(result['decoder']['packets'],288)
            self.assertEqual(result['source_status'],'completed')
            self.assertEqual(result['recorder']['dropped'],0)
            paths=sorted(directory.glob('part-*.journal.jsonl'))
            retained=recover(paths,expected_count=result['records_processed'])
            self.assertEqual(retained['raw_chunks'],chunks)
            self.assertEqual(len(retained['entries']),len(chunks))
            self.assertTrue(any(r['type']=='scan' for r in retained['rows']))

    def test_source_failure_is_recorded_and_manifest_still_finishes(self):
        def broken_source():
            yield next(wire_chunks())
            raise OSError('injected read error')
        with tempfile.TemporaryDirectory() as root:
            directory=Path(root)/'live'
            result=run_session(broken_source(),directory)
            self.assertEqual(result['source_status'],'source_error')
            self.assertEqual(result['monitor_health'],'source_error')
            self.assertTrue((directory/'manifest.json').exists())
            self.assertIn('injected',result['source_error'])

    def test_recovered_raw_overflow_has_gap_markers(self):
        chunks=list(itertools.islice(wire_chunks(),36*8))
        with tempfile.TemporaryDirectory() as root:
            directory=Path(root)/'live'
            result=run_session(chunks,directory,capacity=1,writer_delay_s=.03)
            self.assertGreater(result['recorder']['dropped'],0)
            retained=recover(sorted(directory.glob('part-*.journal.jsonl')),expected_count=result['records_processed'])
            self.assertTrue(retained['gaps'])
            self.assertTrue(any(c.get('discontinuity')=='recording_gap' for c in retained['raw_chunks']))


class SerialTests(unittest.TestCase):
    def test_pty_streaming_and_terminal_restore(self):
        master,slave=pty.openpty()
        original=termios.tcgetattr(slave)
        data=b''.join(bytes.fromhex(c['hex']) for c in itertools.islice(wire_chunks(),36*8))
        errors=[]
        def writer():
            try:
                for offset in range(0,len(data),47):
                    os.write(master,data[offset:offset+47])
                    time.sleep(.003)
            except OSError as exc:
                errors.append(exc)
        thread=None
        try:
            with SerialSource(os.ttyname(slave),test_pty=True) as source:
                thread=threading.Thread(target=writer,daemon=True);thread.start()
                stream=AcquisitionStream()
                for chunk in source.chunks(1.5):
                    stream.push(bytes.fromhex(chunk['hex']),chunk['received_ms'],chunk.get('discontinuity'))
                thread.join(1)
                self.assertEqual(source.state,'duration_complete')
            self.assertFalse(errors)
            self.assertEqual(stream.decoder.stats.packets,288)
            self.assertGreater(stream.scans,0)
            restored=termios.tcgetattr(slave)
            # Darwin sets PENDIN when returning from raw to canonical mode.
            # The SDK identifies it as pending-input state, not configuration.
            # Compare every other flag, speed and control character exactly.
            state_flag=getattr(termios,'PENDIN',0)
            restored[3]&=~state_flag
            original[3]&=~state_flag
            self.assertEqual(restored,original)
            self.assertIsNone(source.restore_error)
        finally:
            os.close(master);os.close(slave)
            if thread is not None:
                thread.join(1)

    def test_pty_disconnect_is_explicit(self):
        master,slave=pty.openpty()
        try:
            with SerialSource(os.ttyname(slave),test_pty=True) as source:
                os.close(master);master=None
                chunks=list(source.chunks(.2))
                self.assertEqual(chunks[-1]['discontinuity'],'source_disconnected')
                self.assertEqual(source.state,'disconnected')
        finally:
            if master is not None:
                os.close(master)
            os.close(slave)
