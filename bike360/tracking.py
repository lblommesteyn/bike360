"""Spatial surface clustering and bounded, deterministic multi-target association.

Tracks identify observed surfaces, not vehicles. Association is greedy and may be
ambiguous when surfaces overlap. Velocity is relative sensor-frame motion.
"""
from dataclasses import dataclass
import math


def clusters(points, config):
    """Group spatially connected rays with angular-locality constraints."""
    rays = {}
    nearby = []
    for point in points:
        angle, distance = point['angle_deg'] % 360, point['range_m']
        if (not point.get('valid', True) or not math.isfinite(angle)
                or not math.isfinite(distance) or not 0 < distance <= config.tracking_range_m
                or not config.sector_start <= angle <= config.sector_end
                or point.get('confidence', 255) < config.min_confidence):
            continue
        # Duplicated rays cannot inflate spatial support.
        key = round(angle * 10)  # At most one return per 0.1 degree bin.
        if key not in rays or distance < rays[key]['range_m']:
            radians = math.radians(angle)
            rays[key] = dict(angle_deg=angle, range_m=distance,
                             x=distance*math.cos(radians), y=distance*math.sin(radians),
                             body_clearance_proxy_m=point.get('body_clearance_proxy_m'))
    values = sorted(rays.values(), key=lambda p: p['angle_deg'])
    parents = list(range(len(values)))
    def root(i):
        while parents[i] != i:
            parents[i] = parents[parents[i]]
            i = parents[i]
        return i
    grid = {}
    for index, ray in enumerate(values):
        cell = (math.floor(ray['x']/config.cluster_gap_m), math.floor(ray['y']/config.cluster_gap_m))
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for other in grid.get((cell[0]+dx, cell[1]+dy), []):
                    previous = values[other]
                    if (abs(ray['angle_deg']-previous['angle_deg']) <= config.cluster_angle_gap_deg
                            and math.hypot(ray['x']-previous['x'], ray['y']-previous['y']) <= config.cluster_gap_m):
                        parents[root(index)] = root(other)
        grid.setdefault(cell, []).append(index)
        if ray['range_m'] <= config.distance_m:
            nearby.append(ray)
    grouped = {}
    for index, ray in enumerate(values):
        grouped.setdefault(root(index), []).append(ray)
    groups = list(grouped.values())
    result = []
    for group in groups:
        if len(group) < config.min_points:
            continue
        near = [p for p in group if p['range_m'] <= config.distance_m]
        proxies = [p['body_clearance_proxy_m'] for p in near if p['body_clearance_proxy_m'] is not None]
        result.append(dict(x=sum(p['x'] for p in group)/len(group),
                           y=sum(p['y'] for p in group)/len(group),
                           points=len(group), near_points=len(near),
                           min_range_m=min(p['range_m'] for p in group),
                           min_near_m=min((p['range_m'] for p in near), default=None),
                           body_clearance_proxy_m=min(proxies, default=None),
                           bounds=dict(x_min=min(p['x'] for p in group), x_max=max(p['x'] for p in group),
                                       y_min=min(p['y'] for p in group), y_max=max(p['y'] for p in group))))
    return result, nearby


@dataclass
class Track:
    id: int
    x: float
    y: float
    t_ms: float
    vx: float = 0
    vy: float = 0
    hits: int = 0
    misses: int = 0
    streak: int = 0
    active: bool = False
    minimum: object = None
    candidate_id: object = None
    proxy: object = None
    observed: bool = False
    ambiguous: bool = False
    surface: object = None


