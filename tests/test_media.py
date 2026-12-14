import unittest
from bike360.media import VideoAlignment


class MediaTests(unittest.TestCase):
    def test_offset_and_clock_rate(self):
        alignment=VideoAlignment(offset_seconds=2,rate=1.001)
        self.assertAlmostEqual(alignment.at(10,100),12.01)

    def test_outside_coverage_is_explicit(self):
        self.assertIsNone(VideoAlignment(offset_seconds=-5).at(1,100))
        self.assertIsNone(VideoAlignment().at(100,100))
        self.assertEqual(VideoAlignment().at(0,100),0)

    def test_metadata_roundtrip(self):
        value=VideoAlignment(offset_seconds=3,rate=.99,file_name='test.mp4')
        self.assertEqual(VideoAlignment.from_dict(value.to_dict()),value)

    def test_malformed_alignment_rejected(self):
        for value in (dict(rate=0),dict(offset_seconds=float('inf')),dict(rate='1'),
                      dict(file_name=1),dict(unknown=1)):
            with self.subTest(value=value),self.assertRaises(ValueError):
                VideoAlignment.from_dict(value)
