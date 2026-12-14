import json
from pathlib import Path
import tempfile
import time
import unittest
from bike360.journal import JournalWriter, inspect, recover
from bike360.pipeline import MonitoringPipeline, RecorderSupervisor
from bike360.replay import Detector


def scan(t):
    return dict(type='scan',t_ms=t,received_ms=t+5,tilt_deg=0,
                points=[dict(angle_deg=a,range_m=1) for a in (80,90,100)])


class JournalTests(unittest.TestCase):
    def test_torn_tail_preserves_verified_prefix_without_modifying_file(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'capture.jsonl'
            with JournalWriter(path,dict(session_id='test')) as journal:
                journal.append(dict(kind='observation',source_sequence=0,observation=scan(0)))
            with open(path,'ab') as stream:
                stream.write(b'{"partial":')
            original=path.read_bytes()
            result=inspect(path)
            self.assertEqual(len(result['records']),2)
            self.assertIsNotNone(result['error'])
            self.assertFalse(result['clean_end'])
            self.assertEqual(path.read_bytes(),original)

    def test_middle_tamper_stops_recovery(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'capture.jsonl'
            with JournalWriter(path,dict(session_id='test')) as journal:
                journal.append(dict(kind='observation',source_sequence=0,observation=scan(0)))
                journal.append(dict(kind='observation',source_sequence=1,observation=scan(100)))
            data=path.read_bytes().replace(b'"source_sequence":0',b'"source_sequence":9')
            path.write_bytes(data)
            result=inspect(path)
            self.assertEqual(len(result['records']),1)
            self.assertGreater(result['unread_bytes'],0)

    def test_recovery_marks_interior_and_trailing_gaps(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'capture.jsonl'
            with JournalWriter(path,dict(session_id='test')) as journal:
                for seq in (0,1,3):
                    journal.append(dict(kind='observation',source_sequence=seq,observation=scan(seq*100)))
            result=recover([path],expected_count=5)
            self.assertEqual(result['gaps'],[dict(first=2,last=2),dict(first=4,last=4)])
            self.assertEqual(sum(r.get('discontinuity')=='recording_gap' for r in result['rows']),2)
            d=Detector()
            events=[e for row in result['rows'] for e in d.step(row)]
            self.assertTrue(any(e.get('reason')=='recording_gap' and e['incomplete'] for e in events))

    def test_exclusive_create_and_mixed_session_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            paths=[Path(directory)/f'{i}.jsonl' for i in (1,2)]
            for i,path in enumerate(paths):
                with JournalWriter(path,dict(session_id=str(i))):
                    pass
            with self.assertRaises(FileExistsError):
                JournalWriter(paths[0],{})
            with self.assertRaises(ValueError):
                recover(paths)


class PipelineTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.recorder=None

    def tearDown(self):
        if self.recorder is not None and self.recorder.worker is not None:
            self.recorder.stop(graceful=False)
        self.temp.cleanup()

    def start(self,**options):
        self.recorder=RecorderSupervisor(Path(self.temp.name)/'session',**options)
        self.recorder.start()
        return MonitoringPipeline(self.recorder)

    def test_slow_recorder_overflow_does_not_stop_detection(self):
        pipeline=self.start(capacity=1,writer_delay_s=.1)
        started=time.monotonic()
        for t in range(0,1000,10):
            pipeline.process(scan(t))
        elapsed=time.monotonic()-started
        self.assertLess(elapsed,2)  # Would take ~10s if it waited on each write.
        self.assertTrue(pipeline.detector.active)
        self.assertGreater(self.recorder.dropped,0)
        manifest=pipeline.finish()
        self.assertEqual(manifest['observations_processed'],100)
        self.assertEqual(manifest['recorder']['accepted']+manifest['recorder']['dropped'],100)
        self.assertEqual(manifest['recorder']['accepted'],manifest['recorder']['acknowledged'])

    def test_abrupt_recorder_restart_preserves_monitor_identity(self):
        pipeline=self.start(capacity=16,writer_delay_s=.03)
        pipeline.process(scan(0));pipeline.process(scan(100))
        identifier=pipeline.detector.tracks[0]['track_id']
        self.recorder.restart()
        result=pipeline.process(scan(200))
        self.assertTrue(result['active'])
        self.assertEqual(pipeline.detector.tracks[0]['track_id'],identifier)
        manifest=pipeline.finish()
        self.assertEqual(manifest['recorder']['generation'],2)
        recovered=recover(self.recorder.paths,expected_count=3)
        self.assertEqual(recovered['entries'][-1]['source_sequence'],2)
        self.assertTrue(any(e['type']=='candidate_start' for e in manifest['events']))

    def test_writer_error_visible_but_sensor_monitor_stays_live(self):
        pipeline=self.start(capacity=4,fail_after=0)
        pipeline.process(scan(0))
        deadline=time.monotonic()+3
        while self.recorder.snapshot()['state']!='failed' and time.monotonic()<deadline:
            time.sleep(.01)
        self.assertEqual(self.recorder.snapshot()['state'],'failed')
        result=pipeline.process(scan(100))
        self.assertFalse(result['offered_to_recorder'])
        self.assertTrue(result['active'])
        self.assertEqual(result['sensor_health'],'ok')
        self.assertTrue(self.recorder.errors)

    def test_input_snapshot_is_not_mutated_by_caller(self):
        pipeline=self.start(capacity=4)
        row=scan(0);pipeline.process(row);row['points'][0]['range_m']=99
        pipeline.finish()
        records=recover(self.recorder.paths)['entries']
        self.assertEqual(records[0]['observation']['points'][0]['range_m'],1)
