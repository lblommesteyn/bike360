import unittest
from bike360.replay import Detector


def scan(t, distance=1.0, **fields):
    row = dict(type='scan', t_ms=t, received_ms=t + 5, tilt_deg=0,
               points=[dict(angle_deg=a, range_m=distance) for a in (80, 90, 100)])
    row.update(fields)
    return row


class ReplayTests(unittest.TestCase):
    def test_confirm_then_clear(self):
        d = Detector()
        self.assertFalse(any(e['type'] == 'candidate_start' for e in d.step(scan(0))))
        self.assertEqual(d.step(scan(100))[0]['type'], 'candidate_start')
        end = d.step(scan(200, 3))[0]
        self.assertEqual(end['reason'], 'clear')
        self.assertFalse(end['incomplete'])

    def test_gap_invalidates_active_event(self):
        d = Detector()
        d.step(scan(0)); d.step(scan(100))
        events = d.step(dict(type='tick', received_ms=400))
        self.assertEqual(events[-1]['reason'], 'missing')
        self.assertTrue(events[-1]['incomplete'])
        self.assertFalse(d.active)

    def test_stale_and_tilt_cannot_confirm(self):
        d = Detector()
        d.step(scan(0))
        d.step(scan(100, received_ms=300))
        self.assertFalse(d.active)
        self.assertEqual(d.health, 'stale_or_invalid_time')
        d.step(scan(400, tilt_deg=30))
        self.assertEqual(d.health, 'excessive_tilt')

    def test_sector_and_invalid_points(self):
        d = Detector()
        for t in (0, 100):
            d.step(scan(t, points=[dict(angle_deg=270, range_m=0.5)] * 3))
        self.assertFalse(d.active)
        for t in (200, 300):
            d.step(scan(t, points=[dict(angle_deg=90, range_m=float('nan'))] * 3))
        self.assertFalse(d.active)

    def test_backward_time_rejected(self):
        d = Detector(); d.step(scan(100))
        with self.assertRaises(ValueError):
            d.step(scan(0))

    def test_gap_between_scans_resets_confirmation(self):
        d = Detector(); d.step(scan(0))
        d.step(scan(500))
        self.assertFalse(d.active)
        d.step(scan(600))
        self.assertTrue(d.active)

    def test_duplicate_acquisition_invalidates(self):
        d = Detector(); d.step(scan(0))
        d.step(scan(0, received_ms=10))
        self.assertEqual(d.health, 'out_of_order')


if __name__ == '__main__':
    unittest.main()
