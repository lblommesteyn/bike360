# Planar mount calibration

Open **Mount calibration** in the replay lab. Configure yaw, sensor forward/left offsets, optional rectangular body half-dimensions and blocked angle intervals, then apply. The effective parameters are saved in recording metadata and reused on import. Raw observation rows stay unchanged.

Positive yaw rotates angles toward rider left. Existing raw converters may already apply mounting yaw; use zero here if that correction was already made. Offsets place the sensor relative to the centre of the body rectangle (positive forward/left). They do not change radial sensor range.

Masks use `start:end` intervals in rider-frame degrees, separated by commas. For example `150:210,330:15` masks a rear sector and a sector crossing zero. A mask excludes rays from detection and is shaded in the scan. Completely masked observations are marked unavailable, not clear. Partial coverage is explicit and event closure is conservative.

The optional body proxy computes the nearest planar distance from each observed point to an axis-aligned body rectangle after applying yaw and offsets. It is an estimate from assumed dimensions, not measured lateral passing clearance. It cannot correct pitch/roll, leaning, missing scan-plane surfaces, body movement or timing errors. It does not establish a legal passing-distance measurement.

Calibration parameters are assumptions until measured. No IMU calibration or motion compensation has been performed. Maximum bounds are enforced by both inputs and backend validation. Tests cover yaw, offsets, body proxy, masks crossing zero, invalid parameters, raw-data preservation and settings roundtrip.
