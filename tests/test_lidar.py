import json
import random
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path
from bike360.lidar import StreamDecoder, ScanAssembler, crc8, decode_packet
from bike360.decode import convert
from bike360.recording import bundle, unpack
from bike360.session import replay
from bike360.wire_demo import demo
from bike360.recording import parse_text
from bike360.recording import digest

# Published vendor example from Waveshare D200 protocol; independent CRC oracle
# for the shared standard-frame format, NOT a captured D500 hardware recording.
REFERENCE = bytes.fromhex('54 2C 68 08 AB 7E E0 00 E4 DC 00 E2 D9 00 E5 D5 00 E3 D3 00 E4 D0 00 E9 CD 00 E4 CA 00 E2 C7 00 E9 C5 00 E5 C2 00 E5 C0 00 E5 BE 82 3A 1A 50')


def packet(start=0, end=900, distance=1000, timestamp=0):
    value = struct.pack('<BBHH', 0x54, 0x2c, 3600, start)
    value += b''.join(struct.pack('<HB', distance, 200) for _ in range(12))
    value += struct.pack('<HH', end, timestamp)
    return value + bytes([crc8(value)])


def revolutions(count=5):
    return [dict(received_ms=i * 100 / 36, hex=packet(
        (i % 36) * 1000, (i % 36) * 1000 + 917, timestamp=i).hex())
        for i in range(36 * count)]


