import json
import subprocess
import sys
import unittest
from bike360.session import replay
from bike360.simulate import generate, SCENARIOS, FAULTS


class SessionTests(unittest.TestCase):
    def test_scenario_expectations(self):
        expected = dict(close_pass=1, wide_pass=0, wall=1, two_passes=2, sparse_returns=0)
        for scene, count in expected.items():
            with self.subTest(scene=scene):
                result = replay(generate(scene))
                self.assertEqual(result['summary']['candidates'], count)
                json.dumps(result, allow_nan=False)
        wall = replay(generate('wall'))
        self.assertEqual(wall['events'][-1]['reason'], 'end_of_recording')
        self.assertTrue(wall['events'][-1]['incomplete'])

    def test_faults_close_candidate_as_incomplete_and_recover(self):
        states = dict(disconnect='missing', delay='stale_or_invalid_time',
                      tilt='excessive_tilt', invalid_returns='invalid_returns')
        for fault, state in states.items():
            with self.subTest(fault=fault):
                result = replay(generate(fault=fault))
                self.assertTrue(any(e.get('state') == state for e in result['events']))
                self.assertTrue(any(e.get('reason') == state and e['incomplete'] for e in result['events']))
                self.assertEqual(result['frames'][-1]['health'], 'ok')

    def test_all_fixture_combinations_and_roundtrip(self):
        for scene in SCENARIOS:
            for fault in FAULTS:
                rows = generate(scene, fault)
                first = replay(rows)
                again = replay(json.loads(json.dumps(rows)))
                self.assertEqual(first, again)

    def test_threshold_changes_result(self):
        rows = generate('wide_pass')
        self.assertEqual(replay(rows)['summary']['candidates'], 0)
        self.assertEqual(replay(rows, {'distance_m': 2.5})['summary']['candidates'], 1)

    def test_malformed_observations_and_config(self):
        for rows in ([], [None], [dict(type='garbage', received_ms=0)],
                     [dict(type='tick', received_ms='20')]):
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                replay(rows)
        with self.assertRaises(ValueError):
            replay(generate(), {'distance_m': -1})

    def test_cli_and_service_parity(self):
        with open('examples/pass.jsonl') as stream:
            rows = [json.loads(line) for line in stream if line.strip()]
        output = subprocess.check_output([sys.executable, '-m', 'bike360.replay', 'examples/pass.jsonl'], text=True)
        self.assertEqual([json.loads(line) for line in output.splitlines()], replay(rows)['events'])


if __name__ == '__main__':
    unittest.main()
