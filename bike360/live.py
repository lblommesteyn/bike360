"""Connect raw acquisition to independent monitoring and recoverable recording."""
import argparse
import json
import math
from pathlib import Path
from .acquisition import AcquisitionStream
from .pipeline import MonitoringPipeline, RecorderSupervisor
from .serial_source import SerialSource
from .native_source import ReconnectingNativeSource, file_chunks as native_file_chunks
from .replay import Config
from .calibration import Calibration


def run_session(chunks,directory,*,capacity=32,writer_delay_s=0,metadata=None,config=None,calibration=None):
    source_metadata=dict(metadata or {})
    source_metadata.update(timing_basis='host_receipt_proxy; sensor clock not synchronized',
                           orientation='assumed fixed level mount',input_contract='raw_chunk_and_observation_batches')
    recorder=RecorderSupervisor(directory,capacity=capacity,writer_delay_s=writer_delay_s,metadata=source_metadata)
    pipeline=MonitoringPipeline(recorder,config,calibration)
    stream=AcquisitionStream()
    source_status='completed'
    source_error=None
    try:
        recorder.start()
        try:
            for chunk in chunks:
                raw=bytes.fromhex(chunk['hex'])
                rows=stream.push(raw,chunk['received_ms'],chunk.get('discontinuity'),chunk.get('monitor_ms'))
                pipeline.process_batch(rows,raw_chunk=chunk)
                if chunk.get('discontinuity') in ('source_disconnected','source_error'):
                    source_status=chunk['discontinuity']
                elif raw:
                    source_status='completed'
        except KeyboardInterrupt:
            source_status='interrupted'
        except (OSError,ValueError,KeyError,TypeError) as exc:
            source_status='source_error'
            source_error=f'{type(exc).__name__}: {exc}'
            now=stream.last_monitor_ms if stream.last_monitor_ms is not None else 0
            chunk=dict(received_ms=now,hex='',discontinuity='source_error')
            pipeline.process_batch(stream.push(b'',now,'source_error'),raw_chunk=chunk)
        manifest=pipeline.finish()
        summary=dict(stream.finish(),source_status=source_status,source_error=source_error,
                     metadata=source_metadata,recorder=manifest['recorder'],
                     monitor_health=pipeline.detector.health,
                     observations_processed=manifest['observations_processed'],records_processed=manifest['records_processed'])
        with open(Path(directory)/'acquisition.json','x') as output:
            json.dump(summary,output,indent=2,allow_nan=False)
        return summary
    finally:
        if recorder.worker is not None:
            recorder.stop(graceful=False)


def file_chunks(path):
    with open(path) as stream:
        number=0
        while True:
            line=stream.readline(262145)
            if not line:
                return
            number+=1
            if len(line)>262144:
                raise ValueError(f'raw line {number} exceeds 256 KiB')
            if line.strip():
                try:
                    yield json.loads(line)
                except ValueError as exc:
                    raise ValueError(f'raw line {number}: {exc}') from exc


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    sources=parser.add_mutually_exclusive_group(required=True)
    sources.add_argument('--device',help='explicit serial device; no auto-discovery')
    sources.add_argument('--input',help='replay raw-chunk JSONL through the live processing path')
    sources.add_argument('--resource',help='local QNX raw resource, for example /dev/lidar0')
    parser.add_argument('--input-format',choices=('raw','native'),default='raw')
    parser.add_argument('--config',help='detector parameter JSON file')
    parser.add_argument('--calibration',help='mount calibration JSON file')
    parser.add_argument('--output-dir',required=True,help='new session directory')
    parser.add_argument('--seconds',type=float,default=15)
    parser.add_argument('--queue-size',type=int,default=32)
    parser.add_argument('--test-pty',action='store_true',help='pseudo-terminal test only; skips physical baud setup')
    parser.add_argument('--fixed-level-mount',action='store_true',required=True,
                        help='acknowledge that orientation is assumed, not measured')
    args=parser.parse_args()
    if not math.isfinite(args.seconds) or not 0<args.seconds<=3600:
        parser.error('--seconds must be in (0,3600]')
    if args.test_pty and not args.device:
        parser.error('--test-pty requires an explicitly selected pseudo-terminal device')
    if args.input_format!='raw' and not args.input:
        parser.error('--input-format applies only to --input')
    try:
        config=Config(**json.loads(Path(args.config).read_text())) if args.config else None
        calibration=Calibration.from_dict(json.loads(Path(args.calibration).read_text())) if args.calibration else None
    except (OSError,ValueError,TypeError) as exc:
        parser.error(str(exc))
    options=dict(capacity=args.queue_size,config=config,calibration=calibration)
    if args.input:
        reader=native_file_chunks if args.input_format=='native' else file_chunks
        result=run_session(reader(args.input),args.output_dir,**options,
                           metadata=dict(provenance='raw_file_unverified',source='native_protocol_file' if args.input_format=='native' else 'raw_file'))
    elif args.resource:
        source=ReconnectingNativeSource(args.resource)
        result=run_session(source.chunks(args.seconds),args.output_dir,**options,
                           metadata=dict(provenance='native_resource_unverified',source='local_QNX_resource'))
        result['source_supervision']=source.stats
        with open(Path(args.output_dir)/'source-cleanup.json','x') as output:
            json.dump(source.stats,output,indent=2)
    else:
        with SerialSource(args.device,test_pty=args.test_pty) as source:
            result=run_session(source.chunks(args.seconds),args.output_dir,**options,
                metadata=dict(provenance='synthetic_pty' if args.test_pty else 'serial_capture_unverified',source='pseudo_terminal' if args.test_pty else 'serial'))
        result['serial_restore_error']=source.restore_error
        with open(Path(args.output_dir)/'source-cleanup.json','x') as output:
            json.dump(dict(serial_restore_error=source.restore_error,source_state=source.state),output,indent=2)
    print(json.dumps(result,indent=2,allow_nan=False))
    if result['source_status']=='source_error':
        parser.exit(1)


if __name__=='__main__':
    main()
