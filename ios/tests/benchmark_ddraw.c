/* SPDX-License-Identifier: GPL-2.0-or-later
 * A 32-bit Win98 caller. Time the DirectDraw calls, including guest dispatch,
 * separately from setup, surface locking, pixel checks and scanout. */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>

void *memset(void *p, int value, size_t size)
{
    volatile BYTE *out = p;
    while (size--) *out++ = (BYTE)value;
    return p;
}

enum { width = 263, height = 201, count = 128 };
static DWORD times[2 + 3 * 4];
static int result = 2;

static void lock(IDirectDrawSurface *s, DDSURFACEDESC *d, int bytes)
{
    d->dwSize = sizeof(*d);
    if (IDirectDrawSurface_Lock(s, NULL, d, DDLOCK_WAIT, NULL)) ExitProcess(10);
    if (d->lPitch < width * bytes || d->ddpfPixelFormat.dwRGBBitCount != bytes * 8) ExitProcess(11);
}

static void unlock(IDirectDrawSurface *s, DDSURFACEDESC *d)
{
    if (IDirectDrawSurface_Unlock(s, d->lpSurface)) ExitProcess(12);
}

static DWORD pixel(int x, int y)
{
    /* Transparent runs, opaque runs and isolated pixels. */
    return ((x / 4 + 3 * y) % 5 == 0 || (x ^ y) % 13 == 0) ? 5 : 0x00322d41u + ((x + y) & 31);
}

static void measure(IDirectDrawSurface *src, IDirectDrawSurface *dst, int bytes, int w, int h, BOOL key)
{
    DDSURFACEDESC d = {0};
    lock(dst, &d, bytes);
    memset(d.lpSurface, 0x9b, d.lPitch * height);
    unlock(dst, &d);
    RECT region = {1, 2, w + 1, h + 2};
    const DWORD flags = DDBLTFAST_WAIT | (key ? DDBLTFAST_SRCCOLORKEY : 0);
    LARGE_INTEGER start, end;
    for (unsigned i = 0; i < count + 3; ++i) {
        if (i == 3 && !QueryPerformanceCounter(&start)) ExitProcess(20);
        if (IDirectDrawSurface_BltFast(dst, 3, 4, src, &region, flags)) ExitProcess(21);
    }
    if (!QueryPerformanceCounter(&end)) ExitProcess(22);
    times[result++] = end.LowPart - start.LowPart;
    lock(dst, &d, bytes);
    /* Check the output as well as the untouched border and row padding. */
    for (int y = 0; y < height; ++y) {
        const BYTE *row = (BYTE *)d.lpSurface + y * d.lPitch;
        for (int b = 0; b < d.lPitch; ++b) {
            const int x = b / bytes;
            BYTE expected = 0x9b;
            if (x >= 3 && x < w + 3 && y >= 4 && y < h + 4) {
                const DWORD color = pixel(x - 2, y - 2);
                if (!key || color != 5) expected = (BYTE)(color >> (8 * (b % bytes)));
            }
            if (row[b] != expected) ExitProcess(30 + bytes + key * 10);
        }
    }
    unlock(dst, &d);
}

static void test(IDirectDraw *dd, int bytes)
{
    IDirectDrawSurface *src = NULL, *dst = NULL;
    DDSURFACEDESC d = {0};
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_CAPS;
    d.dwWidth = width;
    d.dwHeight = height;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    if (IDirectDraw_SetDisplayMode(dd, 640, 480, bytes * 8)) ExitProcess(50 + bytes);
    if (IDirectDraw_CreateSurface(dd, &d, &src, NULL) || IDirectDraw_CreateSurface(dd, &d, &dst, NULL))
        ExitProcess(60 + bytes);
    DDCOLORKEY color = {5, 5};
    if (IDirectDrawSurface_SetColorKey(src, DDCKEY_SRCBLT, &color)) ExitProcess(70 + bytes);
    lock(src, &d, bytes);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            DWORD value = pixel(x, y);
            BYTE *p = (BYTE *)d.lpSurface + y * d.lPitch + x * bytes;
            for (int b = 0; b < bytes; ++b) p[b] = (BYTE)(value >> (8 * b));
        }
    unlock(src, &d);
    for (int mode = 0; mode <= 1; ++mode) {
        measure(src, dst, bytes, 32, 32, mode);
        measure(src, dst, bytes, 255, 191, mode);
    }
    IDirectDrawSurface_Release(dst);
    IDirectDrawSurface_Release(src);
}

void mainCRTStartup(void)
{
    WNDCLASSA cls = {0};
    IDirectDraw *dd = NULL;
    LARGE_INTEGER frequency;
    if (!QueryPerformanceFrequency(&frequency) || frequency.HighPart || !frequency.LowPart) ExitProcess(1);
    times[0] = frequency.LowPart;
    times[1] = count;
    cls.lpfnWndProc = DefWindowProcA;
    cls.lpszClassName = "SurfaceTest";
    RegisterClassA(&cls);
    HWND window = CreateWindowA(cls.lpszClassName, "DirectDraw", WS_POPUP | WS_VISIBLE,
                                0, 0, 640, 480, NULL, NULL, NULL, NULL);
    if (!window || DirectDrawCreate(NULL, &dd, NULL)) ExitProcess(2);
    if (IDirectDraw_SetCooperativeLevel(dd, window, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)) ExitProcess(3);
    test(dd, 1);
    test(dd, 2);
    test(dd, 4);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_Release(dd);
    HANDLE f = CreateFileA("C:\\N98BLT.DAT", GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    DWORD written;
    if (f == INVALID_HANDLE_VALUE || !WriteFile(f, times, sizeof times, &written, NULL) || written != sizeof times)
        ExitProcess(4);
    CloseHandle(f);
    ExitProcess(0);
}
