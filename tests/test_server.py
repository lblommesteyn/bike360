from email.message import Message
from io import BytesIO
import json
from types import SimpleNamespace
import unittest
from bike360.server import Handler, MAX_BODY
from bike360.recording import bundle
from bike360.simulate import generate


def request(path, value, origin=None):
    raw = json.dumps(value).encode()
    handler = Handler.__new__(Handler)
    handler.path = path
    handler.server = SimpleNamespace(server_port=8765)
    handler.headers = Message()
    handler.headers['Content-Length'] = str(len(raw))
    if origin:
        handler.headers['Origin'] = origin
    handler.rfile = BytesIO(raw)
    responses = []
    handler.send = lambda status, body, *args: responses.append((status, json.loads(body)))
    handler.do_POST()
    return responses[0]


class ApiTests(unittest.TestCase):
    def test_wire_demo_including_corruption(self):
        status, data = request('/api/wire-demo', {'corrupt': True})
        self.assertEqual(status, 200)
        self.assertEqual(data['summary']['incomplete'], 1)
        self.assertEqual(data['recording']['metadata']['provenance'], 'synthetic_wire_fixture')
        self.assertGreater(data['metadata']['decoder']['crc_errors'], 0)

    def test_bundle_roundtrip_matches_events(self):
        status, original = request('/api/simulate', {'scenario': 'close_pass'})
        self.assertEqual(status, 200)
        status, imported = request('/api/replay', {'recording': original['recording']})
        self.assertEqual(status, 200)
        self.assertEqual(imported['events'], original['events'])
        self.assertEqual(imported['metadata']['provenance'], 'synthetic_geometry')

    def test_corrupt_recording_rejected(self):
        recording = bundle(generate())
        recording['rows'][0]['received_ms'] += 1
        status, data = request('/api/replay', {'recording': recording})
        self.assertEqual(status, 400)
        self.assertIn('integrity', data['error'])

    def test_nondefault_settings_survive_bundle_roundtrip(self):
        status,original=request('/api/simulate',dict(scenario='wide_pass',config=dict(distance_m=2.5),
            calibration=dict(yaw_deg=5,body_proxy_enabled=True),
            video_sync=dict(offset_seconds=2,rate=1.001,file_name='reference.mp4')))
        self.assertEqual(status,200)
        status,imported=request('/api/replay',dict(recording=original['recording']))
        self.assertEqual(status,200)
        self.assertEqual(imported['events'],original['events'])
        self.assertEqual(imported['config'],original['config'])
        self.assertEqual(imported['calibration'],original['calibration'])
        self.assertEqual(imported['metadata']['video_sync'],original['metadata']['video_sync'])

    def test_malformed_requests_and_untrusted_origin(self):
        for value in (None, [], {'rows': []}, {'rows': [None]}, {'rows': generate(), 'config': {'distance_m': -1}}):
            with self.subTest(value=type(value)):
                self.assertEqual(request('/api/replay', value)[0], 400)
        self.assertEqual(request('/api/wire-demo', {}, 'https://example.com')[0], 403)
        self.assertEqual(request('/not-an-api', {})[0], 404)
