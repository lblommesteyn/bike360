"""Append-only, hash-chained journals with explicit prefix recovery.

Recovery never edits the source. A valid prefix is evidence of retained records,
not evidence that all measurements were recorded or the session ended cleanly.
"""
import hashlib
import json
import os
from pathlib import Path

SCHEMA = 'bike360.journal.v1'
ROOT = '0' * 64
MAX_LINE_BYTES = 4 * 1024 * 1024


def _encoded(value):
    return json.dumps(value, sort_keys=True, separators=(',', ':'), allow_nan=False).encode()


def _hash(value):
    return hashlib.sha256(_encoded(value)).hexdigest()


class JournalWriter:
    def __init__(self, path, metadata):
        self.stream = open(path, 'xb')
        self.previous = ROOT
        self.sequence = 0
        try:
            self.append(dict(kind='header', metadata=metadata))
        except Exception:
            self.stream.close()
            raise

    def append(self, payload):
        record = dict(schema=SCHEMA, journal_sequence=self.sequence,
                      previous_sha256=self.previous, payload=payload)
        record['sha256'] = _hash(record)
        data = _encoded(record) + b'\n'
        if len(data) > MAX_LINE_BYTES:
            raise ValueError('journal record exceeds 4 MiB')
        self.stream.write(data)
        self.stream.flush()
        os.fsync(self.stream.fileno())
        # Acknowledge only after flush+fsync succeeds.
        self.previous = record['sha256']
        self.sequence += 1
        return record['sha256']

    def close(self):
        self.stream.close()

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.close()


def inspect(path):
    previous, sequence, valid_bytes = ROOT, 0, 0
    records = []
    error = None
    with open(path, 'rb') as stream:
        while True:
            line = stream.readline(MAX_LINE_BYTES + 1)
            if not line:
                break
            try:
                if len(line) > MAX_LINE_BYTES or not line.endswith(b'\n'):
                    raise ValueError('oversized or torn trailing record')
                record = json.loads(line)
                if not isinstance(record, dict):
                    raise ValueError('journal entry must be an object')
                claimed = record.pop('sha256')
                if (record['schema'] != SCHEMA or record['journal_sequence'] != sequence
                        or record['previous_sha256'] != previous or _hash(record) != claimed):
                    raise ValueError('journal chain or integrity check failed')
                payload = record['payload']
                if not isinstance(payload, dict) or sequence == 0 and payload.get('kind') != 'header':
                    raise ValueError('journal must begin with a metadata header')
                records.append(payload)
                previous = claimed
                sequence += 1
                valid_bytes += len(line)
            except (ValueError, KeyError, TypeError) as exc:
                error = str(exc)
                break
    return dict(path=str(path), records=records, valid_bytes=valid_bytes,
                unread_bytes=Path(path).stat().st_size-valid_bytes, error=error,
                clean_end=bool(records and records[-1].get('kind') == 'end' and error is None))


