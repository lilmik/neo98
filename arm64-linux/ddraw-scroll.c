/* SPDX-License-Identifier: GPL-2.0-or-later
 * Win32 DirectDraw exercise: wrap a moving star field, then blit sprites
 * from a colour-keyed atlas onto the back buffer of a flipping primary.
 * There are no external assets or dependencies on the host clock rate.
 */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>

#ifndef DEPTH
#define DEPTH 16
#endif
#ifndef SPRITES
#define SPRITES 96
#endif
enum { Width = 640, Height = 480, Side = 24 };
static PALETTEENTRY colors[256];
static DWORD color[256];
static BOOL rgb555;

static void require(HRESULT hr, UINT step)
{
    if (FAILED(hr)) {
        char line[96];
        wsprintfA(line, "SCROLL error step=%u hr=%08lx", step, (DWORD)hr);
        OutputDebugStringA(line);
        ExitProcess(step);
    }
}

static void shade(unsigned i, int r, int g, int b)
{
    colors[i] = (PALETTEENTRY){(BYTE)r, (BYTE)g, (BYTE)b, 0};
    if (DEPTH == 8) color[i] = i;
    else if (DEPTH == 32) color[i] = (r << 16) | (g << 8) | b;
    else if (rgb555) color[i] = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
    else color[i] = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
}

static void palette(void)
{
    for (int i = 0; i < 64; ++i) {
        shade(1+i, 7+i/2, 12+i/3, 33+i);
        shade(65+i, 12+i*3, 58+i*3, 129+i*2);
        shade(129+i, 125+i*2, 46+i*3, 20+i);
    }
    shade(193, 218, 249, 255);
    shade(194, 255, 252, 196);
    shade(195, 255, 255, 255);
}

static unsigned hash(unsigned n)
{
    n = (n ^ (n >> 16)) * 0x7feb352du;
    n = (n ^ (n >> 15)) * 0x846ca68bu;
    return n ^ (n >> 16);
}

static int wave(int x, int range)
{
    x %= range * 2;
    return x <= range ? x : range * 2 - x;
}

static unsigned sky(int x, int y)
{
    unsigned star = hash((unsigned)(x + Width*y) + 13);
    if (!(star & 511)) return (star & 512) ? 195 : 124;
    int ridge = wave(x,160) + wave(x,80)/2;
    int d = y - 115 - ridge;
    int v = (d*d) / 450;
    return 1 + (v < 42 ? 42 - v : 0) + wave(y,120)/12 + (star & 3);
}

static unsigned planet(int x, int y)
{
    int kind = x / Side;
    x = x % Side - 12;
    y -= 12;
    int radius = kind < 2 ? 10 : 6;
    if (x*x + y*y > radius*radius) return 0;
    int d = (x+4)*(x+4) + (y+4)*(y+4);
    if (d < 5) return kind & 1 ? 194 : 193;
    int level = 60 - d/4 + wave(14 + y + (x*x)/28,3);
    return ((kind & 1) ? 129 : 65) + (level > 0 ? level : 0);
}

static IDirectDrawSurface *image(IDirectDraw *dd, int w, int h, BOOL sprites)
{
    DDSURFACEDESC d = {0};
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    IDirectDrawSurface *s = NULL;
    require(IDirectDraw_CreateSurface(dd, &d, &s, NULL), 10);
    require(IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT, NULL), 11);
    for (int y = 0; y < h; ++y) {
        BYTE *p = (BYTE *)d.lpSurface + y * d.lPitch;
        for (int x = 0; x < w; ++x) {
            DWORD c = color[sprites ? planet(x,y) : sky(x,y)];
            if (DEPTH == 8) p[x] = (BYTE)c;
            if (DEPTH == 16) ((WORD *)p)[x] = (WORD)c;
            if (DEPTH == 32) ((DWORD *)p)[x] = c;
        }
    }
    require(IDirectDrawSurface_Unlock(s, NULL), 12);
    if (sprites) {
        DDCOLORKEY k = {0,0};
        require(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCBLT, &k), 13);
    }
    return s;
}

