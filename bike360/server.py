"""Loopback-only development viewer. Run: python3 -m bike360.server."""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
from .session import replay
from .simulate import generate
from .recording import bundle, unpack
from .wire_demo import demo
from .media import VideoAlignment

WEB = Path(__file__).resolve().parent.parent / 'viewer'
MAX_BODY = 8 * 1024 * 1024


class Handler(BaseHTTPRequestHandler):
    def send(self, status, body, content_type='application/json'):
        self.send_response(status)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        files = {'/': ('index.html', 'text/html; charset=utf-8'),
                 '/app.js': ('app.js', 'text/javascript; charset=utf-8'),
                 '/video.js': ('video.js', 'text/javascript; charset=utf-8'),
                 '/style.css': ('style.css', 'text/css; charset=utf-8')}
        if self.path not in files:
            self.send(404, b'{"error":"not found"}'); return
        name, kind = files[self.path]
        self.send(200, (WEB / name).read_bytes(), kind)

    def do_POST(self):
        # Browser API requests must come from the same loopback origin.
        expected = f'http://127.0.0.1:{self.server.server_port}'
        if self.headers.get('Origin') not in (None, expected):
            self.send(403, b'{"error":"origin rejected"}'); return
        if self.path not in ('/api/simulate', '/api/replay', '/api/wire-demo'):
            self.send(404, b'{"error":"not found"}'); return
        try:
            size = int(self.headers.get('Content-Length', '0'))
            if not 0 < size <= MAX_BODY:
                raise ValueError('request must be between 1 byte and 8 MB')
            def reject_constant(value):
                raise ValueError(f'non-finite JSON constant: {value}')
            request = json.loads(self.rfile.read(size), parse_constant=reject_constant)
            if not isinstance(request, dict):
                raise ValueError('request must be an object')
            synthetic = self.path in ('/api/simulate', '/api/wire-demo')
            if self.path == '/api/wire-demo':
                rows, metadata = demo(bool(request.get('corrupt', False)))
            elif self.path == '/api/simulate':
                rows = generate(request.get('scenario', 'close_pass'), request.get('fault', 'none'))
                metadata = dict(provenance='synthetic_geometry', timing_basis='synthetic',
                                scenario=request.get('scenario', 'close_pass'), fault=request.get('fault', 'none'))
            elif 'recording' in request:
                rows, metadata = unpack(request['recording'])
            else:
                rows, metadata = request['rows'], dict(provenance='unknown_jsonl')
            result = replay(rows, request.get('config', metadata.get('detector_config')), request.get('calibration', metadata.get('calibration')))
            metadata = dict(metadata, calibration=result['calibration'], detector_config=result['config'])
            metadata['video_sync'] = VideoAlignment.from_dict(request.get('video_sync',metadata.get('video_sync'))).to_dict()
            result['summary']['synthetic'] = synthetic
            result['metadata'] = metadata
            result['recording'] = bundle(rows, provenance=metadata.get('provenance', 'unknown'),
                                         metadata={k:v for k,v in metadata.items() if k != 'provenance'})
            self.send(200, json.dumps(result, allow_nan=False).encode())
        except (ValueError, TypeError, KeyError, OverflowError) as exc:
            self.send(400, json.dumps(dict(error=str(exc))).encode())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=8765)
    args = parser.parse_args()
    with ThreadingHTTPServer(('127.0.0.1', args.port), Handler) as server:
        print(f'Bike360 viewer: http://127.0.0.1:{args.port}', flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == '__main__':
    main()
