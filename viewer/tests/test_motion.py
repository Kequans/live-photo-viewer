"""Run from WSL with python3 -m unittest discover -s viewer/tests."""
import ctypes
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
INVALID, STILL, LIVE, DAMAGED = range(4)
JPEG = b'\xff\xd8\xff\xd9'


def box(tag, payload=b'12345678', extended=False):
    if extended:
        return struct.pack('>I4sQ', 1, tag, len(payload) + 16) + payload
    return struct.pack('>I4s', len(payload) + 8, tag) + payload


MOVIE = box(b'ftyp') + box(b'moov') + box(b'mdat', extended=True)


def honor(movie, marker=None):
    length = marker if marker is not None else str(len(movie) + 20).encode()
    return JPEG + b'camera' + movie + b'v2_f00'.ljust(20) + b'0:3058'.ljust(20) + (b'LIVE_' + length).ljust(20)


class Parts(ctypes.Structure):
    _fields_ = [(k, ctypes.c_size_t) for k in ('cover', 'offset', 'size')]


class MotionTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        lib = Path(cls.temp.name) / 'motion.so'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-shared',
                        '-fPIC', str(ROOT / 'viewer/motion.c'), '-o', str(lib)], check=True)
        cls.inspect = ctypes.CDLL(str(lib)).inspect_photo
        cls.inspect.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(Parts)]
        cls.inspect.restype = ctypes.c_int

    def check(self, data, expected):
        parts = Parts()
        self.assertEqual(self.inspect(data, len(data), ctypes.byref(parts)), expected)
        return parts

    def test_ordinary_jpeg_and_arbitrary_payloads(self):
        for tail in (b'', b'padding', b'fake-ftyp-not-at-start'):
            self.assertEqual(self.check(JPEG + tail, STILL).cover, len(JPEG))

    def test_primary_eoi(self):
        # Thumbnail EOI in APP1, followed by multiple scans, stuffing and restart.
        poster = (b'\xff\xd8\xff\xe1\x00\x06' + JPEG + b'\xff\xda\x00\x02A\xff\x00B\xff\xd0'
                  b'\xff\xda\x00\x02C\xff\xff\xd9')
        self.assertEqual(self.check(poster + MOVIE, LIVE).cover, len(poster))

    def test_honor_record_and_valid_mp4_extensions(self):
        movie = MOVIE + box(b'uuid', b'1234567890abcdef')
        for tail in (b'', b'modelWKLAN20buildVersion11.0'):
            data = honor(movie + tail)
            p = self.check(data, LIVE)
            self.assertEqual(data[p.offset:p.offset+p.size], movie)
            self.assertEqual(p.cover, len(JPEG))

    def test_ordinary_appended_mp4(self):
        p = self.check(JPEG + MOVIE, LIVE)
        self.assertEqual((p.offset, p.size), (len(JPEG), len(MOVIE)))
        self.check(JPEG + box(b'ftyp') + box(b'moov') + b'\0\0\0\0mdatDATA', LIVE)

    def test_corruption(self):
        for marker in (b'', b'20', b'-333', b'999999999999999', b'50 9', b'x'):
            self.check(honor(MOVIE, marker), DAMAGED)
        for movie in (b'', box(b'free'), box(b'ftyp'), MOVIE[:-2], MOVIE+b'junk',
                      MOVIE+b'\0\0\0\x01trun', MOVIE+b'\0\0\0\x02free',
                      box(b'ftyp')+box(b'moov')+box(b'mdat', b'')):
            self.check(honor(movie), DAMAGED)

    def test_invalid_posters(self):
        for data in (b'', b'\xff\xd8AA', JPEG[:3], b'\xff\xd8\xff\xff', b'\xff\xd8\xff\xd8',
                     b'\xff\xd8\xff\xe1\x00', b'\xff\xd8\xff\xe1\x00\x01',
                     b'\xff\xd8\xff\xda\x00\x02abc', b'\xff\xd8\xff\x01'):
            self.check(data, INVALID)
        self.assertEqual(self.inspect(None, 0, None), INVALID)

    def test_second_live_photo_and_still_cover(self):
        if not (ROOT/'input_test').exists():
            self.skipTest('Local input_test samples are optional')
        data = (ROOT / 'input_test/IMG_20261205_201540.jpg').read_bytes()
        p = self.check(data, LIVE)
        self.assertEqual((p.cover, p.offset, p.size), (794798, 794866, 8370324))
        self.check(data[:p.cover], STILL)
        if os.environ.get('FFMPEG'):
            path = Path(self.temp.name) / 'second.mp4'
            path.write_bytes(data[p.offset:p.offset+p.size])
            for movie in (path, ROOT / 'input_test/mmexport1792047656096.mp4'):
                subprocess.run([os.environ['FFMPEG'], '-v', 'error', '-xerror', '-i',
                                str(movie), '-map', '0:v', '-map', '0:a', '-f', 'null', '-'], check=True)

    def test_fireworks_original(self):
        if not (ROOT/'input_test').exists():
            self.skipTest('Local input_test samples are optional')
        src = ROOT / 'input_test/IMG_20261205_202006.jpg'
        data = src.read_bytes()
        p = self.check(data, LIVE)
        self.assertEqual((p.cover, p.offset, p.size), (975336, 975404, 8605142))
        movie = data[p.offset:p.offset+p.size]
        self.assertEqual(hashlib.sha256(movie).hexdigest(),
                         '5fd3a927e32cd4d816f2441ef25a157a27c38d6f383f94685849665d4cc5b28d')
        if os.environ.get('FFMPEG'):
            for name, media in [('cover.jpg', data[:p.cover]), ('live.mp4', movie)]:
                path = Path(self.temp.name) / name
                path.write_bytes(media)
                subprocess.run([os.environ['FFMPEG'], '-v', 'error', '-xerror', '-i',
                                str(path), '-map', '0', '-f', 'null', '-'], check=True)


if __name__ == '__main__':
    unittest.main()
