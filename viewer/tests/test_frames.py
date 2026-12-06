import ctypes
from pathlib import Path
import os
import struct
import subprocess
import tempfile
import unittest

from test_motion import ROOT, Parts, box


class Frames(ctypes.Structure):
    _fields_ = [('starts', ctypes.POINTER(ctypes.c_int64)), ('count', ctypes.c_int)]


def table(name, rows, version=0):
    return box(name, struct.pack('>II', version << 24, len(rows)) +
               b''.join(struct.pack('>II', n, value & 0xffffffff) for n, value in rows))


def video(stts, ctts=b'', scale=100, edit=b''):
    media = (box(b'hdlr', bytes(8) + b'vide') +
             box(b'mdhd', bytes(12) + struct.pack('>I', scale)) +
             box(b'minf', box(b'stbl', stts + ctts)))
    return box(b'trak', edit + box(b'mdia', media))


class FrameTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        lib = Path(cls.tmp.name) / 'frames.so'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fPIC', '-shared',
                        str(ROOT/'viewer/frames.c'), str(ROOT/'viewer/motion.c'), '-o', str(lib)], check=True)
        cls.lib = ctypes.CDLL(str(lib))
        cls.lib.mp4_frame_times.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        cls.lib.mp4_frame_times.restype = Frames
        cls.lib.frame_at_time.argtypes = [ctypes.POINTER(Frames), ctypes.c_int64]
        cls.lib.free_frame_times.argtypes = [ctypes.POINTER(Frames)]
        cls.lib.inspect_photo.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(Parts)]

    def times(self, data):
        f = self.lib.mp4_frame_times(data, len(data) if data else 0)
        try:
            times = f.starts[:f.count] if f.count else []
            self.assertEqual(self.lib.frame_at_time(ctypes.byref(f), -1), 0)
            for i, t in enumerate(times):
                self.assertEqual(self.lib.frame_at_time(ctypes.byref(f), t), i)
                if i:
                    self.assertEqual(self.lib.frame_at_time(ctypes.byref(f), t-1), i-1)
            return times
        finally:
            self.lib.free_frame_times(ctypes.byref(f))
            self.assertFalse(f.starts)
            self.assertEqual(f.count, 0)

    def test_variable_rate_and_presentation_order(self):
        track = video(table(b'stts', [(2, 5), (2, 7)]),
                      table(b'ctts', [(1, 0), (1, 5), (1, -5), (1, 0)], 1))
        self.assertEqual(self.times(box(b'moov', track, extended=True)),
                         [0, 500000, 1000000, 1700000])

    def test_invalid_or_unsupported_timeline(self):
        normal = table(b'stts', [(2, 5)])
        for data in (None, b'', b'bad', box(b'moov', video(normal))[:-1],
                     struct.pack('>I4sQ', 1, b'moov', 12), b'\0\0\0\1moov',
                     box(b'moov', video(normal) * 2), box(b'moov', box(b'mvex') + video(normal))):
            self.assertEqual(self.times(data), [])
        for track in (video(normal, scale=0), video(normal, table(b'ctts', [(1, 5)])),
                      video(table(b'stts', [(0, 3)])), video(table(b'stts', [(1000001, 1)])),
                      video(box(b'stts', bytes(4))), video(box(b'stts', struct.pack('>II', 0, 20))),
                      video(normal, edit=box(b'edts', box(b'elst', bytes(20))))):
            self.assertEqual(self.times(box(b'moov', track)), [])

    def test_supplied_media(self):
        if not (ROOT/'input_test').exists():
            self.skipTest('Local input_test samples are optional')
        expected = {'IMG_20261205_201540.jpg': 92, 'IMG_20261205_202006.jpg': 92,
                    'mmexport1792047656096.mp4': 620}
        for name, count in expected.items():
            data = (ROOT/'input_test'/name).read_bytes()
            if name.endswith('.jpg'):
                parts = Parts()
                self.assertEqual(self.lib.inspect_photo(data, len(data), ctypes.byref(parts)), 2)
                data = data[parts.offset:parts.offset+parts.size]
            times = self.times(data)
            self.assertEqual(len(times), count)
            self.assertEqual(times[0], 0)
            self.assertEqual(times, sorted(set(times)))
            probe = os.environ.get('FFPROBE')
            if probe:
                sample = Path(self.tmp.name)/'sample.mp4'
                sample.write_bytes(data)
                rows = subprocess.check_output([probe, '-v', 'error', '-select_streams', 'v:0',
                    '-show_entries', 'packet=pts_time', '-of', 'csv=p=0', str(sample)], text=True)
                reference = sorted(float(line) for line in rows.splitlines() if line.strip())
                self.assertEqual(len(reference), count)
                for t, pts in zip(times, reference):
                    self.assertAlmostEqual(t / 10_000_000, pts, delta=0.000001)
