/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Direct3D 7 fullscreen comparison, with an identical scene in both devices.
 * Both modes request the same primary flipping chain, with DirectDraw
 * choosing the memory placement, as in tools/d3d_rgb_fixture.c. The
 * only renderer selection is the device GUID. The separate palette mode
 * exercises an indexed DirectDraw flipping chain without a D3D device. */
#define COBJMACROS
#define DIRECTDRAW_VERSION 0x0700
#define DIRECT3D_VERSION 0x0700
#include <windows.h>
#include <initguid.h>
#include <ddraw.h>
#include <d3d.h>

enum { Width = 1024, Height = 768, Columns = 32, Rows = 23,
       Cell = 32, SceneVertices = Columns * Rows * 6, MarkerBits = 12,
       LayerCount = 3 };
#define VertexFormat (D3DFVF_XYZRHW | D3DFVF_DIFFUSE)

typedef struct Vertex {
    float x, y, z, rhw;
    DWORD color;
} Vertex;
typedef HRESULT (WINAPI *CreateDraw)(GUID *, void **, REFIID, IUnknown *);

static Vertex scene[SceneVertices], marker[MarkerBits * 6];
static Vertex layers[LayerCount][SceneVertices];
static BOOL running = TRUE;

static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_CLOSE || (message == WM_KEYDOWN && w == VK_ESCAPE)) {
        running = FALSE;
        return 0;
    }
    return DefWindowProcA(window, message, w, l);
}

static void pump(void)
{
    MSG message;
    while (PeekMessageA(&message, NULL, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) running = FALSE;
        TranslateMessage(&message);
        DispatchMessageA(&message);
    }
}

/* Match individual command-line tokens, skipping the executable name. */
static BOOL argument(const char *name)
{
    const char *p = GetCommandLineA();
    if (*p == '"') {
        ++p;
        while (*p && *p != '"') ++p;
        if (*p) ++p;
    } else {
        while (*p && *p != ' ' && *p != '\t') ++p;
    }
    while (*p) {
        while (*p == ' ' || *p == '\t') ++p;
        const char *begin = p, *word = name;
        while (*p && *p != ' ' && *p != '\t') ++p;
        while (begin < p && *word == *begin) { ++word; ++begin; }
        if (begin == p && !*word) return TRUE;
    }
    return FALSE;
}

static void vertex(Vertex *v, int x, int y, DWORD color)
{
    v->x = (float)x;
    v->y = (float)y;
    v->z = 0.5f;
    v->rhw = 1.0f;
    v->color = color;
}

static void quad(Vertex *v, int x, int y, int w, int h,
                 DWORD tl, DWORD tr, DWORD bl, DWORD br)
{
    vertex(v + 0, x, y, tl);
    vertex(v + 1, x + w, y, tr);
    vertex(v + 2, x, y + h, bl);
    vertex(v + 3, x, y + h, bl);
    vertex(v + 4, x + w, y, tr);
    vertex(v + 5, x + w, y + h, br);
}

static DWORD rgb(unsigned r, unsigned g, unsigned b)
{
    return 0xff000000u | r << 16 | g << 8 | b;
}

static DWORD terrain_color(unsigned col, unsigned row, unsigned variation)
{
    unsigned accent = 144 + ((col * 13 + row * 17 + variation * 7) & 63);
    unsigned low = 24 + ((col * 5 + row * 3 + variation * 13) & 63);
    /* Red/orange upper-left, green upper-right, blue lower-left,
       and yellow lower-right. The asymmetry makes orientation visible. */
    if (row < Rows / 2)
        return col < Columns / 2 ? rgb(accent, low, 20) : rgb(low, accent, 28);
    return col < Columns / 2 ? rgb(22, low, accent) : rgb(accent, accent, low);
}

static void make_scene(void)
{
    for (unsigned row = 0; row < Rows; ++row) {
        for (unsigned col = 0; col < Columns; ++col) {
            Vertex *v = scene + (row * Columns + col) * 6;
            quad(v, col * Cell + 1, row * Cell + 1, Cell - 2, Cell - 2,
                 terrain_color(col, row, 0), terrain_color(col, row, 3),
                 terrain_color(col, row, 7), terrain_color(col, row, 11));
        }
    }
}

static DWORD layer_color(unsigned layer, unsigned col, unsigned row, unsigned variation)
{
    static const unsigned alpha[LayerCount] = {64, 96, 128};
    DWORD color = terrain_color((col + (layer + 1) * 7) % Columns,
                                (row + (layer + 1) * 5) % Rows,
                                variation + (layer + 1) * 17);
    return (alpha[layer] << 24) | (color & 0x00ffffffu);
}

