// SPDX-License-Identifier: GPL-2.0-or-later
// An Explorer queue can have focus, capture and outstanding DCs while a
// different process still owns the DirectDraw primary. No guest files needed.
#include "gdi.h"
#include "gdi_font_catalog.h"
#include "dib_dbcs.h"
#include "user.h"
#include "win98_text_profile.h"
#include "user_settings.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

using namespace User;

static void start()
{
    // Minimal FNT 2.0 resource with one 1 x 1 glyph for USER's stock font.
    unsigned char font[143]{};
    font[1] = 2;
    font[2] = sizeof font;
    font[0x4a] = font[0x56] = font[0x58] = 1;
    font[0x5f] = font[0x60] = 'A';
    font[118] = 1;
    font[120] = 122;
    font[122] = 0x80;
    font[105] = 123;
    std::memcpy(font + 123, "MS Sans Serif", 14);
    assert(GdiFonts::InstallFnt("TEST.FON", font, sizeof font, true));
    assert(Initialize());
    SetHostFrameFollowsMode(true);  // Mobile publishes the native mode and scales in Flutter.
}

static HWND create(unsigned process, const char *name, int width, int height, unsigned thread = 0)
{
    if (!thread) thread = process * 11;
    BindTask(process, thread);
    assert(RegisterClass(name, 1, 0, 0));
    const auto h = CreateWindow(name, "", 0x90000000u, 0, 0, width, height, 0, 0, 0, thread);
    assert(h);
    CompleteCreation(h);
    return h;
}

static void paint(Gdi::HDC dc, int x, unsigned color)
{
    const auto brush = Gdi::CreateSolidBrush(color);
    Gdi::RECT area{x, 4, x + 8, 12};
    Gdi::FillRect(dc, &area, brush);
    Gdi::DeleteObject(brush);
}

static unsigned pixel(int x) { return ScreenBits()[5 * ScreenStride() + x]; }

static unsigned publishedPixel(int x)
{
    int width, height;
    PixelsSize(width, height);
    assert(width == 640 && height == 400);
    unsigned word;
    std::memcpy(&word, Pixels() + 4 * (5 * width + x), sizeof word);
    return word & 0xffffff;
}

static void expectMessage(HWND h, unsigned msg)
{
    Message m{};
    assert(PeekMessage(&m, 0, msg, msg, true, false));
    assert(m.hwnd == h && m.message == msg);
}

static void expectNoInput()
{
    Message m{};
    assert(!PeekMessage(&m, 0, 0x100, 0x109, true, false));
    assert(!PeekMessage(&m, 0, 0x200, 0x20e, true, false));
}

