// SPDX-License-Identifier: GPL-2.0-or-later
// Menu-bar only. A passive AppKit monitor exists only while Device Hub
// is active. Its mask excludes all keys, primary clicks and primary drags.
// AppKit sends the primary click through Device Hub as usual.
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#include "Canvas.h"
#include <string>

@interface MouseRelay : NSObject <NSApplicationDelegate>
@end

@implementation MouseRelay {
    N98Link *_link;
    std::string _name;
    NSStatusItem *_status;
    NSMenuItem *_detail;
    NSRunningApplication *_hub;
    id _monitor;
    CGWindowID _window;
    N98Canvas _canvas;
    CGRect _bounds;
    NSPoint _lastHover;
    HostWheel _wheel;
    uint64_t _nextCheck;
    uint32_t _panelWidth, _panelHeight;
    BOOL _valid;
    BOOL _down, _seen;
    uint32_t _lastZoom;
    uint64_t _start;
}

- (void)cancel {
    if (_down) n98_push(_link, {N98Release, 0, 0});
    _down = NO;
}

- (BOOL)live {
    const auto now = n98_now();
    const auto guest = n98_load(&_link->guestTime);
    return guest && now < guest + 1000000000ull && n98_load(&_link->enabled);
}

// Only the geometry of a single visible Device Hub canvas is used. Never
// read a window image or title. Stop on ambiguity instead of guessing.
- (BOOL)canvas {
    const auto flags = kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements;
    NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(flags, kCGNullWindowID));
    CGWindowID found = 0;
    CGRect rect = CGRectZero;
    for (NSDictionary *item in windows) {
        if ([item[(__bridge NSString *)kCGWindowOwnerPID] intValue] != _hub.processIdentifier ||
            [item[(__bridge NSString *)kCGWindowLayer] intValue] != 0) continue;
        CGRect r;
        if (!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)item[(__bridge NSString *)kCGWindowBounds], &r)
            || r.size.width < 260 || r.size.height < 260) continue;
        if (found) return NO;
        found = [item[(__bridge NSString *)kCGWindowNumber] unsignedIntValue];
        rect = r;
    }
    if (!found || (_window && found != _window)) return NO;
    _window = found;
    if (!CGSizeEqualToSize(_bounds.size, rect.size)) n98_store(&_link->zoom, 0);
    _bounds = rect;
    return YES;
}

- (void)resetInput {
    [self cancel];
    _wheel.Reset();
    n98_store(&_link->hover, 0);
}

// One hit check for all three paths. Recheck the window on every press,
// when the panel rotates and during movement, without enumerating the
// window list at the mouse report rate.
- (BOOL)locate:(CGPoint *)local press:(BOOL)press hover:(BOOL)hover {
    const auto now = n98_now();
    const auto width = n98_load(&_link->width);
    const auto height = n98_load(&_link->height);
    const bool rotated = width != _panelWidth || height != _panelHeight;
    if (rotated || press || now >= _nextCheck) {
        _panelWidth = width;
        _panelHeight = height;
        const auto oldBounds = _bounds;
        _valid = [self canvas];
        _nextCheck = now + 100000000ull;
        if (rotated || !CGRectEqualToRect(oldBounds, _bounds)) [self resetInput];
    }
    if (!_valid) { [self resetInput]; return NO; }
    // Check the frontmost window at the pointer. A remote event's target
    // process field is insufficient to identify the actual iPad window.
    const NSPoint point = NSEvent.mouseLocation;
    if ([NSWindow windowNumberAtPoint:point belowWindowWithWindowNumber:0] != _window) {
        [self resetInput];
        return NO;
    }
    const auto size = _bounds.size;
    *local = CGPointMake(point.x - _bounds.origin.x,
        CGDisplayBounds(CGMainDisplayID()).size.height - point.y - _bounds.origin.y);
    // A zoomed-in screen may extend beyond the previous projection. Make
    // that hover available for calibration before testing the old bounds.
    if (hover) {
        _lastHover = point;
        n98_hover(_link, local->x - size.width / 2, local->y - n98_center_y(size.height), now);
    } else {
        n98_store(&_link->hover, 0);
    }
    _canvas = n98_canvas(size.width, size.height, width, height, n98_load(&_link->zoom));
    if (_canvas.contains(local->x, local->y)) return YES;
    [self cancel];
    _wheel.Reset();
    return NO;
}

