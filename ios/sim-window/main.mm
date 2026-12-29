// SPDX-License-Identifier: GPL-2.0-or-later
// A normal Mac window. Use only the location belonging to each AppKit
// mouse event, never a sampled system cursor position or a pointer grab.
#import <AppKit/AppKit.h>
#include <SDL.h>
#include <SDL_syswm.h>
#include <algorithm>
#include <cmath>
#include <string>
#include "../runtime/SimulatorWindow.h"

@interface N98Surface : NSView
@property(nonatomic, copy) void (^pointer)(NSPoint, int, bool, bool);
@end
@implementation N98Surface
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }
- (void)sendPointer:(NSEvent *)e bit:(int)bit down:(bool)down drag:(bool)drag {
    self.pointer([self convertPoint:e.locationInWindow fromView:nil], bit, down, drag);
}
- (void)mouseDown:(NSEvent *)e      { [self sendPointer:e bit:1 down:true  drag:false]; }
- (void)rightMouseDown:(NSEvent *)e { [self sendPointer:e bit:2 down:true  drag:false]; }
- (void)mouseUp:(NSEvent *)e        { [self sendPointer:e bit:1 down:false drag:false]; }
- (void)rightMouseUp:(NSEvent *)e   { [self sendPointer:e bit:2 down:false drag:false]; }
- (void)otherMouseDown:(NSEvent *)e { if (e.buttonNumber == 2) [self sendPointer:e bit:4 down:true  drag:false]; }
- (void)otherMouseUp:(NSEvent *)e   { if (e.buttonNumber == 2) [self sendPointer:e bit:4 down:false drag:false]; }
- (void)mouseMoved:(NSEvent *)e     { [self sendPointer:e bit:0 down:false drag:false]; }
- (void)mouseDragged:(NSEvent *)e   { [self sendPointer:e bit:0 down:false drag:true]; }
- (void)rightMouseDragged:(NSEvent *)e { [self mouseDragged:e]; }
- (void)otherMouseDragged:(NSEvent *)e { [self mouseDragged:e]; }
@end

namespace {
SDL_Rect fit(int w, int h, int fw, int fh) {
    if (w < 1 || h < 1 || fw < 1 || fh < 1) return {};
    const double scale = std::min(double(w) / fw, double(h) / fh);
    const int x = int(std::lround(fw * scale)), y = int(std::lround(fh * scale));
    return {(w - x) / 2, (h - y) / 2, x, y};
}

struct Window {
    SDL_Window *view = nullptr;
    SDL_Renderer *renderer = nullptr;
    SDL_Texture *texture = nullptr;
    N98Link *link = nullptr;
    std::string name;
    uint32_t last = 0;
    int width = 0, height = 0, buttons = 0, win = 0;
    N98Surface *surface = nil;
    bool down[256]{};
    bool seen = false, live = false, redraw = true, shown = false;

    ~Window() {
        surface.pointer = nil;
        [surface removeFromSuperview];
        if (link) n98_close(link, name.c_str());
        if (texture) SDL_DestroyTexture(texture);
        if (renderer) SDL_DestroyRenderer(renderer);
        if (view) SDL_DestroyWindow(view);
        SDL_Quit();
    }