static void checkEditTextProfile()
{
    // The same byte pair has distinct glyphs in the two code pages.
    unsigned char gbk[1100]{}, big5[1100]{};
    constexpr unsigned gbkGlyph = 0x3044, big5Glyph = 0x4e2d;
    auto table = [](unsigned char *bytes, unsigned glyph) {
        auto word = [&](unsigned offset, unsigned value) {
            bytes[offset] = value & 255;
            bytes[offset + 1] = value >> 8;
        };
        word(16, 16);
        constexpr unsigned base = 32;
        word(base + 0xa4 * 2, 256);
        word(base + (256 + 0xa4) * 2, glyph);
    };
    table(gbk, gbkGlyph);
    table(big5, big5Glyph);
    const auto previousGbk = Win98Ansi::dbcs, previousBig5 = Win98Ansi::big5;
    const auto previousPage = Win98Ansi::chinesePage;
    const auto previousRasterizer = DibDbcs::rasterize;
    Win98Ansi::dbcs = {gbk, sizeof gbk};
    Win98Ansi::big5 = {big5, sizeof big5};
    Win98Ansi::chinesePage = 936;

    static std::vector<unsigned> glyphs;
    DibDbcs::rasterize = [](unsigned glyph, unsigned, DibDbcs::Glyph &out) {
        glyphs.push_back(glyph);
        out = {};
        out.Set(0, 0);
        return true;
    };
    const auto edit = CreateWindow("EDIT", "\xa4\xa4", 0x90000000u,
                                   20, 20, 100, 30, 0, 0, 0, 22);
    assert(edit && IsEdit(edit) && WindowProcess(edit) == 2);
    CompleteCreation(edit);
    auto expectGlyph = [&](unsigned process, unsigned thread, Win98Text::Profile profile) {
        BindTask(process, thread);
        assert(Win98Text::active == profile);
        glyphs.clear();
        assert(InvalidateRect(edit, nullptr, true));
        assert(Render());
        assert(!glyphs.empty());
        for (unsigned glyph : glyphs) assert(glyph == big5Glyph);
        assert(CurrentProcess() == process && CurrentThread() == thread);
        assert(Win98Text::active == profile);
        assert(Win98Ansi::chinesePage == 936);
        assert(Win98Ansi::Page(936) == &Win98Ansi::dbcs);
    };
    expectGlyph(2, 22, Win98Text::Profile::Big5WithSjis);
    expectGlyph(1, 11, Win98Text::Profile::System);
    BindTask(2, 22);
    DestroyWindow(edit);
    DibDbcs::rasterize = previousRasterizer;
    Win98Ansi::dbcs = previousGbk;
    Win98Ansi::big5 = previousBig5;
    Win98Ansi::chinesePage = previousPage;
}

struct DesktopState {
    HMENU menu = 0;
    bool opened = false;
    int pixelSize = 0;
    unsigned char background[4]{};
};

static void checkMenuAnimation(HWND desk, DesktopState &sample, int depth)
{
    // Advance the guest clock explicitly. Composing twice at one tick must
    // neither start a new animation nor invalidate the same menu again.
    assert(SetScreenMode(800, 600, depth));
    Render();
    const auto dc = GetDC(desk);
    const auto brush = Gdi::CreateSolidBrush(0x808000); // COLORREF, teal
    Gdi::RECT area{0, 0, 800, 600};
    Gdi::FillRect(dc, &area, brush);
    Gdi::DeleteObject(brush);
    ReleaseDC(desk, dc);
    sample.opened = false;
    sample.pixelSize = depth / 8;
    std::memcpy(sample.background, ScreenBits() + 155 * ScreenStride() + 290 * sample.pixelSize, sample.pixelSize);
    static unsigned now = 1000;
    static MetadataTask metadata{};
    SetMetadataProvider(nullptr, [](void *) { return &metadata; }, [](void *) { return now; });
    const unsigned prefs = SystemSettings().preferences;
    SystemSettings().preferences |= 2;
    sample.menu = CreateMenu(true);
    assert(sample.menu && AppendMenu(sample.menu, 0, 1, "A", 0));
    SetMenuCallbacks(&sample, [](void *, unsigned, unsigned, unsigned, unsigned) { return 0u; },
        [](void *data) {
            auto &s = *static_cast<DesktopState *>(data);
            assert(!s.opened);
            s.opened = true;
            const auto window = PopupWindowForMenu(s.menu);
            assert(window && TrackedPopupWindow(window));
            Gdi::RECT rect{};
            assert(GetWindowRect(window, &rect));
            assert(rect.left >= 0 && rect.top >= 0 && rect.right <= 800 && rect.bottom <= 600);
            auto coverage = [&] {
                unsigned changed = 0;
                for (int y = rect.top; y < rect.bottom; ++y)
                    for (int x = rect.left; x < rect.right; ++x)
                    {
                        const auto *p = ScreenBits() + y * ScreenStride() + s.pixelSize * x;
                        changed += std::memcmp(p, s.background, s.pixelSize) != 0;
                    }
                return changed;
            };
            ServeControlPaints();
            Render();
            assert(coverage() == 0);
            assert(!Dirty());
            assert(!Render());
            now += 88;
            assert(Dirty());
            assert(Render());
            const auto halfway = coverage();
            assert(halfway > 0);
            assert(!Dirty());
            now += 87;
            assert(Render());
            assert(coverage() > halfway);
            now += 50;
            assert(!Dirty());
            EndMenu();
            return 0u;
        }, [](void *) { return 11u; });
    TrackPopup(sample.menu, 0, 290, 155, desk);
    assert(sample.opened);
    SetMenuCallbacks(nullptr, nullptr, nullptr, nullptr);
    DestroyMenu(sample.menu);
    SetMetadataProvider(nullptr, nullptr, nullptr);
    SystemSettings().preferences = prefs;
}

