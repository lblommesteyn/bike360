# Surface tracking

`bike360.tracking` clusters accepted rays by spatial connectivity with an angular-locality limit. Rays share at most one nearest return per 0.1-degree angular bin; duplicate points cannot inflate support. A spatial grid bounds neighbor searches over the configured sector. Defaults: 0.65m spatial gap, 12-degree angular neighbor gap, at least three rays, and a 12m tracking range. These are software policies pending real-data tuning.

Each observed surface has a track ID, sensor-relative centroid, bounding box, relative velocity, confidence support, and a separate candidate confirmation streak. Candidate IDs distinguish successive proximity intervals on a track. Association uses deterministic greedy matching to constant-velocity predictions, bounded by an absolute speed gate plus a position margin. Multiple feasible associations are exposed as ambiguous. This is not globally optimal assignment and cannot guarantee physical identity through overlaps, merges or occlusion.

Short misses can retain a track with `observed=false`, a missed-frame count and the last observed geometry. Those are held observations, not newly measured positions. The viewer uses dashed boxes and held badges. Sensor faults immediately close active candidates as incomplete and remove all tracks; the ID counter continues rather than silently reusing an old identity. A source/recording discontinuity also resets tracking.

Confirmation is per surface. Scattered near points and duplicate rays cannot collectively confirm a candidate. A valid, unmasked scan with no near returns can close a proximity interval as clear. Unsupported or lost surfaces can close as incomplete; the recorder makes no assertion that an unobserved vehicle has safely passed. Configured masks cause conservative incomplete endings where coverage cannot establish clearance.

Velocities describe changes in observed surface centroids in the sensor frame, capped by the association gate. They are not radar closing speeds or ego-motion-corrected object velocities. The algorithm still detects walls and other surfaces; it does not classify vehicles.

Tests cover simultaneous surfaces, disconnected returns, duplicated rays, per-track confirmation, motion continuity, ambiguity reporting, fault resets, plus all previous geometry/wire fixtures. New frames expose `tracks` and `display_observation`; original `observation` remains unchanged for replay/export.
