import base64
import ctypes as c
from ctypes.util import find_library
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import zlib

from test_frames import Frames, ROOT


def chunk(tag, data):
    return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))


def apng(poster=False):
    def control(seq, width, x, dispose, blend):
        return chunk(b'fcTL', struct.pack('>IIIIIHHBB', seq, width, 1, x, 0, 1, 5, dispose, blend))

    red = zlib.compress(b'\0' + bytes([255, 0, 0, 255]) * 4)
    seq = int(poster)
    first = (chunk(b'IDAT', red) + control(0, 4, 0, 0, 0) + chunk(b'fdAT', struct.pack('>I', 1) + red)
             if poster else control(0, 4, 0, 0, 0) + chunk(b'IDAT', red))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 4, 1, 8, 6, 0, 0, 0))
            + chunk(b'acTL', struct.pack('>II', 3, 2)) + first
            + control(1 + seq, 2, 1, 2, 1)
            + chunk(b'fdAT', struct.pack('>I', 2 + seq) + zlib.compress(b'\0' + bytes([0, 0, 255, 128])*2))
            + control(3 + seq, 1, 3, 0, 0)
            + chunk(b'fdAT', struct.pack('>I', 4 + seq) + zlib.compress(b'\0\x00\xff\x00\xff'))
            + chunk(b'IEND', b''))