class LidarTests(unittest.TestCase):
    def test_vendor_crc_and_field_oracle(self):
        self.assertEqual(len(REFERENCE), 47)
        self.assertEqual(crc8(REFERENCE[:-1]), 0x50)
        parsed = decode_packet(REFERENCE)
        self.assertEqual(parsed['speed_dps'], 2152)
        self.assertAlmostEqual(parsed['points'][0]['range_m'], .224)
        self.assertAlmostEqual(parsed['points'][-1]['sensor_angle_deg'], 334.70)

    def test_every_chunk_boundary_and_bytewise(self):
        wire = packet() + REFERENCE
        for split in range(len(wire) + 1):
            decoder = StreamDecoder()
            self.assertEqual(len(decoder.feed(wire[:split]) + decoder.feed(wire[split:])), 2)
        decoder = StreamDecoder()
        self.assertEqual(sum(len(decoder.feed(bytes([b]))) for b in wire), 2)

    def test_every_single_bit_error_rejected(self):
        for bit in range(47 * 8):
            damaged = bytearray(REFERENCE); damaged[bit // 8] ^= 1 << (bit % 8)
            with self.subTest(bit=bit), self.assertRaises(ValueError):
                decode_packet(bytes(damaged))

    def test_resync_after_corruption_insertion_deletion_and_noise(self):
        damaged = bytearray(REFERENCE); damaged[20] ^= 0xff
        for prefix in (bytes(damaged), REFERENCE[:20]+REFERENCE[21:],
                       REFERENCE[:20]+b'\xff'+REFERENCE[20:], b'\x54\xec'+b'\x00'*45):
            decoder = StreamDecoder()
            result = decoder.feed(prefix + packet())
            self.assertEqual(len(result), 1)
            self.assertEqual(result[0]['speed_dps'], 3600)
            self.assertGreater(result[0]['discontinuity'], 0)

    def test_bounded_noise_and_truncation(self):
        decoder = StreamDecoder()
        rng = random.Random(360)
        for _ in range(100):
            decoder.feed(bytes(rng.randrange(256) for _ in range(1000)))
            self.assertLess(len(decoder.buffer), 47)
        decoder = StreamDecoder(); decoder.feed(REFERENCE[:30])
        self.assertEqual(decoder.finish()['trailing_bytes'], 30)

    def test_angle_wrap_and_invalid_range(self):
        parsed = decode_packet(packet(start=35500, end=400, distance=0))
        self.assertAlmostEqual(parsed['points'][-1]['sensor_angle_deg'], 4)
        self.assertFalse(parsed['points'][0]['valid'])

    def test_full_revolution_and_coordinate_conversion(self):
        rows, stats = convert(revolutions())
        scans = [row for row in rows if row['type'] == 'scan']
        self.assertEqual(len(scans), 3)
        self.assertEqual(len(scans[0]['points']), 432)
        left = min(scans[0]['points'], key=lambda p: abs(p['angle_deg'] - 90))
        self.assertAlmostEqual(left['angle_deg'], 90)
        self.assertEqual(scans[0]['timing_basis'], 'host_receipt_proxy')
        self.assertEqual(stats['decoder']['packets'], 180)
        replay(rows)  # Full raw->packet->scan->monitor path accepts the output.

    def test_corruption_never_bridges_revolution(self):
        chunks = revolutions(6)
        chunks[90]['hex'] = 'ff' * 47
        rows, stats = convert(chunks)
        self.assertGreater(stats['dropped_revolutions'], 0)
        scans = [r for r in rows if r['type'] == 'scan']
        self.assertTrue(all(len(s['points']) == 432 for s in scans))
        self.assertLess(len(scans), 4)

    def test_metadata_roundtrip_and_tamper(self):
        rows, _ = convert(revolutions())
        recording = bundle(rows, provenance='synthetic_wire_fixture')
        decoded, metadata = unpack(json.loads(json.dumps(recording)))
        self.assertEqual(rows, decoded)
        self.assertEqual(metadata['provenance'], 'synthetic_wire_fixture')
        recording['rows'][0]['received_ms'] += 1
        with self.assertRaises(ValueError):
            unpack(recording)

    def test_nonmonotonic_raw_and_invalid_time(self):
        for chunks in ([dict(received_ms=-1, hex='')],
                       [dict(received_ms=10, hex=''), dict(received_ms=5, hex='')]):
            with self.assertRaises(ValueError):
                convert(chunks)

    def test_wire_demo_has_explicit_fault_and_recovery(self):
        clean, metadata = demo()
        self.assertEqual(metadata['decoder']['crc_errors'], 0)
        self.assertEqual(replay(clean)['summary']['candidates'], 1)
        corrupt, metadata = demo(True)
        result = replay(corrupt)
        self.assertGreater(metadata['decoder']['crc_errors'], 0)
        self.assertGreater(metadata['dropped_revolutions'], 0)
        self.assertEqual(result['summary']['incomplete'], 1)
        self.assertEqual(result['frames'][-1]['health'], 'ok')

    def test_bundled_cli_and_text_parsing(self):
        rows, _ = convert(revolutions())
        recording = bundle(rows, provenance='synthetic_wire_fixture')
        self.assertEqual(parse_text(json.dumps(recording))[0], rows)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'recording.bike360.json'
            path.write_text(json.dumps(recording))
            import sys
            output = subprocess.check_output([sys.executable, '-m', 'bike360.replay', str(path)], text=True)
            self.assertEqual([json.loads(line) for line in output.splitlines()], replay(rows)['events'])

    def test_raw_gap_discards_partial_packet(self):
        chunks = [dict(received_ms=0, hex=REFERENCE[:20].hex()),
                  dict(received_ms=1000, hex=REFERENCE[20:].hex())]
        _, stats = convert(chunks)
        self.assertEqual(stats['decoder']['packets'], 0)
        self.assertGreater(stats['decoder']['discarded_bytes'], 0)

    def test_browser_numeric_roundtrip(self):
        self.assertEqual(digest([1.0, -0.0, {'t': 2.0}]), digest([1, 0, {'t': 2}]))
        self.assertNotEqual(digest([1]), digest(['1']))
        self.assertNotEqual(digest([1]), digest([['number', float(1).hex()]]))
        node = shutil.which('node')
        if node:
            rows, _ = convert(revolutions())
            transformed = subprocess.check_output([node, '-e',
                'let s="";process.stdin.on("data",d=>s+=d);process.stdin.on("end",()=>process.stdout.write(JSON.stringify(JSON.parse(s))))'],
                input=json.dumps(rows).encode())
            self.assertEqual(digest(rows), digest(json.loads(transformed)))


class PortableCTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = shutil.which('cc')
        if cc is None:
            raise unittest.SkipTest('C compiler unavailable')
        cls.temp = tempfile.TemporaryDirectory()
        cls.binary = str(Path(cls.temp.name) / 'lidar-packet')
        subprocess.run([cc, '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-DBIKE360_DECODER_MAIN', 'qnx/lidar_packet.c', '-o', cls.binary], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_python_c_parity_randomized_and_corrupt(self):
        rng = random.Random(42)
        frames = [REFERENCE]
        for _ in range(500):
            start = rng.randrange(36000)
            frames.append(packet(start, (start + rng.randrange(2500)) % 36000,
                                 rng.randrange(65536), rng.randrange(65536)))
        bad = bytearray(REFERENCE); bad[-1] ^= 1; frames.append(bytes(bad))
        output = subprocess.check_output([self.binary], input=b''.join(frames))
        results = [json.loads(line) for line in output.splitlines()]
        self.assertEqual(len(results), len(frames))
        for wire, native in zip(frames[:-1], results[:-1]):
            parsed = decode_packet(wire)
            self.assertEqual(native['status'], 0)
            self.assertEqual(native['speed_dps'], parsed['speed_dps'])
            for a, b in zip(native['points'], parsed['points']):
                self.assertAlmostEqual(a[0], b['sensor_angle_deg'], places=7)
                self.assertAlmostEqual(a[1] / 1000, b['range_m'])
                self.assertEqual(a[2], b['confidence'])
        self.assertEqual(results[-1]['status'], -2)
