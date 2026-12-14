"""Independent monitoring plus a supervised recorder with a bounded handoff queue."""
import argparse
from collections import deque
from dataclasses import asdict
import json
import multiprocessing as mp
from pathlib import Path
import queue
import time
import uuid
from .journal import JournalWriter, recover
from .recording import bundle
from .replay import Config, Detector
from .simulate import SCENARIOS, generate


def _writer_main(inbox, acknowledgements, path, metadata, delay_s, fail_after):
    try:
        with JournalWriter(path, metadata) as writer:
            acknowledgements.put(dict(type='ready'))
            count = 0
            while True:
                record = inbox.get()
                if record is None:
                    writer.append(dict(kind='end', observations=count))
                    acknowledgements.put(dict(type='stopped'))
                    return
                if fail_after is not None and count >= fail_after:
                    raise OSError('injected recorder write failure')
                if delay_s:
                    time.sleep(delay_s)
                writer.append(record)
                acknowledgements.put(dict(type='ack', source_sequence=record['source_sequence']))
                count += 1
    except Exception as exc:
        acknowledgements.put(dict(type='error', message=f'{type(exc).__name__}: {exc}'))


class RecorderSupervisor:
    def __init__(self, directory, *, capacity=16, writer_delay_s=0, fail_after=None, metadata=None):
        if type(capacity) is not int or not 1 <= capacity <= 4096:
            raise ValueError('queue capacity must be in 1..4096')
        if not 0 <= writer_delay_s <= 5:
            raise ValueError('writer delay must be in 0..5 seconds')
        self.directory = Path(directory)
        self.directory.mkdir(parents=True, exist_ok=False)
        self.capacity, self.delay, self.fail_after = capacity, writer_delay_s, fail_after
        self.metadata = dict(metadata or {})
        self.metadata['session_id'] = str(uuid.uuid4())
        self.context = mp.get_context('spawn')
        self.worker = None
        self.inbox = self.acks = None
        self.generation = 0
        self.paths = []
        self.accepted = self.acknowledged = self.dropped = self.uncertain = 0
        self.pending = set()
        self.errors = []
        self.state = 'not_started'

    def start(self, timeout=5):
        if self.worker is not None and self.worker.is_alive():
            raise RuntimeError('recorder already running')
        self.generation += 1
        path = self.directory / f'part-{self.generation:04d}.journal.jsonl'
        self.inbox = self.context.Queue(maxsize=self.capacity)
        self.acks = self.context.Queue(maxsize=self.capacity+4)
        self.worker = self.context.Process(target=_writer_main, args=(
            self.inbox, self.acks, str(path), dict(self.metadata, generation=self.generation),
            self.delay, self.fail_after))
        self.worker.start()
        self.paths.append(path)
        self.state = 'starting'
        deadline = time.monotonic()+timeout
        while self.state == 'starting' and time.monotonic() < deadline:
            self.poll()
            if not self.worker.is_alive():
                break
            time.sleep(.005)
        if self.state != 'recording':
            self.stop(graceful=False)
            raise RuntimeError('recorder did not become ready: '+str(self.errors))

    def poll(self):
        if self.acks is not None:
            while True:
                try:
                    value = self.acks.get_nowait()
                except queue.Empty:
                    break
                if value['type'] == 'ready':
                    self.state = 'recording'
                elif value['type'] == 'ack':
                    if value['source_sequence'] in self.pending:
                        self.pending.remove(value['source_sequence'])
                        self.acknowledged += 1
                elif value['type'] == 'error':
                    self.errors.append(value['message'])
                    self.state = 'failed'
                elif value['type'] == 'stopped':
                    self.state = 'stopped'
        if self.worker is not None and not self.worker.is_alive() and self.state in ('recording','starting'):
            self.state = 'failed'

    def offer(self, record):
        """Never wait for storage or queue capacity on the monitoring path."""
        self.poll()
        if self.state != 'recording':
            self.dropped += 1
            return False
        try:
            self.inbox.put_nowait(record)
        except queue.Full:
            self.dropped += 1
            return False
        self.pending.add(record['source_sequence'])
        self.accepted += 1
        return True

    def stop(self, graceful=True, timeout=5):
        if self.worker is None:
            return
        deadline = time.monotonic()+timeout
        sent = False
        while graceful and self.worker.is_alive() and time.monotonic() < deadline:
            self.poll()
            if not sent:
                try:
                    self.inbox.put_nowait(None)
                    sent = True
                except queue.Full:
                    pass
            self.worker.join(.005)
        if self.worker.is_alive():
            self.worker.terminate()
            self.worker.join(2)
            if self.worker.is_alive():
                self.worker.kill()
                self.worker.join(2)
        self.poll()
        self.uncertain += len(self.pending)
        self.pending.clear()
        for channel in (self.inbox, self.acks):
            channel.cancel_join_thread()
            channel.close()
        self.inbox = self.acks = None
        self.worker.close()
        self.worker = None
        if self.state != 'failed':
            self.state = 'stopped' if graceful and sent else 'interrupted'

    def restart(self):
        self.stop(graceful=False)
        self.start()

    def snapshot(self):
        self.poll()
        return dict(state=self.state, capacity=self.capacity, accepted=self.accepted,
                    acknowledged=self.acknowledged, dropped=self.dropped,
                    pending=len(self.pending), unacknowledged_at_stop=self.uncertain,
                    generation=self.generation, errors=list(self.errors))