def webp(lossy_alpha=False):
    def riff(tag, data):
        return tag + struct.pack('<I', len(data)) + data + bytes(len(data) % 2)

    def frame(width, x, flags, encoded):
        fields = [x//2, 0, width-1, 0, 200]
        return riff(b'ANMF', b''.join(n.to_bytes(3, 'little') for n in fields) + bytes([flags])
                    + base64.b64decode(encoded))

    return riff(b'RIFF', b'WEBP' + riff(b'VP8X', b'\x12\0\0\0\x03' + bytes(5))
                + riff(b'ANIM', bytes(6))
                + frame(4, 0, 2, 'VlA4TA8AAAAvAwAAAAcQ/Y/+ByKi/wEA')
                + frame(2, 2, 1, 'QUxQSAMAAAAAgIAAVlA4IDIAAADwAQCdASoCAAEAAMASJaACdLoB+AAETAAA/v5mof/60c/XRP9aOf+tHP/lKotU24oAAA=='
                        if lossy_alpha else 'VlA4TA8AAAAvAQAAEAcQ0f8CBiKi/wEA')
                + frame(1, 0, 2, 'VlA4TA8AAAAvAAAAAAfQ/4j+ByKi/wEA'))


Decoder = c.CFUNCTYPE(c.c_int, c.c_void_p, c.c_size_t, c.c_uint, c.c_uint, c.c_void_p)


class AnimationTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        lib = Path(tmp.name)/'animation.so'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fPIC', '-shared',
                        str(ROOT/'viewer/animation.c'), str(ROOT/'viewer/frames.c'), '-o', str(lib)], check=True)
        cls.lib = c.CDLL(str(lib))
        cls.lib.animation_open.restype = c.c_void_p
        cls.lib.animation_open.argtypes = [c.c_char_p, c.c_size_t, c.POINTER(Frames), c.POINTER(c.c_int64),
                                            c.POINTER(c.c_uint), c.POINTER(c.c_uint), c.POINTER(c.c_int)]
        cls.lib.animation_render.argtypes = [c.c_void_p, c.c_int, Decoder]
        cls.lib.animation_render.restype = c.c_void_p
        cls.lib.animation_close.argtypes = [c.c_void_p]
        cls.lib.free_frame_times.argtypes = [c.POINTER(Frames)]
        cls.lib.gif_frame_times.argtypes = [c.c_uint,c.POINTER(c.c_uint32),c.c_size_t,c.POINTER(c.c_int64)]
        cls.lib.gif_frame_times.restype = Frames
        cls.lib.animation_advance.argtypes = [c.c_int64,c.c_int64,c.c_int64,c.POINTER(c.c_int)]
        cls.lib.animation_advance.restype = c.c_int64

    def open(self, data):
        # The native frame descriptors refer to the original encoded bytes.
        self.data = data
        self.frames, self.duration = Frames(), c.c_int64()
        self.w, self.h, self.repeats = c.c_uint(), c.c_uint(), c.c_int()
        a = self.lib.animation_open(data, len(data), c.byref(self.frames), c.byref(self.duration),
                                    c.byref(self.w), c.byref(self.h), c.byref(self.repeats))
        if a:
            self.addCleanup(self.lib.animation_close, a)
            self.addCleanup(self.lib.free_frame_times, c.byref(self.frames))
        return a

    def check_frames(self, data, decoder, expected, repeats):
        a = self.open(data)
        self.assertTrue(a)
        self.assertEqual((self.w.value,self.h.value,self.repeats.value), (4,1,repeats))
        self.assertEqual(self.frames.starts[:self.frames.count], [0,2000000,4000000])
        self.assertEqual(self.duration.value, 6000000)
        callback = Decoder(decoder)
        for i in (0,1,2,0,2,1):
            ptr = self.lib.animation_render(a, i, callback)
            self.assertTrue(ptr)
            self.assertEqual(struct.unpack('<4I',c.string_at(ptr,16)), expected[i])
        self.assertFalse(self.lib.animation_render(a, 3, callback))

    def test_apng_blend_restore_and_backward_seek(self):
        def decode(ptr,size,w,h,out):
            image = c.string_at(ptr,size)
            chunks, pos = {}, 8
            while pos < size:
                n, tag = struct.unpack_from('>I4s',image,pos)
                data = image[pos+8:pos+8+n]
                if zlib.crc32(tag+data)!=struct.unpack_from('>I',image,pos+8+n)[0]: return 0
                chunks[tag] = chunks.get(tag,b'') + data
                pos += n+12
            if struct.unpack_from('>II',chunks[b'IHDR']) != (w,h): return 0
            raw=zlib.decompress(chunks[b'IDAT'])[1:]
            result=bytearray()
            for r,g,b,a in struct.iter_unpack('BBBB',raw):
                result.extend((b*a//255,g*a//255,r*a//255,a))
            c.memmove(out,bytes(result),len(result))
            return 1

        r, blend, g = 0xffff0000, 0xff7f0080, 0xff00ff00
        for poster in (False, True):
            self.check_frames(apng(poster),decode,[(r,r,r,r),(r,blend,blend,r),(r,r,r,g)],1)

    @unittest.skipUnless(find_library('webp'), 'libwebp is needed for the WebP reference decoder')
    def test_webp_offsets_blend_clear_and_seek(self):
        webp_lib = c.CDLL(find_library('webp'))
        decode_rgba = webp_lib.WebPDecodeRGBAInto
        decode_rgba.argtypes = [c.c_void_p,c.c_size_t,c.c_void_p,c.c_size_t,c.c_int]
        decode_rgba.restype = c.c_void_p
        def decode(ptr,size,w,h,out):
            rgba = c.create_string_buffer(w*h*4)
            if not decode_rgba(ptr,size,rgba,len(rgba),w*4): return 0
            result=bytearray()
            for r,g,b,a in struct.iter_unpack('BBBB',rgba.raw):
                result.extend((b*a//255,g*a//255,r*a//255,a))
            c.memmove(out,bytes(result),len(result))
            return 1
        r, blend, g = 0xffff0000, 0xff7f0080, 0xff00ff00
        self.check_frames(webp(),decode,[(r,r,r,r),(r,r,blend,blend),(g,r,0,0)],-1)
        self.check_frames(webp(lossy_alpha=True),decode,[(r,r,r,r),(r,r,blend,blend),(g,r,0,0)],-1)

    def test_truncated_invalid_and_static_files(self):
        for data in [b'', b'GIF89a', apng()[:-4], webp()[:-3],
                     apng().replace(b'acTL',b'tEXt'), webp().replace(b'ANIM',b'JUNK')]:
            self.assertFalse(self.open(data))

    def test_gif_timing_and_loop_boundaries(self):
        duration = c.c_int64()
        frames = self.lib.gif_frame_times(4,(c.c_uint32*3)(7,6,0),3,c.byref(duration))
        self.addCleanup(self.lib.free_frame_times,c.byref(frames))
        self.assertEqual(frames.starts[:4], [0,700000,1300000,2300000])
        self.assertEqual(duration.value,3300000)
        self.assertEqual(self.lib.gif_frame_times(1,None,0,c.byref(duration)).count,0)
        for count,advance,position,remaining in [(1,1,0,0),(1,11,10,0),(-1,23,2,-1),(0,1,10,0)]:
            repeats=c.c_int(count)
            self.assertEqual(self.lib.animation_advance(9,advance,10,c.byref(repeats)),position)
            self.assertEqual(repeats.value,remaining)