void mainCRTStartup(void)
{
#ifdef SCALE_TO_DESKTOP
    int width = GetSystemMetrics(SM_CXSCREEN), height = GetSystemMetrics(SM_CYSCREEN);
#else
    int width = Width, height = Height;
#endif
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = DefWindowProcA;
    wc.lpszClassName = "NeoScroll";
    RegisterClassA(&wc);
    HWND w = CreateWindowExA(0, wc.lpszClassName, "DirectDraw", WS_POPUP | WS_VISIBLE,
                             0, 0, width, height, NULL, NULL, NULL, NULL);
    if (!w) ExitProcess(1);
    IDirectDraw *dd = NULL;
    IDirectDrawSurface *front = NULL, *back = NULL;
    IDirectDrawPalette *pal = NULL;
    require(DirectDrawCreate(NULL, &dd, NULL), 2);
    require(IDirectDraw_SetCooperativeLevel(dd, w, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), 3);
    require(IDirectDraw_SetDisplayMode(dd, width, height, DEPTH), 4);
    DDSURFACEDESC d = {0};
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    d.dwBackBufferCount = 1;
    require(IDirectDraw_CreateSurface(dd, &d, &front, NULL), 5);
    DDSCAPS caps = {DDSCAPS_BACKBUFFER};
    require(IDirectDrawSurface_GetAttachedSurface(front, &caps, &back), 6);
    if (DEPTH == 16) {
        DDPIXELFORMAT format = {0};
        format.dwSize = sizeof format;
        require(IDirectDrawSurface_GetPixelFormat(back, &format), 18);
        rgb555 = format.dwRBitMask == 0x7c00;
        if (!rgb555 && format.dwRBitMask != 0xf800) ExitProcess(19);
        OutputDebugStringA(rgb555 ? "SCROLL RGB555" : "SCROLL RGB565");
    }
    palette();
    if (DEPTH == 8) {
        require(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, colors, &pal, NULL), 7);
        require(IDirectDrawSurface_SetPalette(front, pal), 8);
    }
    IDirectDrawSurface *field = image(dd, Width, Height, FALSE);
    IDirectDrawSurface *atlas = image(dd, Side*4, Side, TRUE);
#ifdef SCALE_TO_DESKTOP
    IDirectDrawSurface *canvas = image(dd, Width, Height, FALSE);
    OutputDebugStringA("SCROLL StretchBlt from 640x480");
#else
    IDirectDrawSurface *canvas = back;
#endif
    DWORD start = GetTickCount();
    for (int frame = 0; ; ++frame) {
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            if ((m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) ||
                m.message == WM_QUIT || m.message == WM_CLOSE) goto done;
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        int shift = frame % Width;
        RECT a = {shift,0,Width,Height}, b = {0,0,shift,Height};
        require(IDirectDrawSurface_BltFast(canvas, 0, 0, field, &a, DDBLTFAST_WAIT), 14);
        if (shift)
            require(IDirectDrawSurface_BltFast(canvas, Width-shift, 0, field, &b, DDBLTFAST_WAIT), 15);
        for (int i = 0; i < SPRITES; ++i) {
            unsigned seed = hash(i+8);
            int sx = (i % 4)*Side;
            RECT src = {sx, 0, sx+Side, Side};
            int x = wave((seed & 2047) + frame*(1+i%4), Width-Side);
            int y = wave(((seed>>12)&2047) + frame*(1+i%3), Height-Side);
            require(IDirectDrawSurface_BltFast(canvas, x, y, atlas, &src,
                                               DDBLTFAST_WAIT | DDBLTFAST_SRCCOLORKEY), 16);
        }
#ifdef SCALE_TO_DESKTOP
        require(IDirectDrawSurface_Blt(back, NULL, canvas, NULL, DDBLT_WAIT, NULL), 20);
#endif
        require(IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT), 17);
        if ((frame+1)%120 == 0) {
            char report[112];
            wsprintfA(report, "SCROLL depth=%u sprites=%u frames=%u ms=%lu", DEPTH, SPRITES, frame+1,
                      GetTickCount()-start);
            OutputDebugStringA(report);
        }
    }
done:
#ifdef SCALE_TO_DESKTOP
    IDirectDrawSurface_Release(canvas);
#endif
    IDirectDrawSurface_Release(atlas);
    IDirectDrawSurface_Release(field);
    IDirectDrawSurface_Release(back);
    IDirectDrawSurface_Release(front);
    if (pal) IDirectDrawPalette_Release(pal);
    IDirectDraw_RestoreDisplayMode(dd);
    IDirectDraw_Release(dd);
    ExitProcess(0);
}
