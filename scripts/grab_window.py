"""Capture the GabrielRecomp window's client area as PNGs (what the player sees).

PrintWindow with PW_RENDERFULLCONTENT reads flip-model swap chains too, and the
window does not need to be in front.

    py -3 scripts/grab_window.py OUT_PREFIX t1 t2 ...   (seconds after start)
"""
import ctypes
import ctypes.wintypes as wt
import sys
import time

from PIL import Image

u32 = ctypes.WinDLL("user32")
g32 = ctypes.WinDLL("gdi32")
u32.FindWindowA.restype = wt.HWND
u32.GetDC.restype = wt.HDC
g32.CreateCompatibleDC.restype = wt.HDC
g32.CreateCompatibleBitmap.restype = wt.HBITMAP
g32.SelectObject.restype = wt.HGDIOBJ
for f, a in ((u32.GetClientRect, [wt.HWND, ctypes.POINTER(wt.RECT)]),
             (u32.GetDC, [wt.HWND]), (u32.ReleaseDC, [wt.HWND, wt.HDC]),
             (u32.PrintWindow, [wt.HWND, wt.HDC, wt.UINT]),
             (g32.CreateCompatibleDC, [wt.HDC]),
             (g32.CreateCompatibleBitmap, [wt.HDC, ctypes.c_int, ctypes.c_int]),
             (g32.SelectObject, [wt.HDC, wt.HGDIOBJ]),
             (g32.GetDIBits, [wt.HDC, wt.HBITMAP, wt.UINT, wt.UINT, ctypes.c_void_p,
                              ctypes.c_void_p, wt.UINT]),
             (g32.DeleteObject, [wt.HGDIOBJ]), (g32.DeleteDC, [wt.HDC])):
    f.argtypes = a


def grab(path):
    hwnd = u32.FindWindowA(b"XboxRecompFramebuffer", None)
    if not hwnd:
        return False
    r = wt.RECT()
    u32.GetClientRect(hwnd, ctypes.byref(r))
    w, h = r.right - r.left, r.bottom - r.top
    if w <= 0 or h <= 0:
        return False
    wdc = u32.GetDC(hwnd)
    mdc = g32.CreateCompatibleDC(wdc)
    bmp = g32.CreateCompatibleBitmap(wdc, w, h)
    old = g32.SelectObject(mdc, bmp)
    u32.PrintWindow(hwnd, mdc, 3)           # PW_CLIENTONLY | PW_RENDERFULLCONTENT
    bi = (ctypes.c_uint32 * 10)(40, w, ctypes.c_uint32(-h).value, 1 | (32 << 16), 0, 0, 0, 0, 0, 0)
    buf = ctypes.create_string_buffer(w * h * 4)
    g32.GetDIBits(mdc, bmp, 0, h, buf, bi, 0)
    g32.SelectObject(mdc, old)
    g32.DeleteObject(bmp)
    g32.DeleteDC(mdc)
    u32.ReleaseDC(hwnd, wdc)
    Image.frombuffer("RGBA", (w, h), bytes(buf), "raw", "BGRA", 0, 1).convert("RGB").save(path)
    return True


def main():
    prefix, times = sys.argv[1], [float(t) for t in sys.argv[2:]]
    t0 = time.time()
    for i, t in enumerate(times):
        while time.time() - t0 < t:
            time.sleep(0.05)
        ok = grab("%s%02d.png" % (prefix, i))
        print("t=%.0f %s" % (t, "ok" if ok else "no window"), flush=True)


if __name__ == "__main__":
    main()
