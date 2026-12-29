// SPDX-License-Identifier: GPL-2.0-or-later
// Menu-bar only. A passive AppKit monitor exists only while Device Hub
// is active. Its mask excludes every key, ordinary motion and left clicks.
// AppKit sends the primary click through Device Hub as usual.
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#include "Canvas.h"
#include <string>

@interface RightRelay : NSObject <NSApplicationDelegate>
@end

@implementation RightRelay {
    N98Link *_link;
    std::string _name;
    NSStatusItem *_status;
    NSMenuItem *_detail;
    NSRunningApplication *_hub;
    id _monitor;
    CGWindowID _window;
    CGRect _screen;
    BOOL _down, _seen;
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
    // Measured visible display within this iPad 10 portrait canvas,
    // excluding the Device Hub toolbar and bezel. Moving it is harmless.
    if (!n98_canvas_matches(rect.size.width, rect.size.height,
                            n98_load(&_link->width), n98_load(&_link->height))) return NO;
    _window = found;
    _screen = CGRectMake(rect.origin.x + N98Left, rect.origin.y + N98Top, N98Width, N98Height);
    return YES;
}

- (void)handle:(NSEvent *)event {
    if (!_hub.active || ![self live]) { [self cancel]; return; }
    const BOOL press = event.type == NSEventTypeRightMouseDown;
    if (!press && !_down) return;
    // Use the frontmost window at the Mac pointer, not the target PID
    // field of a bridged event. Keep the original click in Device Hub.
    const NSPoint point = NSEvent.mouseLocation;
    const CGPoint p = CGPointMake(point.x, CGDisplayBounds(CGMainDisplayID()).size.height - point.y);
    if (press) {
        if (_down || ![self canvas] || !CGRectContainsPoint(_screen, p) ||
            [NSWindow windowNumberAtPoint:point belowWindowWithWindowNumber:0] != _window) return;
        _down = YES;
    } else if (!CGRectContainsPoint(_screen, p)) {
        [self cancel];
        return;
    }
    const int kind = press ? N98Down : event.type == NSEventTypeRightMouseUp ? N98Up : N98Drag;
    if (!n98_push(_link, n98_canvas_input(kind, p.x - _screen.origin.x, p.y - _screen.origin.y)) ||
        kind == N98Up) _down = NO;
}

- (void)stop {
    if (_monitor) { [NSEvent removeMonitor:_monitor]; _monitor = nil; }
    [self cancel];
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
        [self canvas];
        NSLog(@"Neo98 simulator right-button link connected");
    }
    if ((_seen && (!guest || now > guest + 10000000000ull)) ||
        (!_seen && now > _start + 60000000000ull) || _hub.terminated) {
        [NSApp terminate:nil];
        return;
    }
    const BOOL active = [self live] && _hub.active;
    if (!active) {
        [self stop];
    } else if (!_monitor) {
        __weak RightRelay *weakSelf = self;
        _monitor = [NSEvent addGlobalMonitorForEventsMatchingMask:
            NSEventMaskRightMouseDown | NSEventMaskRightMouseDragged | NSEventMaskRightMouseUp
            handler:^(NSEvent *event) { [weakSelf handle:event]; }];
    }
    NSString *state = !guest ? @"正在连接" : ![self live] ? @"等待 Win98 桌面" :
                      !active ? @"等待原模拟器前台运行" : !_monitor ? @"鼠标右键不可用" : @"已连接 iPad 模拟器";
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
    [menu addItemWithTitle:@"退出右键转发" action:@selector(terminate:) keyEquivalent:@""].target = NSApp;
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
    [self stop];
    if (_link) n98_close(_link, _name.c_str());
}
@end

int main() {
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        RightRelay *delegate = [RightRelay new];
        app.delegate = delegate;
        [app run];
        app.delegate = nil;
        (void)delegate;
    }
    return 0;
}