/* The blended grids abut and cover the entire viewport, including the
   bottom strip. Their geometry and vertex colors are constant across frames. */
static void make_layers(void)
{
    for (unsigned layer = 0; layer < LayerCount; ++layer) {
        for (unsigned row = 0; row < Rows; ++row) {
            int y = row * Height / Rows;
            int h = (row + 1) * Height / Rows - y;
            for (unsigned col = 0; col < Columns; ++col) {
                Vertex *v = layers[layer] + (row * Columns + col) * 6;
                quad(v, col * Cell, y, Cell, h,
                     layer_color(layer, col, row, 0), layer_color(layer, col, row, 3),
                     layer_color(layer, col, row, 7), layer_color(layer, col, row, 11));
            }
        }
    }
}

static void make_marker(unsigned frame)
{
    for (unsigned bit = 0; bit < MarkerBits; ++bit) {
        DWORD color = (frame & (1u << bit)) ? 0xffe0e0f0u : 0xff303848u;
        quad(marker + bit * 6, 12 + bit * 18, Height - 22, 14, 14,
             color, color, color, color);
    }
}

enum { PaletteBand = 240, PaletteBandCount = 8, PaletteStrip = 30,
       PaletteShades = 56 };
static PALETTEENTRY indexed_colors[256];

static void palette_color(unsigned index, unsigned r, unsigned g, unsigned b)
{
    indexed_colors[index].peRed = (BYTE)r;
    indexed_colors[index].peGreen = (BYTE)g;
    indexed_colors[index].peBlue = (BYTE)b;
    indexed_colors[index].peFlags = 0;
}

static void animate_palette(unsigned frame)
{
    for (unsigned i = 0; i < PaletteBandCount; ++i) {
        unsigned phase = (frame + i * 32) & 255;
        palette_color(PaletteBand + i, phase, 255 - phase, phase ^ 128);
    }
}

static void make_palette(void)
{
    palette_color(0, 16, 24, 40);
    palette_color(1, 48, 56, 72);
    palette_color(2, 224, 224, 240);
    for (unsigned shade = 0; shade < PaletteShades; ++shade) {
        unsigned accent = 96 + shade * 2;
        unsigned low = 24 + shade;
        palette_color(16 + shade, accent, low, 20);
        palette_color(16 + PaletteShades + shade, low, accent, 28);
        palette_color(16 + 2 * PaletteShades + shade, 22, low, accent);
        palette_color(16 + 3 * PaletteShades + shade, accent, accent, low);
    }
    animate_palette(0);
}

/* The four quadrants have distinct ramps. Grid lines and the changing
 * shades within cells expose orientation, pitch and indexed-color errors. */
static BYTE palette_pixel(unsigned x, unsigned y)
{
    if (y >= Height - PaletteStrip) {
        if (x >= 256 && y >= Height - 22 && y < Height - 8)
            return PaletteBand + (x - 256) / 96;
        return 0;
    }
    if (x % Cell == 0 || y % Cell == 0) return 0;
    unsigned quadrant = (x >= Width / 2) + 2 * (y >= Height / 2);
    unsigned shade = (x / 4 + y / 4 + 7 * (x / Cell) + 13 * (y / Cell)) % PaletteShades;
    return (BYTE)(16 + quadrant * PaletteShades + shade);
}

/* Both buffers get the same static pixels on their first use. After that
 * only the binary marker rectangle is locked and written each frame. */