class Tracker:
    def __init__(self, config):
        self.config = config
        self.bank = {}
        self.next_id = 1
        self.next_candidate = 1

    def end(self, track, now, reason):
        result = []
        if track.active:
            result.append(dict(type='candidate_end', t_ms=now, track_id=track.id,
                               candidate_id=track.candidate_id, reason=reason,
                               min_sensor_range_m=track.minimum, incomplete=reason != 'clear',
                               body_clearance_proxy_m=track.proxy))
        track.active = False
        track.streak = 0
        track.minimum = None
        track.proxy = None
        track.candidate_id = None
        return result

    def reset(self, now, reason):
        result = []
        for track in self.bank.values():
            result.extend(self.end(track, now, reason))
        self.bank.clear()
        return result

    def update(self, points, acquired, received, partial_coverage=False):
        config = self.config
        surfaces, nearby = clusters(points, config)
        edges = []
        degrees_track, degrees_surface = {}, {}
        for track in self.bank.values():
            dt = (acquired-track.t_ms)/1000
            if acquired-track.t_ms > config.max_gap_ms:
                continue
            for index, surface in enumerate(surfaces):
                distance = math.hypot(surface['x']-track.x, surface['y']-track.y)
                predicted = math.hypot(surface['x']-(track.x+track.vx*dt),
                                       surface['y']-(track.y+track.vy*dt))
                if distance <= config.association_margin_m + config.max_track_speed_mps*max(0, dt):
                    edges.append((predicted, track.id, index))
                    degrees_track[track.id] = degrees_track.get(track.id, 0)+1
                    degrees_surface[index] = degrees_surface.get(index, 0)+1
        assigned, used = {}, set()
        for _, identifier, index in sorted(edges):
            if identifier not in assigned and index not in used:
                assigned[identifier] = index
                used.add(index)
        for index, surface in enumerate(surfaces):
            if index not in used:
                identifier = self.next_id
                self.next_id += 1
                self.bank[identifier] = Track(identifier, surface['x'], surface['y'], acquired)
                assigned[identifier] = index
        result = []
        for identifier, track in list(self.bank.items()):
            if identifier not in assigned:
                track.misses += 1
                track.streak = 0
                track.observed = False
                # An accepted scan with no near returns clears the proximity
                # interval only when the configured sector has no masked areas.
                if not nearby and not partial_coverage:
                    result.extend(self.end(track, received, 'clear'))
                if (track.misses > config.max_missed_frames
                        or acquired-track.t_ms > config.max_gap_ms):
                    result.extend(self.end(track, received, 'not_observed'))
                    del self.bank[identifier]
                continue
            index = assigned[identifier]
            surface = surfaces[index]
            dt = (acquired-track.t_ms)/1000
            if dt > 0:
                vx, vy = (surface['x']-track.x)/dt, (surface['y']-track.y)/dt
                norm = math.hypot(vx, vy)
                limit = min(1, config.max_track_speed_mps/max(norm, 1e-9))
                track.vx, track.vy = vx*limit, vy*limit
            track.x, track.y, track.t_ms = surface['x'], surface['y'], acquired
            track.hits += 1
            track.misses = 0
            track.observed = True
            track.surface = surface
            track.ambiguous = degrees_track.get(identifier, 0) > 1 or degrees_surface.get(index, 0) > 1
            if surface['near_points'] < config.min_points:
                reason = 'clear' if surface['min_range_m'] > config.distance_m and not partial_coverage else 'insufficient_support'
                result.extend(self.end(track, received, reason))
                continue
            track.streak += 1
            track.minimum = min(surface['min_near_m'], track.minimum if track.minimum is not None else math.inf)
            proxy = surface['body_clearance_proxy_m']
            if proxy is not None:
                track.proxy = min(proxy, track.proxy if track.proxy is not None else math.inf)
            if not track.active and track.streak >= config.confirm_frames:
                track.active = True
                track.candidate_id = self.next_candidate
                self.next_candidate += 1
                result.append(dict(type='candidate_start', t_ms=received, track_id=track.id,
                                   candidate_id=track.candidate_id, min_sensor_range_m=track.minimum,
                                   body_clearance_proxy_m=track.proxy, association_ambiguous=track.ambiguous))
        return result

    def snapshot(self):
        return [dict(track_id=t.id, x_m=t.x, y_m=t.y, vx_mps=t.vx, vy_mps=t.vy,
                     observed=t.observed, ambiguous=t.ambiguous, misses=t.misses,
                     active=t.active, candidate_id=t.candidate_id, min_sensor_range_m=t.minimum,
                     body_clearance_proxy_m=t.proxy, surface=t.surface)
                for t in self.bank.values()]