class MonitoringPipeline:
    def __init__(self, recorder, config=None, calibration=None, event_capacity=4096):
        self.recorder = recorder
        self.detector = Detector(config, calibration)
        self.recorder.metadata.update(detector_config=asdict(self.detector.c),
                                      calibration=self.detector.calibration.to_dict())
        self.sequence = 0
        self.observations_processed = 0
        self.event_capacity = event_capacity
        self.events = deque(maxlen=event_capacity)
        self.evicted_events = 0

    def remember(self, events):
        for event in events:
            if len(self.events) == self.event_capacity:
                self.evicted_events += 1
            self.events.append(event)

    def process(self, row):
        return self.process_batch([row])

    def process_batch(self,rows,raw_chunk=None):
        if not isinstance(rows,list) or not rows:
            raise ValueError('monitoring batch requires at least one observation')
        snapshot=json.loads(json.dumps(dict(rows=rows,raw_chunk=raw_chunk),allow_nan=False))
        rows,raw_chunk=snapshot['rows'],snapshot['raw_chunk']
        events=[]
        for row in rows:
            events.extend(self.detector.step(row))
        self.remember(events)
        record = dict(kind='observation' if raw_chunk is None and len(rows)==1 else 'acquisition', source_sequence=self.sequence,
                      events=events, sensor_health=self.detector.health,
                      recorder_dropped_total=self.recorder.dropped)
        if record['kind']=='observation':
            record['observation']=rows[0]
        else:
            record['observations']=rows
            record['raw_chunk']=raw_chunk
        retained = self.recorder.offer(record)
        self.sequence += 1
        self.observations_processed+=len(rows)
        return dict(events=events, offered_to_recorder=retained,
                    sensor_health=self.detector.health, active=self.detector.active)

    def finish(self):
        self.remember(self.detector.finish())
        self.recorder.stop()
        manifest = dict(session_id=self.recorder.metadata['session_id'], observations_processed=self.observations_processed,
                        records_processed=self.sequence,
                        recorder=self.recorder.snapshot(), events=list(self.events),
                        evicted_monitor_events=self.evicted_events,
                        detector_config=asdict(self.detector.c), calibration=self.detector.calibration.to_dict(),
                        files=[p.name for p in self.recorder.paths])
        with open(self.recorder.directory/'manifest.json','x') as stream:
            json.dump(manifest,stream,indent=2,allow_nan=False)
        return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-dir',required=True,help='new directory; never overwrite an existing session')
    parser.add_argument('--scene',choices=SCENARIOS,default='close_pass')
    parser.add_argument('--queue-size',type=int,default=8)
    parser.add_argument('--writer-delay-ms',type=float,default=2)
    parser.add_argument('--crash-at',type=int,default=45,help='source observation index; -1 disables injection')
    parser.add_argument('--recover',action='store_true',help='also write recovered-prefix bundle')
    args=parser.parse_args()
    recorder=RecorderSupervisor(args.output_dir,capacity=args.queue_size,
                               writer_delay_s=args.writer_delay_ms/1000,
                               metadata=dict(provenance='synthetic_geometry'))
    pipeline=MonitoringPipeline(recorder)
    try:
        recorder.start()
        for index,row in enumerate(generate(args.scene)):
            if index==args.crash_at:
                recorder.restart()
            pipeline.process(row)
            time.sleep(.003)  # Demo pacing only, not the acquisition/monitoring path.
        manifest=pipeline.finish()
        if args.recover:
            recovered=recover(recorder.paths,expected_count=manifest['records_processed'])
            recording=bundle(recovered['rows'],provenance='recovered_synthetic_journal',metadata=dict(
                calibration=manifest['calibration'],detector_config=manifest['detector_config'],
                recovery={k:v for k,v in recovered.items() if k not in ('rows','entries','raw_chunks')},
                supervisor=manifest['recorder']))
            with open(recorder.directory/'recovered.bike360.json','x') as stream:
                json.dump(recording,stream,allow_nan=False)
        print(json.dumps(dict(observations_processed=manifest['observations_processed'],
                              recorder=manifest['recorder'],monitor_events=len(manifest['events'])),indent=2))
    finally:
        if recorder.worker is not None:
            recorder.stop(graceful=False)


if __name__=='__main__':
    main()
