/* SPDX-License-Identifier: GPL-2.0-or-later
 * Exercise DirectDraw texture access through Win98's Direct3D 3 interface.
 * The host checks the number of uploads. The guest checks actual pixels.
 */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>

enum { unmodified, read_only, writable, change_color, passes = 16, side = 128 };
static const WORD green = 0x07e0, blue = 0x001f;
static void check(HRESULT result) { if (FAILED(result)) ExitProcess(2); }

static void access_texture(IDirectDrawSurface4 *texture, unsigned pass, WORD color)
{
    if (pass && MODE == unmodified) return;
    DDSURFACEDESC2 lock = {0};
    lock.dwSize = sizeof lock;
    DWORD flags = DDLOCK_WAIT | (pass && MODE == read_only ? DDLOCK_READONLY : 0);
    check(IDirectDrawSurface4_Lock(texture, NULL, &lock, flags, NULL));
    if (lock.lPitch < side * 2 || lock.ddpfPixelFormat.dwRGBBitCount != 16) ExitProcess(3);
    if (pass && *(WORD *)lock.lpSurface != (MODE == change_color && !(pass & 1) ? blue : green))
        ExitProcess(4);
    if (!pass || MODE == change_color) {
        for (unsigned y = 0; y < side; ++y) {
            WORD *row = (WORD *)((BYTE *)lock.lpSurface + y * lock.lPitch);
            for (unsigned x = 0; x < side; ++x) row[x] = color;
        }
    }
    check(IDirectDrawSurface4_Unlock(texture, NULL));
}

void mainCRTStartup(void)
{
    IDirectDraw *base;
    IDirectDraw4 *dd;
    IDirect3D3 *d3d;
    IDirect3DDevice3 *device;
    IDirect3DViewport3 *viewport;
    IDirectDrawSurface4 *target, *texture;
    IDirect3DTexture2 *map;
    check(DirectDrawCreate(NULL, &base, NULL));
    check(IDirectDraw_QueryInterface(base, &IID_IDirectDraw4, (void **)&dd));
    check(IDirectDraw4_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL));
    DDSURFACEDESC2 d = {0};
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_CAPS | DDSD_PIXELFORMAT;
    d.dwWidth = d.dwHeight = 64;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_RGB;
    d.ddpfPixelFormat.dwRGBBitCount = 16;
    d.ddpfPixelFormat.dwRBitMask = 0xf800;
    d.ddpfPixelFormat.dwGBitMask = 0x07e0;
    d.ddpfPixelFormat.dwBBitMask = 0x001f;
    check(IDirectDraw4_CreateSurface(dd, &d, &target, NULL));
    check(IDirectDraw4_QueryInterface(dd, &IID_IDirect3D3, (void **)&d3d));
    check(IDirect3D3_CreateDevice(d3d, &IID_IDirect3DHALDevice, target, &device, NULL));
    check(IDirect3D3_CreateViewport(d3d, &viewport, NULL));
    check(IDirect3DDevice3_AddViewport(device, viewport));
    D3DVIEWPORT2 vp = {0};
    vp.dwSize = sizeof vp;
    vp.dwWidth = vp.dwHeight = 64;
    vp.dvClipX = -1;
    vp.dvClipY = vp.dvMaxZ = 1;
    vp.dvClipWidth = vp.dvClipHeight = 2;
    check(IDirect3DViewport3_SetViewport2(viewport, &vp));
    check(IDirect3DDevice3_SetCurrentViewport(device, viewport));
    d.dwWidth = d.dwHeight = side;
    d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY;
    check(IDirectDraw4_CreateSurface(dd, &d, &texture, NULL));
    check(IDirectDrawSurface4_QueryInterface(texture, &IID_IDirect3DTexture2, (void **)&map));
    check(IDirect3DDevice3_SetRenderState(device, D3DRENDERSTATE_ZENABLE, FALSE));
    check(IDirect3DDevice3_SetRenderState(device, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE));
    check(IDirect3DDevice3_SetRenderState(device, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_DECAL));
    D3DTLVERTEX vertices[] = {
        {.sx=0,  .sy=0,  .sz=.5f, .rhw=1, .color=0xffff0000, .tu=0, .tv=0},
        {.sx=64, .sy=0,  .sz=.5f, .rhw=1, .color=0xffff0000, .tu=1, .tv=0},
        {.sx=0,  .sy=64, .sz=.5f, .rhw=1, .color=0xffff0000, .tu=0, .tv=1}
    };
    for (unsigned pass = 0; pass < passes; ++pass) {
        const WORD color = MODE == change_color && (pass & 1) ? blue : green;
        check(IDirect3DDevice3_SetTexture(device, 0, NULL));
        access_texture(texture, pass, color);
        check(IDirect3DDevice3_SetTexture(device, 0, map));
        check(IDirect3DDevice3_BeginScene(device));
        check(IDirect3DDevice3_DrawPrimitive(device, D3DPT_TRIANGLELIST, D3DFVF_TLVERTEX, vertices, 3, 0));
        check(IDirect3DDevice3_EndScene(device));
        DDSURFACEDESC2 lock = {0};
        lock.dwSize = sizeof lock;
        check(IDirectDrawSurface4_Lock(target, NULL, &lock, DDLOCK_WAIT | DDLOCK_READONLY, NULL));
        if (*(WORD *)((BYTE *)lock.lpSurface + 10 * lock.lPitch + 20) != color) ExitProcess(5);
        check(IDirectDrawSurface4_Unlock(target, NULL));
    }
    IDirect3DDevice3_Release(device);
    IDirect3DViewport3_Release(viewport);
    IDirect3DTexture2_Release(map);
    IDirectDrawSurface4_Release(texture);
    IDirectDrawSurface4_Release(target);
    IDirect3D3_Release(d3d);
    IDirectDraw4_Release(dd);
    IDirectDraw_Release(base);
    HANDLE ok = CreateFileA("C:\\N98LCK.OK", GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (ok == INVALID_HANDLE_VALUE) ExitProcess(6);
    CloseHandle(ok);
    ExitProcess(0);
}