    bool start() {
        NSString *path = [NSBundle.mainBundle pathForResource:@"Session" ofType:@"txt"];
        if (!path) return false;
        NSString *idString = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
        if (!idString) return false;
        name = idString.UTF8String;
        if (!(link = n98_map(name.c_str(), 1))) return false;
        SDL_SetHintWithPriority(SDL_HINT_MOUSE_AUTO_CAPTURE, "0", SDL_HINT_OVERRIDE);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
        if (SDL_Init(SDL_INIT_VIDEO) < 0) return false;
        view = SDL_CreateWindow("Neo98Mouse · 正在连接 iPad 模拟器", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                820, 615, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
        if (!view || !(renderer = SDL_CreateRenderer(view, -1, 0))) return false;
        SDL_SysWMinfo info{};
        SDL_VERSION(&info.version);
        if (!SDL_GetWindowWMInfo(view, &info) || info.subsystem != SDL_SYSWM_COCOA) return false;
        NSWindow *window = info.info.cocoa.window;
        NSView *content = window.contentView;
        surface = [[N98Surface alloc] initWithFrame:content.bounds];
        surface.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        surface.pointer = ^(NSPoint p, int bit, bool press, bool drag) {
            if (!live || (!bit && drag != (buttons != 0))) return;
            if (win && bit) win = -1;
            move(int(floor(p.x)), int(floor(p.y)), bit, press);
        };
        [content addSubview:surface];
        window.acceptsMouseMovedEvents = YES;
        SDL_SetWindowMinimumSize(view, 320, 240);
        SDL_SetRenderDrawColor(renderer, 14, 36, 43, 255);
        return true;
    }

    void release() {
        if (live) n98_push(link, {N98Release});
        buttons = win = 0;
        std::fill_n(down, 256, false);
    }

    void move(int x, int y, int bit = 0, bool press = false) {
        if (!width || !height || (!press && bit && !(buttons & bit))) return;
        int w, h;
        SDL_GetWindowSize(view, &w, &h);
        const auto area = fit(w, h, width, height);
        if (!area.w || !area.h) return;
        const SDL_Point point{x, y};
        if (!SDL_PointInRect(&point, &area) && !buttons) return;
        const int gx = std::clamp((x - area.x) * width / area.w, 0, width - 1);
        const int gy = std::clamp((y - area.y) * height / area.h, 0, height - 1);
        if (press) buttons |= bit;
        else buttons &= ~bit;
        if (!n98_push(link, {N98Move, gx, gy, buttons})) release();
    }

    void key(const SDL_KeyboardEvent &event) {
        const int code = event.keysym.scancode;
        if (event.repeat || code < 4 || code > 0xe7) return;
        const bool pressed = event.type == SDL_KEYDOWN;
        if (code == SDL_SCANCODE_LGUI || code == SDL_SCANCODE_RGUI) {
            if (pressed) {
                win = !win && std::none_of(down, down + 256, [](bool k) { return k; }) ? code : -1;
            } else {
                if (win == code) n98_push(link, {N98Win, code == SDL_SCANCODE_LGUI ? 0x5b : 0x5c});
                win = 0;
            }
            return;
        }
        if (win) win = -1;
        // Preserve macOS shortcuts and the break of a previously held key.
        if ((pressed && (event.keysym.mod & KMOD_GUI)) || down[code] == pressed) return;
        if (code > 0x65 && code < 0xe0) return;
        down[code] = pressed;
        if (!n98_push(link, {N98Key, code, pressed})) release();
    }

    bool event(const SDL_Event &e) {
        if (e.type == SDL_QUIT) return false;
        if (e.type == SDL_WINDOWEVENT) {
            switch (e.window.event) {
            case SDL_WINDOWEVENT_CLOSE: return false;
            case SDL_WINDOWEVENT_MINIMIZED:
            case SDL_WINDOWEVENT_FOCUS_LOST: release(); break;
            default: redraw = true; break;
            }
            return true;
        }
        if (!live) return true;
        switch (e.type) {
        case SDL_MOUSEWHEEL: {
            if (win) win = -1;
            int sign = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -120 : 120;
            n98_push(link, {N98Wheel, int(std::lround(e.wheel.preciseY * sign)),
                            int(std::lround(e.wheel.preciseX * sign))});
            break;
        }
        case SDL_KEYDOWN: case SDL_KEYUP: key(e.key); break;
        default: break;
        }
        return true;
    }

    void update() {
        if (last == n98_load(&link->serial) || !n98_lock(link)) return;
        const int w = int(link->width), h = int(link->height);
        if (w > 0 && h > 0 && w <= N98MaxSide && h <= N98MaxSide) {
            if (width != w || height != h || !texture) {
                if (buttons) release();
                if (texture) SDL_DestroyTexture(texture);
                texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_BGRA32, SDL_TEXTUREACCESS_STREAMING, w, h);
                width = w; height = h;
            }
            if (texture && SDL_UpdateTexture(texture, nullptr, n98_pixels(link), w * 4) == 0) {
                last = n98_load(&link->serial);
                redraw = true;
            }
        }
        n98_unlock(link);
    }

    void run() {
        const auto started = n98_now();
        for (;;) @autoreleasepool {
            const auto now = n98_now();
            n98_store(&link->windowTime, now);
            const auto guest = n98_load(&link->guestTime);
            if (guest) seen = true;
            if (!seen && now - started > 60000000000ull) break;
            if (seen && (!guest || now > guest + 10000000000ull)) break;
            const bool next = guest && now < guest + 1000000000ull && n98_load(&link->enabled);
            if (next != live) {
                if (!next) release();
                SDL_SetWindowTitle(view, next ? "Neo98Mouse · Windows 98" : "Neo98Mouse · 等待 Windows 98");
            }
            live = next;
            if (live) update();
            if (!shown && last) {
                // Activate our own window once when its first image is ready.
                // Never take focus back from another app after that.
                shown = true;
                if (@available(macOS 14.0, *)) [NSApp activate];
                else [NSApp activateIgnoringOtherApps:YES];
                SDL_RaiseWindow(view);
                [surface.window orderFrontRegardless];
            }
            if (redraw) {
                int w, h;
                SDL_GetRendererOutputSize(renderer, &w, &h);
                SDL_RenderClear(renderer);
                if (texture) {
                    const auto dest = fit(w, h, width, height);
                    SDL_RenderCopy(renderer, texture, nullptr, &dest);
                }
                SDL_RenderPresent(renderer);
                redraw = false;
            }
            SDL_Event e;
            if (SDL_WaitEventTimeout(&e, live ? 8 : 45)) {
                do { if (!event(e)) return; } while (SDL_PollEvent(&e));
            }
        }
    }
};
}

int main(int, char **) {
    @autoreleasepool {
        Window window;
        if (!window.start()) {
            fprintf(stderr, "Could not start simulator window: %s\n", SDL_GetError());
            return 1;
        }
        window.run();
    }
    return 0;
}
