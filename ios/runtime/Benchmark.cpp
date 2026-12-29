// SPDX-License-Identifier: GPL-2.0-or-later
// Opt-in UI test. Send ordinary mouse and keyboard events through
// Mobile.cpp. Never replace the benchmark's timers, scenes or score.
#include "Mobile.h"
#if TARGET_OS_SIMULATOR || defined(NEO98_DEVICE_TESTING)
#include "user.h"
#include "gpu_backend.h"
#include "../../mobile/runtime/Outputs.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using Clock = std::chrono::steady_clock;
struct Step {
    enum Action { Wait, Center, Click, Key, Dump, Run } action;
    int x = 0, y = 0;
    const char *title = nullptr;
    double delay = 0.6;
};
// Same 32-bit textures/color, double buffering, hardware T&L and 16-bit
// depth project selected by tools/benchmark_macos_games.py.
constexpr Step project[] = {
    {Step::Wait, 0, 0, "3DMark2000", 1.5},
    {Step::Center, -30, -12, nullptr, 3},
    {Step::Click, 516, 216, nullptr, 1.0},
    {Step::Wait, 0, 0, "Display and CPU Settings", 1},
    {Step::Center, 30, 45}, {Step::Key, 36}, {Step::Key, 40}, {Step::Key, 13},
    {Step::Center, 30, -64}, {Step::Key, 35}, {Step::Key, 38}, {Step::Key, 13},
    {Step::Center, -118, 47}, {Step::Key, 36}, {Step::Key, 13}, {Step::Dump},
    {Step::Center, 18, 185, nullptr, 2.0}, {Step::Dump}, {Step::Click, 421, 407},
    {Step::Run}
};
constexpr Step defaults[] = {
    {Step::Wait, 0, 0, "3DMark2000", 1.5}, {Step::Center, -32, 37}, {Step::Run}
};
const Step *step;
int cx, cy;
double next, heartbeat;
Clock::time_point begin;
bool renderWindow;
void snapshot(bool children) {
    unsigned nodes[512] = {}, n = 0;
    User::WindowSnapshot(User::GetDesktopWindow(), nodes, 512, n);
    std::fprintf(stderr, "NEO98 HOST tops foreground=%x focus=%x\n", User::ForegroundActiveWindow(), User::GetFocus());
    for (unsigned i = 0; i < n; ++i) {
        const unsigned h = nodes[i];
        const bool child = (User::Parent(h) && User::Parent(h) != User::GetDesktopWindow()) || (User::Style(h) & 0x40000000u);
        if ((!children && child) || !User::IsVisible(h)) continue;
        char cls[80] = {}, title[180] = {};
        Gdi::RECT r{};
        User::GetClassName(h, cls, sizeof cls);
        User::GetWindowText(h, title, sizeof title);
        User::GetWindowRect(h, &r);
        std::fprintf(stderr, "NEO98 HOST %s id=%x visible=1 frame=%d,%d,%d,%d style=%08x process=%u props=0 class=%s title=%s\n",
            child ? "child" : "top", h, r.left, r.top, r.right, r.bottom, User::Style(h),
            User::WindowProcess(h), cls, title);
    }
}
}

void neo98_mark_begin(const char *file, int custom) {
    if (!std::freopen(file, "w", stderr)) return;
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    step = custom ? project : defaults;
    begin = Clock::now();
    std::fprintf(stderr, "MARK begin custom=%d uncapped=%d\n", custom, !!std::getenv("NEO98_UNCAPPED"));
}
int neo98_mark_active() { return step != nullptr; }
void neo98_mark_tick() {
    if (!step) return;
    const double now = std::chrono::duration<double>(Clock::now() - begin).count();
    if (now < next) return;
    if (!cx) {
        int w = 0, h = 0;
        User::PixelsSize(w, h);
        if (!w || !h) return;
        cx = w / 2;
        cy = h / 2;
        auto *gpu = N98Media::Renderer();
        std::fprintf(stderr, "MARK desktop=%dx%d gpu=%s\n", w, h, gpu ? gpu->Name() : "none");
    }
    if (now >= heartbeat) {
        int w = 0, h = 0;
        User::PixelsSize(w, h);
        int dw = 0, dh = 0, depth = 0;
        User::ScreenMode(dw, dh, depth);
        std::fprintf(stderr, "MARK t=%.2f surface=%dx%d mode=%dx%dx%d frame=%u passes=%llu\n", now, w, h,
                     dw, dh, depth, User::FrameSerial(), N98Media::Display()->RenderPasses());
        if (renderWindow) N98Media::Display()->LogStatistics();
        if (!renderWindow) snapshot(false);
        heartbeat = now + (renderWindow ? 15 : 8);
    }
    next = now + 0.25;
    if (auto h = User::FindWindow("#32770", "3DMark Error"); h && User::IsVisible(h)) {
        snapshot(true);
        std::fprintf(stderr, "MARK error t=%.2f\n", now);
        step = nullptr;
        return;
    }
    switch (step->action) {
    case Step::Wait: {
        const auto h = User::FindWindow("#32770", step->title);
        if (!h || !User::IsVisible(h)) return;
        snapshot(false);
        break;
    }
    case Step::Click: case Step::Center: {
        int x = step->x, y = step->y;
        if (step->action == Step::Center) { x += cx; y += cy; }
        neo98_pointer(x, y, 1);
        neo98_pointer(x, y, 0);
        std::fprintf(stderr, "MARK click=%d,%d t=%.2f\n", x, y, now);
        break;
    }
    case Step::Key: neo98_key(step->x, 0); break;
    case Step::Dump: snapshot(true); break;
    case Step::Run: {
        const auto display = User::FindWindow(nullptr, "3DMark - Display Window");
        if (display && User::IsVisible(display) && !renderWindow) {
            Gdi::RECT r{};
            User::GetWindowRect(display, &r);
            if (r.right > r.left && r.bottom > r.top) {
                snapshot(false);
                std::fprintf(stderr, "MARK render=%dx%d t=%.2f\n", r.right - r.left, r.bottom - r.top, now);
                renderWindow = true;
            }
        }
        const auto score = User::FindWindow("#32770", "3DMark2000 Overall Score");
        if (score && User::IsVisible(score)) {
            static double settle = now + 2;
            if (now < settle) return;
            snapshot(true);
            N98Media::Display()->LogStatistics();
            std::fprintf(stderr, "MARK done t=%.2f passes=%llu\n", now, N98Media::Display()->RenderPasses());
            step = nullptr;
        }
        return;
    }
    }
    next = now + step->delay;
    ++step;
}
#endif