int main()
{
    start();
    DesktopState desktop;
    int game;
    assert(AttachProcess(1, &desktop) && AttachProcess(2, &game, R"(D:\Elemarts\FT.exe)"));
    const auto desk = create(1, "Desk", 820, 615);
    const auto screenDC = GetDC(0);
    assert(screenDC);
    SetFocus(desk);
    const auto oldKey = CaptureKey(32, 0, true, 57, false);
    CaptureKey(32, 0, false, 57, false);

    const auto play = create(2, "Play", 640, 400);
    assert(Win98Text::active == Win98Text::Profile::Big5WithSjis);
    checkEditTextProfile();
    SetFocus(play);
    SetExclusiveMode(true);
    assert(SetScreenMode(640, 400, 8));
    assert(IsolatedDisplayProcess() == 2);
    int x = 853, y = 470;
    ConfinePointer(x, y);
    assert(x == 639 && y == 399);
    BindTask(1, 11);
    assert(Win98Text::active == Win98Text::Profile::System);
    SetFocus(desk);
    CaptureOperation(1, desk);
    const auto deskDC = GetDC(desk);
    Render();
    assert(deskDC && ScreenBits());
    const auto before = pixel(5), other = pixel(25);
    paint(deskDC, 4, 0xffffff);
    paint(screenDC, 24, 0xffffff);
    assert(pixel(5) == before && pixel(25) == other);

    RouteInput(oldKey);
    auto deliver = [](const InputPacket &p, void *target) {
        assert(InputContext(p) == target);
        RouteInput(p);
    };
    deliver(CaptureKey(38, 0, true, 72, true), &game);
    assert(GetAsyncKeyState(38) == 0);
    deliver(CaptureMouse(100, 100, 1, 50), &game);
    deliver(CaptureWheel(120, 55), &game);
    deliver(CaptureMouse(100, 100, 0, 60), &game);
    deliver(CaptureMouse(100, 100, 2, 70), &game);
    deliver(CaptureMouse(100, 100, 0, 75), &game);
    expectNoInput();
    BindTask(2, 22);
    assert((GetAsyncKeyState(38) & 0x8001) == 0x8001);
    assert(!(GetAsyncKeyState(32) & 1));
    deliver(CaptureKey(38, 0, false, 72, true), &game);
    expectMessage(play, 0x100);
    expectMessage(play, 0x101);
    expectMessage(play, 0x200);
    expectMessage(play, 0x201);
    expectMessage(play, 0x202);
    expectMessage(play, 0x204);
    expectMessage(play, 0x205);
    expectMessage(play, 0x20a);
    expectNoInput();

    const auto ownDC = GetDC(0);
    assert(ownDC);
    paint(ownDC, 4, 0xffffff);
    paint(ownDC, 24, 0xffffff);
    assert(pixel(5) != before && pixel(25) != other);
    ReleaseDC(0, ownDC);

    // The dedicated Ctrl+Alt+Del thread lives in Explorer, but only its
    // dialog may cover the game. Clicking outside must not activate it.
    SetSystemInputThread(33);
    const auto dialog = create(1, "SystemDialog", 210, 155, 33);
    SetFocus(dialog);
    Gdi::RECT bounds{};
    assert(IndexedSystemDialog(bounds));
    assert(bounds.left == 0 && bounds.top == 0 && bounds.right == 210 && bounds.bottom == 155);
    Render();
    const auto modalDC = GetDC(dialog);
    paint(modalDC, 4, 0);
    assert(pixel(5) == before);
    ReleaseDC(dialog, modalDC);
    // One index, two colours. CPU snapshots must match Metal, including
    // all three bytes, without changing the game's underlying palette.
    assert(pixel(5) == 0 && pixel(350) == 0);
    const unsigned original = ScreenColors()[0], gameColor = 0x61a27c;
    assert(SetScreenColors(0, 1, &gameColor));
    assert(publishedPixel(5) == 0 && publishedPixel(350) == gameColor);
    assert(ScreenColors()[0] == gameColor);
    assert(SetScreenColors(0, 1, &original));
    deliver(CaptureKey(27, 0, true, 1, false), &desktop);
    deliver(CaptureKey(27, 0, false, 1, false), &desktop);
    expectMessage(dialog, 0x100);
    expectMessage(dialog, 0x101);
    const auto outside = CaptureMouse(350, 215, 1, 101);
    assert(!InputContext(outside));
    RouteInput(outside);
    RouteInput(CaptureMouse(350, 215, 0, 102));
    expectNoInput();
    // Hardware Escape can dismiss the dialog before key-up arrives.
    deliver(CaptureKey(27, 0, true, 1, false), &desktop);
    expectMessage(dialog, 0x100);
    DestroyWindow(dialog);
    SetSystemInputThread(0);
    BindTask(2, 22);
    SetFocus(play);
    Render();
    assert(!IndexedSystemDialog(bounds));
    assert(!GetAsyncKeyState(27));
    auto escUp = CaptureKey(27, 0, false, 1, false);
    assert(KeyEventHotKeys(escUp));
    RouteInput(escUp);
    assert(IsolatedDisplayProcess() == 2);
    assert(InputContext({}) == &game);
    expectNoInput();
    deliver(CaptureKey(27, 0, true, 1, false), &game);
    deliver(CaptureKey(27, 0, false, 1, false), &game);
    expectMessage(play, 0x100);
    expectMessage(play, 0x101);

    // No display mode change on the way out. Visibility and cached clips
    // must still be restored, and stale clicks must not reach Explorer.
    const auto stale = CaptureMouse(120, 120, 2, 80);
    SetExclusiveMode(false);
    ShowWindow(play, 0);
    BindTask(1, 11);
    SetFocus(desk);
    Render();
    RouteInput(stale);
    const auto drag = CaptureMouse(120, 120, 2, 85);
    assert(!drag.buttons && !drag.changed && !drag.state[2]);
    RouteInput(drag);
    RouteInput(CaptureMouse(120, 120, 0, 90));
    assert(!GetAsyncKeyState(2));
    expectNoInput();
    paint(deskDC, 4, 0);
    paint(screenDC, 24, 0);
    assert(pixel(5) == before && pixel(25) == other);
    paint(deskDC, 4, 0xffffff);
    paint(screenDC, 24, 0xffffff);
    assert(pixel(5) != before && pixel(25) != other);
    deliver(CaptureMouse(120, 120, 2, 1000), &desktop);
    deliver(CaptureMouse(120, 120, 0, 1010), &desktop);
    expectMessage(desk, 0x204);
    expectMessage(desk, 0x205);
    expectNoInput();
    ReleaseDC(desk, deskDC);
    ReleaseDC(0, screenDC);
    for (int depth : {8, 16, 32}) checkMenuAnimation(desk, desktop, depth);
    ReleaseProcessWindows(2);
    ReleaseProcessWindows(1);
    DetachProcess(2);
    DetachProcess(1);
    Shutdown();
    std::puts("exclusive screen, focus, capture, mouse, keyboard and handoff passed");
}
