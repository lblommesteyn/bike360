import math
import unittest
from bike360.replay import Config, Detector
from bike360.session import replay
from bike360.calibration import Calibration


def surface(x, y, count=5):
    points = []
    for index in range(count):
        px = x+(index-(count-1)/2)*.05
        points.append(dict(angle_deg=math.degrees(math.atan2(y, px)) % 360,
                           range_m=math.hypot(px, y)))
    return points


def scan(t, points, **extra):
    return dict(type='scan', t_ms=t, received_ms=t+5, tilt_deg=0, points=points, **extra)


class TrackingTests(unittest.TestCase):
    def test_scattered_returns_cannot_confirm(self):
        d = Detector(Config(cluster_gap_m=.2))
        points = [dict(angle_deg=a, range_m=1) for a in (45,90,135)]
        for t in (0,100,200):
            d.step(scan(t, points))
        self.assertFalse(d.active)

    def test_duplicate_rays_cannot_inflate_support(self):
        d = Detector()
        for t in (0,100,200):
            d.step(scan(t, [dict(angle_deg=90, range_m=1)]*100))
        self.assertFalse(d.active)

    def test_unrelated_surfaces_do_not_share_confirmation(self):
        d = Detector(Config(association_margin_m=.05, max_track_speed_mps=.5))
        d.step(scan(0, surface(-.5, .9)))
        d.step(scan(100, surface(.5, .9)))
        self.assertFalse(d.active)
        d.step(scan(200, surface(.5, .9)))
        self.assertTrue(d.active)

    def test_two_simultaneous_surfaces_keep_distinct_ids(self):
        d = Detector(Config(cluster_gap_m=.15))
        for t in (0,100):
            events = d.step(scan(t, surface(-.7, .9)+surface(.7, .9)))
        starts = [e for e in events if e['type']=='candidate_start']
        self.assertEqual(len(starts), 2)
        self.assertEqual(len({e['track_id'] for e in starts}), 2)
        self.assertEqual(len({e['candidate_id'] for e in starts}), 2)

    def test_velocity_and_motion_preserve_id(self):
        d = Detector()
        for t in (0,100,200):
            d.step(scan(t, surface(t/1000,1)))
        self.assertEqual(len(d.tracks),1)
        self.assertEqual(d.tracks[0]['track_id'],1)
        self.assertAlmostEqual(d.tracks[0]['vx_mps'],1,places=3)

    def test_fault_resets_identity_and_closes_incomplete(self):
        d = Detector()
        d.step(scan(0,surface(0,1)));d.step(scan(100,surface(0,1)))
        events = d.step(dict(type='tick',received_ms=500))
        self.assertTrue(events[-1]['incomplete'])
        self.assertEqual(d.tracks,[])
        d.step(scan(600,surface(0,1)))
        self.assertNotEqual(d.tracks[0]['track_id'],1)

    def test_ambiguous_association_is_exposed(self):
        d = Detector(Config(cluster_gap_m=.1))
        d.step(scan(0,surface(-.5,1)+surface(.5,1)))
        d.step(scan(100,surface(-.45,1)+surface(.45,1)))
        self.assertTrue(all(t['ambiguous'] for t in d.tracks))


class CalibrationTests(unittest.TestCase):
    def test_yaw_rotation_and_body_proxy(self):
        calibration=Calibration(yaw_deg=90,sensor_left_m=.1,body_proxy_enabled=True)
        adjusted=calibration.apply(scan(0,[dict(angle_deg=0,range_m=1)]))
        point=adjusted['points'][0]
        self.assertAlmostEqual(point['angle_deg'],90)
        self.assertAlmostEqual(point['body_clearance_proxy_m'],.8)

    def test_masks_cross_zero_and_are_not_clear(self):
        calibration=Calibration(blocked_sectors=[[350,10],[80,100]])
        self.assertTrue(calibration.blocked(0));self.assertFalse(calibration.blocked(45))
        d=Detector(calibration=calibration)
        d.step(scan(0,surface(-.5,1)));d.step(scan(100,surface(-.5,1)))
        events=d.step(scan(200,surface(0,1)))
        self.assertEqual(d.health,'masked_coverage')
        self.assertTrue(any(e.get('incomplete') for e in events))

    def test_raw_observations_are_preserved(self):
        rows=[scan(0,surface(1,0))]
        result=replay(rows,calibration=dict(yaw_deg=90))
        self.assertEqual(result['frames'][0]['observation'],rows[0])
        self.assertNotEqual(result['frames'][0]['display_observation'],rows[0])

    def test_bad_calibration_rejected(self):
        for value in (dict(yaw_deg=float('nan')),dict(blocked_sectors=[[0,0]]),
                      dict(body_half_width_m=-1),dict(body_proxy_enabled='yes'),dict(unknown=1)):
            with self.subTest(value=value),self.assertRaises(ValueError):
                Calibration.from_dict(value)
