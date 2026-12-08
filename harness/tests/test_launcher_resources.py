"""Inspect embedded assets using Win32, without executing the PE under test.

Pass a packaged EXE to this script, or let test_stub_options reuse its checks.
"""
import ctypes as C
from ctypes import wintypes as W
from pathlib import Path
import struct
import sys
import unittest
from contextlib import contextmanager
from math import sqrt


@contextmanager
def resources(exe):
    k = C.WinDLL('kernel32', use_last_error=True)
    k.LoadLibraryExW.argtypes = (W.LPCWSTR, W.HANDLE, W.DWORD)
    k.LoadLibraryExW.restype = W.HMODULE
    k.FreeLibrary.argtypes = (W.HMODULE,)
    k.FindResourceW.argtypes = (W.HMODULE, C.c_void_p, C.c_void_p)
    k.FindResourceW.restype = W.HANDLE
    k.LoadResource.argtypes = (W.HMODULE, W.HANDLE)
    k.LoadResource.restype = W.HANDLE
    k.LockResource.argtypes = (W.HANDLE,)
    k.LockResource.restype = C.c_void_p
    k.SizeofResource.argtypes = (W.HMODULE, W.HANDLE)
    k.SizeofResource.restype = W.DWORD
    dll = k.LoadLibraryExW(str(Path(exe).resolve()), None, 2)  # AS_DATAFILE: never runs code
    if not dll:
        raise C.WinError(C.get_last_error())

    def read(kind, ident):
        res = k.FindResourceW(dll, ident, kind)
        if not res:
            return b''
        mem = k.LoadResource(dll, res)
        return C.string_at(k.LockResource(mem), k.SizeofResource(dll, res))

    try:
        yield read
    finally:
        k.FreeLibrary(dll)


def check_icon(test, read):
    group = read(14, 101)  # RT_GROUP_ICON
    test.assertGreaterEqual(len(group), 6, 'no launcher icon group embedded')
    _, kind, count = struct.unpack_from('<HHH', group)
    test.assertEqual(kind, 1)
    test.assertEqual(len(group), 6 + 14 * count)
    sizes = set()
    for w, h, _, _, _, _, size, ident in struct.iter_unpack('<BBBBHHIH', group[6:]):
        test.assertEqual(w, h)
        test.assertEqual(len(read(3, ident)), size)  # RT_ICON
        sizes.add(w or 256)
    test.assertTrue({16, 32, 48, 256} <= sizes, sizes)


def check_fireplace(test, read):
    pcm = read(10, 102)  # RCDATA: mono signed PCM16 @ 24 kHz
    test.assertEqual(len(pcm), 32 * 24000 * 2, 'missing 32-second recording')
    samples = memoryview(pcm).cast('h')
    rms = sqrt(sum(x * x for x in samples) / len(samples))
    test.assertGreater(rms, 200, 'recording is too quiet')
    test.assertLess(rms, 550, 'recording should stay behind the UI cues')
    test.assertLessEqual(max(abs(x) for x in samples), 7000)
    test.assertLess(abs(samples[-1] - samples[0]), 250, 'click at loop seam')
    test.assertLess(abs(sum(samples) / len(samples)), 8, 'DC offset')
    return rms


def check_backdrop(test, read):
    dib = read(2, 103)  # RT_BITMAP
    test.assertGreaterEqual(len(dib), 40, 'no backdrop bitmap embedded')
    header, width, height, planes, bpp, compression = struct.unpack_from('<IiiHHI', dib)
    test.assertEqual((header, width, height, planes, bpp, compression), (40, 1580, 950, 1, 24, 0))
    stride = (width * 3 + 3) & ~3
    test.assertEqual(len(dib), header + stride * height)
    # The control interiors are flat for legibility; the title surround varies.
    def pixel(x, y):
        i = header + stride * (height - 1 - y) + x * 3
        return dib[i:i + 3]
    test.assertEqual(pixel(600, 560), bytes((25, 23, 25)))
    test.assertGreater(len({pixel(x, 144) for x in range(50, 1500, 5)}), 40)


if __name__ == '__main__':
    test = unittest.TestCase()
    with resources(sys.argv[1]) as read:
        for check in (check_icon, check_fireplace, check_backdrop):
            with test.subTest(check=check.__name__):
                result = check(test, read)
                print(check.__name__, 'OK', f'RMS={result:.1f}' if result is not None else '')