def recover(paths, expected_count=None):
    """Merge retained observations across recorder generations; report every gap."""
    rows, entries, sources, raw_chunks, session_id = [], [], [], [], None
    previous_sequence = -1
    gaps = []
    for path in paths:
        result = inspect(path)
        sources.append({key:value for key,value in result.items() if key != 'records'})
        records = result['records']
        if not records or records[0].get('kind') != 'header':
            raise ValueError(f'no valid header in {path}')
        current_id = records[0]['metadata']['session_id']
        if session_id is None:
            session_id = current_id
        if current_id != session_id:
            raise ValueError('cannot merge journals from different sessions')
        for record in records[1:]:
            if record.get('kind') not in ('observation','acquisition'):
                continue
            observations=[record['observation']] if record['kind']=='observation' else record['observations']
            if not isinstance(observations,list) or not observations:
                raise ValueError('journal acquisition requires observations')
            seq = record['source_sequence']
            if type(seq) is not int or seq <= previous_sequence:
                raise ValueError('source sequences must increase across recorder generations')
            if seq > previous_sequence + 1:
                gaps.append(dict(first=previous_sequence+1, last=seq-1))
                rows.append(dict(type='tick', received_ms=observations[0]['received_ms'],
                                 discontinuity='recording_gap'))
                if record.get('raw_chunk') is not None:
                    raw_chunks.append(dict(received_ms=observations[0]['received_ms'],hex='',discontinuity='recording_gap'))
            rows.extend(observations)
            if record.get('raw_chunk') is not None:
                raw_chunks.append(record['raw_chunk'])
            entries.append(record)
            previous_sequence = seq
    if expected_count is not None:
        if type(expected_count) is not int or expected_count < previous_sequence+1:
            raise ValueError('expected observation count is inconsistent with retained source sequences')
        if expected_count > previous_sequence+1:
            gaps.append(dict(first=previous_sequence+1,last=expected_count-1))
            if rows:
                rows.append(dict(type='tick',received_ms=rows[-1]['received_ms'],discontinuity='recording_gap'))
            if raw_chunks:
                raw_chunks.append(dict(received_ms=raw_chunks[-1]['received_ms'],hex='',discontinuity='recording_gap'))
    return dict(rows=rows, entries=entries, raw_chunks=raw_chunks, sources=sources, gaps=gaps, session_id=session_id,
                caveat='Trailing losses require the supervisor manifest; journal prefixes alone cannot prove completeness.')


def main():
    import argparse
    from .recording import bundle
    parser=argparse.ArgumentParser(description=__doc__)
    commands=parser.add_subparsers(dest='command',required=True)
    check=commands.add_parser('inspect');check.add_argument('path')
    restore=commands.add_parser('recover');restore.add_argument('directory');restore.add_argument('--output',required=True)
    restore.add_argument('--raw-output',help='optional recovered raw-chunk JSONL; new file only')
    args=parser.parse_args()
    if args.command=='inspect':
        result=inspect(args.path)
        print(json.dumps({**{k:v for k,v in result.items() if k!='records'},'verified_records':len(result['records'])},indent=2))
        return
    directory=Path(args.directory)
    paths=sorted(directory.glob('part-*.journal.jsonl'))
    if not paths:
        parser.error('no recorder generation journals found')
    manifest_path=directory/'manifest.json'
    manifest=json.loads(manifest_path.read_text()) if manifest_path.exists() else None
    if manifest is not None and manifest.get('files')!=[p.name for p in paths]:
        parser.error('generation files do not match the supervisor manifest')
    result=recover(paths,expected_count=manifest.get('records_processed',manifest['observations_processed']) if manifest else None)
    if manifest is not None and manifest['session_id']!=result['session_id']:
        parser.error('manifest session does not match recovered journal session')
    metadata=dict(inspect(paths[0])['records'][0]['metadata'])
    provenance=metadata.pop('provenance','unknown')
    metadata['recovery']={k:v for k,v in result.items() if k not in ('rows','entries','raw_chunks')}
    if manifest is not None:
        metadata['supervisor']=manifest['recorder']
    recording=bundle(result['rows'],provenance='recovered_'+provenance,metadata=metadata)
    if args.raw_output:
        if not result['raw_chunks']:
            parser.error('no raw chunks were retained in these journals')
        with open(args.raw_output,'x') as stream:
            for chunk in result['raw_chunks']:
                stream.write(json.dumps(chunk,allow_nan=False)+'\n')
    with open(args.output,'x') as stream:
        json.dump(recording,stream,allow_nan=False)
    retained_observations=sum(1 if entry['kind']=='observation' else len(entry['observations']) for entry in result['entries'])
    print(json.dumps(dict(retained_records=len(result['entries']),retained_observations=retained_observations,
                          recovered_observations_including_gap_markers=len(result['rows']),
                          explicit_gaps=result['gaps'],manifest_available=manifest is not None),indent=2))


if __name__=='__main__':
    main()