static HRESULT palette_scene(IDirectDraw7 *draw, IDirectDrawSurface7 *primary,
                             IDirectDrawSurface7 *back, HWND window, DWORD flip_flags,
                             unsigned *step)
{
    IDirectDrawPalette *palette = NULL;
    unsigned frame = 0, seeded = 0;
    const unsigned marker_left = 12, marker_top = Height - 22;
    RECT marker_rect = {12, Height - 22, 12 + (MarkerBits - 1) * 18 + 14, Height - 8};
    HRESULT result;

#define PALETTE_CHECK(number, operation) do { *step = number; result = (operation); if (FAILED(result)) goto done; } while (0)
    make_palette();
    PALETTE_CHECK(30, IDirectDraw7_CreatePalette(draw, DDPCAPS_8BIT | DDPCAPS_ALLOW256,
                                                indexed_colors, &palette, NULL));
    PALETTE_CHECK(31, IDirectDrawSurface7_SetPalette(primary, palette));
    while (running) {
        pump();
        if (!running) break;
        const BOOL seed = seeded < 2;
        RECT *rect = seed ? NULL : &marker_rect;
        DDSURFACEDESC2 lock = {0};
        lock.dwSize = sizeof lock;
        PALETTE_CHECK(32, IDirectDrawSurface7_Lock(back, rect, &lock, DDLOCK_WAIT, NULL));
        if (!lock.lpSurface || lock.lPitch < (seed ? Width : marker_rect.right - marker_rect.left)) {
            IDirectDrawSurface7_Unlock(back, rect);
            PALETTE_CHECK(33, DDERR_INVALIDPARAMS);
        }
        BYTE *pixels = lock.lpSurface;
        if (seed) {
            for (unsigned y = 0; y < Height; ++y)
                for (unsigned x = 0; x < Width; ++x)
                    pixels[y * lock.lPitch + x] = palette_pixel(x, y);
            pixels += marker_top * lock.lPitch + marker_left;
        }
        for (unsigned bit = 0; bit < MarkerBits; ++bit)
            for (unsigned y = 0; y < 14; ++y)
                for (unsigned x = 0; x < 14; ++x)
                    pixels[y * lock.lPitch + bit * 18 + x] = frame & (1u << bit) ? 2 : 1;
        PALETTE_CHECK(34, IDirectDrawSurface7_Unlock(back, rect));
        animate_palette(frame);
        PALETTE_CHECK(35, IDirectDrawPalette_SetEntries(palette, 0, PaletteBand,
                                                       PaletteBandCount, indexed_colors + PaletteBand));
        PALETTE_CHECK(36, IDirectDrawSurface7_Flip(primary, NULL, flip_flags));
        if (seeded == 0) SetWindowTextA(window, "N98palette");
        if (seed) ++seeded;
        ++frame;
    }
    result = S_OK;
done:
    if (palette) IDirectDrawPalette_Release(palette);
    return result;
#undef PALETTE_CHECK
}

/* A distinct title names the failed operation. Keep it available to a runner
 * even after restoring the desktop. HRESULT is also logged for diagnosis. */
