"""Inspect the shipped single-file Windows application without starting a Windows desktop."""
from pathlib import Path
import struct
import unittest

ROOT = Path(__file__).resolve().parents[2]


class PE:
    def __init__(self, data):
        self.data = data
        pe, = struct.unpack_from('<I', data, 60)
        if data[pe:pe+4] != b'PE\0\0':
            raise ValueError('Missing PE signature')
        self.machine, count = struct.unpack_from('<HH', data, pe + 4)
        optional_size, = struct.unpack_from('<H', data, pe + 20)
        optional = pe + 24
        magic, = struct.unpack_from('<H', data, optional)
        self.directories = optional + (112 if magic == 0x20b else 96)
        self.sections = [struct.unpack_from('<IIII', data, optional + optional_size + 40*i + 8)
                         for i in range(count)]

    def offset(self, rva):
        for _, base, raw_size, raw in self.sections:
            if base <= rva < base + raw_size:
                return raw + rva - base
        raise ValueError(f'Invalid section address {rva}')

    def resources(self):
        cli_rva, = struct.unpack_from('<I', self.data, self.directories + 14*8)
        resource_rva, length = struct.unpack_from('<II', self.data, self.offset(cli_rva) + 24)
        start = self.offset(resource_rva)
        offset = 0
        while offset < length:
            size, = struct.unpack_from('<I', self.data, start + offset)
            if offset + 4 + size > length:
                raise ValueError('Incomplete embedded resource')
            yield self.data[start+offset+4:start+offset+4+size]
            offset = (offset + 4 + size + 7) & ~7


@unittest.skipUnless(any((ROOT/path).exists() for path in ('ShikuangViewer.exe','dist/ShikuangViewer.exe')),
                     'Build the Windows distribution first')
class PackageTest(unittest.TestCase):
    def test_window_and_explorer_icon(self):
        icon = (ROOT/'viewer/desktop/viewer.ico').read_bytes()
        data = (ROOT/'dist/ShikuangViewer.exe').read_bytes()
        package = PE(data)
        resource_rva, = struct.unpack_from('<I', data, package.directories + 2*8)
        root = package.offset(resource_rva)

        def children(relative):
            named, ids = struct.unpack_from('<HH', data, root + relative + 12)
            return dict(struct.iter_unpack('<II', data[root + relative + 16:
                        root + relative + 16 + 8*(named + ids)]))

        def directory(entry):
            self.assertTrue(entry & 0x80000000)
            return children(entry & 0x7fffffff)

        def contents(language_dir):
            record, = directory(language_dir).values()
            rva, length = struct.unpack_from('<II', data, root + record)
            start = package.offset(rva)
            return data[start:start + length]

        types = children(0)
        group = contents(directory(types[14])[32512])
        images = directory(types[3])
        sizes = []
        for i in range(struct.unpack_from('<H', group, 4)[0]):
            w, h, _, _, _, depth, length, index = struct.unpack_from('<BBBBHHIH', group, 6 + i*14)
            self.assertEqual(w, h)
            sizes.append(w or 256)
            image = contents(images[index])
            self.assertEqual((depth, len(image)), (32, length))
            self.assertIn(image, icon)
            self.assertEqual(struct.unpack_from('>II', image, 16), (w or 256, h or 256))
        self.assertTrue({16, 24, 32, 48, 64, 128, 256}.issubset(sizes))

    def test_single_file_distribution(self):
        data = (ROOT/'dist/ShikuangViewer.exe').read_bytes()
        self.assertEqual(data, (ROOT/'ShikuangViewer.exe').read_bytes())
        package = PE(data)
        self.assertEqual(package.machine, 0x8664)
        embedded = list(package.resources())
        ui, = [part for part in embedded if part[:2] == b'MZ' and b'AntdUI.Properties.Resources' in part]
        core, = [part for part in embedded if part[:2] == b'MZ' and b'RunViewer\0' in part]
        self.assertEqual(PE(core).machine, 0x8664)
        self.assertIn(b'MFPLAY.DLL', core.upper())
        for control in (b'VirtualPanel\0', b'Slider\0', b'Button\0'):
            self.assertIn(control, ui)
        self.assertIn((ROOT/'AntdUI/LICENSE').read_bytes(), embedded)
        self.assertIn((ROOT/'LICENSE').read_bytes(), embedded)
