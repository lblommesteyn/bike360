"""Versioned portable recordings with integrity and explicit provenance."""
import hashlib
import json
import math
from datetime import datetime, timezone

SCHEMA = 'bike360.recording.v1'


def digest(rows):
    # Browser JSON roundtrips turn 1.0 into 1. Canonicalize numeric values by
    # binary64 value, and tag every type to avoid number/string/list collisions.
    def canonical(value):
        if value is None:
            return ['null']
        if type(value) is bool:
            return ['bool', value]
        if type(value) in (int, float):
            if type(value) is int and abs(value) > 2**53 - 1:
                raise ValueError('recording integer exceeds browser-safe range')
            number = float(value)
            if not math.isfinite(number):
                raise ValueError('recording numbers must be finite')
            return ['number', (0.0 if number == 0 else number).hex()]
        if isinstance(value, str):
            return ['string', value]
        if isinstance(value, list):
            return ['array', [canonical(item) for item in value]]
        if isinstance(value, dict) and all(isinstance(k, str) for k in value):
            return ['object', [[key, canonical(value[key])] for key in sorted(value)]]
        raise ValueError('unsupported recording value')
    return hashlib.sha256(json.dumps(canonical(rows), ensure_ascii=True,
                                     separators=(',', ':'), allow_nan=False).encode()).hexdigest()


def bundle(rows, *, provenance='unknown', metadata=None):
    details = dict(metadata or {})
    details.setdefault('created_utc', datetime.now(timezone.utc).isoformat())
    details.update(provenance=provenance,
        coordinates='0 forward, 90 left, 180 rear, 270 right',
        observations_sha256=digest(rows))
    return dict(schema=SCHEMA, metadata=details, rows=rows)


def unpack(value):
    if not isinstance(value, dict) or value.get('schema') != SCHEMA:
        raise ValueError('unsupported recording schema')
    metadata = value.get('metadata')
    if not isinstance(metadata, dict) or not isinstance(value.get('rows'), list):
        raise ValueError('recording requires metadata object and rows array')
    if metadata.get('observations_sha256') != digest(value['rows']):
        raise ValueError('recording integrity check failed: observations changed')
    # Hash detects accidental change, not authenticity or trusted provenance.
    return value['rows'], metadata


def parse_text(text):
    def reject_constant(value):
        raise ValueError(f'non-finite JSON constant: {value}')
    try:
        value = json.loads(text, parse_constant=reject_constant)
    except json.JSONDecodeError:
        value = None
    if isinstance(value, dict) and 'schema' in value:
        rows, metadata = unpack(value)
        return rows, metadata
    rows = []
    for number, line in enumerate(text.splitlines(), 1):
        if line.strip():
            try:
                rows.append(json.loads(line, parse_constant=reject_constant))
            except ValueError as exc:
                raise ValueError(f'line {number}: {exc}') from exc
    return rows, dict(provenance='unknown_jsonl')