void mainCRTStartup(void)
{
    const BOOL indexed = argument("palette");
    const BOOL rgb555 = !indexed && argument("rgb555");
    const BOOL hal = rgb555 || argument("hal");
    const BOOL blended = !rgb555 && argument("layers");
    const DWORD flip_flags = DDFLIP_WAIT | (argument("novsync") ? DDFLIP_NOVSYNC : 0);
    const HINSTANCE instance = GetModuleHandleA(NULL);
    WNDCLASSA klass = {0};
    HWND window = NULL;
    HMODULE library = NULL;
    IDirectDraw7 *draw = NULL;
    IDirectDrawSurface7 *primary = NULL, *back = NULL;
    IDirect3D7 *d3d = NULL;
    IDirect3DDevice7 *device = NULL;
    DDSURFACEDESC2 chain = {0};
    DDSCAPS2 caps = {0};
    D3DVIEWPORT7 viewport = {0, 0, Width, Height, 0.0f, 1.0f};
    HRESULT result = E_FAIL;
    unsigned step = 0;
    BOOL exclusive = FALSE;
    unsigned frame = 0;
    BOOL announced = FALSE;

#define CHECK(number, operation) do { step = number; result = (operation); if (FAILED(result)) goto done; } while (0)
    klass.lpfnWndProc = procedure;
    klass.hInstance = instance;
    klass.lpszClassName = "N98sceneClass";
    CHECK(1, RegisterClassA(&klass) ? S_OK : E_FAIL);
    window = CreateWindowExA(0, klass.lpszClassName, "N98scene", WS_POPUP | WS_VISIBLE,
                             0, 0, Width, Height, NULL, NULL, instance, NULL);
    CHECK(2, window ? S_OK : E_FAIL);
    SetForegroundWindow(window);
    library = LoadLibraryA("DDRAW.DLL");
    CHECK(3, library ? S_OK : E_FAIL);
    CreateDraw create = (CreateDraw)GetProcAddress(library, "DirectDrawCreateEx");
    CHECK(4, create ? S_OK : E_FAIL);
    CHECK(5, create(NULL, (void **)&draw, &IID_IDirectDraw7, NULL));
    CHECK(6, IDirectDraw7_SetCooperativeLevel(draw, window, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWREBOOT));
    exclusive = TRUE;
    CHECK(7, IDirectDraw7_SetDisplayMode(draw, Width, Height, indexed ? 8 : rgb555 ? 16 : 32, 0, 0));

    chain.dwSize = sizeof chain;
    chain.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    chain.dwBackBufferCount = 1;
    chain.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX |
                          (indexed ? 0 : DDSCAPS_3DDEVICE);
    CHECK(8, IDirectDraw7_CreateSurface(draw, &chain, &primary, NULL));
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    CHECK(9, IDirectDrawSurface7_GetAttachedSurface(primary, &caps, &back));
    if (indexed) {
        result = palette_scene(draw, primary, back, window, flip_flags, &step);
        goto done;
    }
    if (rgb555) {
        DDPIXELFORMAT format = {0};
        format.dwSize = sizeof format;
        CHECK(37, IDirectDrawSurface7_GetPixelFormat(back, &format));
        CHECK(38, (format.dwFlags & DDPF_RGB) && format.dwRGBBitCount == 16 &&
                  format.dwRBitMask == 0x7c00 && format.dwGBitMask == 0x03e0 &&
                  format.dwBBitMask == 0x001f ? S_OK : DDERR_INVALIDPIXELFORMAT);
    }
    CHECK(10, IDirectDrawSurface7_GetCaps(back, &caps));
    {
        char detail[80];
        wsprintfA(detail, "N98scene %s back_caps=%08lx", hal ? "hal" : "rgb", (unsigned long)caps.dwCaps);
        OutputDebugStringA(detail);
    }
    CHECK(11, IDirectDraw7_QueryInterface(draw, &IID_IDirect3D7, (void **)&d3d));
    CHECK(12, IDirect3D7_CreateDevice(d3d, hal ? &IID_IDirect3DHALDevice : &IID_IDirect3DRGBDevice, back, &device));
    CHECK(13, IDirect3DDevice7_SetViewport(device, &viewport));
    CHECK(14, IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_LIGHTING, FALSE));
    CHECK(15, IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_ZENABLE, FALSE));
    CHECK(16, IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE));
    CHECK(17, IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD));
    make_scene();
    if (blended) {
        CHECK(18, IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA));
        CHECK(19, IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA));
        make_layers();
    }
    while (running) {
        pump();
        if (!running) break;
        make_marker(frame);
        CHECK(20, IDirect3DDevice7_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0xff101828u, 1.0f, 0));
        CHECK(21, IDirect3DDevice7_BeginScene(device));
        CHECK(22, IDirect3DDevice7_DrawPrimitive(device, D3DPT_TRIANGLELIST, VertexFormat, scene, SceneVertices, 0));
        if (blended) {
            CHECK(26, IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE));
            for (unsigned layer = 0; layer < LayerCount; ++layer) {
                CHECK(27, IDirect3DDevice7_DrawPrimitive(device, D3DPT_TRIANGLELIST, VertexFormat,
                                                        layers[layer], SceneVertices, 0));
            }
            CHECK(28, IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE));
        }
        CHECK(23, IDirect3DDevice7_DrawPrimitive(device, D3DPT_TRIANGLELIST, VertexFormat, marker, MarkerBits * 6, 0));
        CHECK(24, IDirect3DDevice7_EndScene(device));
        CHECK(25, IDirectDrawSurface7_Flip(primary, NULL, flip_flags));
        if (!announced) {
            SetWindowTextA(window, rgb555 ? "N98rgb555 hal" :
                           blended ? (hal ? "N98layers hal" : "N98layers rgb")
                                   : (hal ? "N98scene hal" : "N98scene rgb"));
            announced = TRUE;
        }
        ++frame;
    }
    result = S_OK;

done:
    if (device) IDirect3DDevice7_Release(device);
    if (d3d) IDirect3D7_Release(d3d);
    if (back) IDirectDrawSurface7_Release(back);
    if (primary) IDirectDrawSurface7_Release(primary);
    if (exclusive) {
        IDirectDraw7_RestoreDisplayMode(draw);
        IDirectDraw7_SetCooperativeLevel(draw, window, DDSCL_NORMAL);
    }
    if (draw) IDirectDraw7_Release(draw);
    if (library) FreeLibrary(library);
    if (FAILED(result)) {
        char title[32], detail[80];
        wsprintfA(title, "N98error_%u", step);
        wsprintfA(detail, "%s HRESULT=%08lx", title, (unsigned long)result);
        OutputDebugStringA(detail);
        if (!window) {
            window = CreateWindowExA(0, "STATIC", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                    32, 32, 320, 160, NULL, NULL, instance, NULL);
        }
        if (window) {
            SetWindowLongA(window, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
            SetWindowTextA(window, title);
            SetWindowPos(window, HWND_TOP, 32, 32, 320, 160, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        }
        while (running) {
            pump();
            if (running) WaitMessage();
        }
    }
    if (window) DestroyWindow(window);
    ExitProcess(FAILED(result) ? step : 0);
#undef CHECK
}
