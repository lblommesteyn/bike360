# Recording formats

Normalized plain JSONL remains supported. Each row is a scan or a monitor tick. Additive metadata fields are preserved. Plain JSONL has unknown provenance when imported without a bundle.

Preferred portable format: `.bike360.json`, containing `schema: bike360.recording.v1`, a `metadata` object and a `rows` array. Metadata records creation UTC, declared provenance, coordinate convention and an SHA-256 of canonical normalized observations. Wire conversion also records the raw file hash, mounting yaw, timing assumptions, fixed-level orientation assumption and error/drop counts.

Integrity hashing uses a fully type-tagged JSON tree with sorted object keys. Numeric values use Python's binary64 `float.hex()` representation, treating integer/float equivalents and signed zero identically so browser JSON serialization preserves integrity. Integers beyond the browser-safe range and nonfinite numbers are rejected. Hashing uses ASCII JSON escapes and compact separators. The hash detects accidental changes; it is not a signature, trusted identity or evidence that the recording came from hardware. Declared provenance remains unverified.

The browser supports plain JSONL and versioned JSON bundles. A bundle with an incorrect observation hash is rejected. Import errors keep the prior session available. Recording size is limited to 8MiB in the browser/API and 10,000 normalized observations per replay; long raw captures should be split. Metadata can contain technical calibration notes; do not store personal location data unless you intend to export it.

Event reports include effective detector configuration, source metadata, counts and transitions. The threshold is a proximity setting, not a legal passing-distance determination. Synthetic data retains its synthetic provenance when exported as a bundle. Plain JSONL intentionally omits bundle metadata; use bundle export to retain it.