- (void)handle:(NSEvent *)event {
    if (!_hub.active || ![self live]) { [self resetInput]; return; }
    const auto type = event.type;
    const BOOL press = type == NSEventTypeRightMouseDown;
    const BOOL hover = type == NSEventTypeMouseMoved;
    const BOOL scroll = type == NSEventTypeScrollWheel;
    if ((hover || scroll) && _down) return;
    CGPoint local;
    if (![self locate:&local press:press hover:hover]) return;
    if (hover) {
        n98_push(_link, _canvas.input(N98Hover, local.x, local.y));
        return;
    }
    if (scroll) {
        HostScrollEvent raw;
        raw.precise = event.hasPreciseScrollingDeltas;
        raw.points_y = event.scrollingDeltaY;
        raw.points_x = event.scrollingDeltaX;
        raw.lines_y = event.deltaY;
        raw.lines_x = event.deltaX;
        raw.begin = (event.phase & NSEventPhaseBegan) != 0;
        raw.momentum = event.momentumPhase != NSEventPhaseNone;
        const auto delta = n98_scroll(_wheel, raw, _canvas.scale());
        if (!delta.x && !delta.y) return;
        auto input = _canvas.input(N98Scroll, local.x, local.y);
        input.vertical = delta.y;
        input.horizontal = delta.x;
        n98_push(_link, input);
        return;
    }
    if (press) {
        if (_down) return;
        _down = YES;
    } else if (!_down) return;
    const int kind = press ? N98Down : type == NSEventTypeRightMouseUp ? N98Up : N98Drag;
    if (!n98_push(_link, _canvas.input(kind, local.x, local.y)) || kind == N98Up) _down = NO;
}

- (void)stop {
    if (_monitor) { [NSEvent removeMonitor:_monitor]; _monitor = nil; }
    _nextCheck = 0;
    [self resetInput];
}

- (void)focusChanged:(NSNotification *)notice {
    [self tick:nil];
}

- (void)tick:(NSTimer *)timer {
    const auto now = n98_now();
    n98_store(&_link->hostTime, now);
    const auto guest = n98_load(&_link->guestTime);
    if (guest && !_seen) {
        _seen = YES;
        _panelWidth = n98_load(&_link->width);
        _panelHeight = n98_load(&_link->height);
        _valid = [self canvas];
        NSLog(@"Neo98 simulator mouse link connected, window=%d", _valid);
    }
    if ((_seen && (!guest || now > guest + 10000000000ull)) ||
        (!_seen && now > _start + 60000000000ull) || _hub.terminated) {
        [NSApp terminate:nil];
        return;
    }
    const BOOL active = [self live] && _hub.active;
    const auto zoom = n98_load(&_link->zoom);
    if (zoom != _lastZoom) {
        _lastZoom = zoom;
        if (zoom) NSLog(@"Neo98 simulator display scale %.4f", double(zoom) / N98Unit);
    }
    if (!active) {
        [self stop];
    } else if (!_monitor) {
        __weak MouseRelay *weakSelf = self;
        _monitor = [NSEvent addGlobalMonitorForEventsMatchingMask:
            NSEventMaskMouseMoved | NSEventMaskScrollWheel |
            NSEventMaskRightMouseDown | NSEventMaskRightMouseDragged | NSEventMaskRightMouseUp
            handler:^(NSEvent *event) { [weakSelf handle:event]; }];
    } else if (n98_load(&_link->hover)) {
        // A user can pause over an icon before clicking. Refresh only the
        // same stationary hover, never follow a primary drag or emit input.
        if (NSEqualPoints(NSEvent.mouseLocation, _lastHover)) {
            CGPoint unused;
            [self locate:&unused press:NO hover:YES];
        } else {
            n98_store(&_link->hover, 0);
        }
    }
    NSString *state = !guest ? @"正在连接" : ![self live] ? @"等待 Win98 桌面" :
                      !active ? @"等待原模拟器前台运行" : !_monitor ? @"鼠标转发不可用" :
                      !_valid ? @"请只保留一个模拟器窗口" :
                      !zoom ? @"请点一下 Win98 桌面靠边处校准" : @"已连接 iPad 模拟器";
    if (![_detail.title isEqualToString:state]) _detail.title = state;
}

- (void)applicationDidFinishLaunching:(NSNotification *)note {
    NSArray *hubs = [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dt.Devices"];
    NSString *path = [NSBundle.mainBundle pathForResource:@"Session" ofType:@"txt"];
    NSString *name = path ? [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil] : nil;
    if (hubs.count != 1 || !name || !(_link = n98_map(name.UTF8String, 1))) {
        [NSApp terminate:nil]; return;
    }
    _name = name.UTF8String;
    _hub = hubs.firstObject;
    _start = n98_now();
    _status = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
    _status.button.title = @"Neo98";
    NSMenu *menu = [NSMenu new];
    _detail = [menu addItemWithTitle:@"等待模拟器" action:nil keyEquivalent:@""];
    [menu addItem:NSMenuItem.separatorItem];
    [menu addItemWithTitle:@"退出鼠标转发" action:@selector(terminate:) keyEquivalent:@""].target = NSApp;
    _status.menu = menu;
    NSNotificationCenter *center = NSWorkspace.sharedWorkspace.notificationCenter;
    [center addObserver:self selector:@selector(focusChanged:) name:NSWorkspaceDidActivateApplicationNotification object:nil];
    [center addObserver:self selector:@selector(focusChanged:) name:NSWorkspaceDidDeactivateApplicationNotification object:nil];
    [self tick:nil];
    NSTimer *timer = [NSTimer timerWithTimeInterval:0.1 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
}

- (void)applicationWillTerminate:(NSNotification *)note {
    [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:self];
    if (!_link) return;
    [self stop];
    n98_close(_link, _name.c_str());
}
@end

int main() {
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        MouseRelay *delegate = [MouseRelay new];
        app.delegate = delegate;
        [app run];
        app.delegate = nil;
        (void)delegate;
    }
    return 0;
}
