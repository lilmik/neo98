// SPDX-License-Identifier: GPL-2.0-or-later
// Link only with Session.cpp. The fake runtime asserts guest-thread affinity.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../Session.h"
#include "../Runtime.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <future>
#include <string>
#include <thread>
#include <vector>

namespace {
struct Backend {
    double time = 100;
    int start = 1, pump = 1, restart = 0, volume = 50;
    bool ready = false, textReady = true, muted = false;
    unsigned paced = 0, serial = 0, idle = 0, maximum = 0;
    int volumeChecks = 0, textChecks = 0;
    std::string error = "expected failure";
    std::vector<std::string> calls;
    std::promise<void> flushed, sleeping;

    void onWorker() const { assert(std::this_thread::get_id() == owner); }
    void record(const std::string &name) { onWorker(); calls.push_back(name); }
    void expect(std::vector<std::string> expected) {
        assert(calls == expected);
        calls.clear();
    }
    const static std::thread::id owner;
} backend;
const std::thread::id Backend::owner = std::this_thread::get_id();

double now() { backend.onWorker(); return backend.time; }
void observed() { backend.record("observer"); }
std::string number(int64_t value) { return std::to_string(value); }
} // namespace

int neo98_start(const char *, const char *, int, int) { backend.onWorker(); return backend.start; }
int neo98_pump() { backend.record("pump"); return backend.pump; }
int neo98_finish() { backend.record("finish"); backend.error.clear(); return backend.restart; }
const char *neo98_error() { backend.onWorker(); return backend.error.c_str(); }
void neo98_resize_desktop(int w, int h) { backend.record("size " + number(w) + "x" + number(h)); }
int neo98_shell_ready() { backend.onWorker(); return backend.ready; }
int neo98_half_width() { backend.onWorker(); return 1; }
unsigned neo98_idle_wait_us(unsigned maximum) {
    backend.onWorker();
    backend.maximum = maximum;
    if (backend.idle) backend.sleeping.set_value();
    return backend.idle;
}
unsigned neo98_frame_serial() { backend.onWorker(); return backend.serial; }
unsigned neo98_paced_serial() { backend.onWorker(); return backend.paced; }
void neo98_pointer(int x, int y, unsigned b) { backend.record("ptr " + number(x) + " " + number(y) + " " + number(b)); }
void neo98_trackpad(int x, int y, unsigned b) { backend.record("pad " + number(x) + " " + number(y) + " " + number(b)); }
void neo98_scroll(int x, int y) { backend.record("wheel " + number(x) + " " + number(y)); }
void neo98_hardware_key(unsigned x, int d) { backend.record("hid " + number(x) + " " + number(d)); }
void neo98_arrow(unsigned x, int d) { backend.record("arrow " + number(x) + " " + number(d)); }
void neo98_release_input() { backend.record("release"); }
int neo98_text_ready() { backend.onWorker(); ++backend.textChecks; return backend.textReady; }
int neo98_master_volume() { backend.onWorker(); ++backend.volumeChecks; return backend.volume; }
int neo98_master_muted() { backend.onWorker(); return backend.muted; }
void neo98_key(unsigned x, unsigned m) { backend.record("key " + number(x) + " " + number(m)); }
void neo98_game_key(unsigned x) { backend.record("game " + number(x)); }
void neo98_text(const char *s) { backend.record(s); }
void neo98_open(const char *s) { backend.record(s); }
void neo98_pause(int b) { backend.record(b ? "pause" : "resume"); }
void neo98_flush() { backend.record("flush"); backend.flushed.set_value(); }

namespace {
struct Boot {
    N98Session *session = n98_session_create(now);
    explicit Boot(bool success = true) {
        backend = Backend{};
        backend.start = success;
        assert(n98_session_start(session, "C", "shell", 820, 615) == success);
    }
    ~Boot() { n98_session_destroy(session); }
    N98SessionStep step() { return n98_session_step(session, nullptr); }
    void send(int kind, int x, int y = 0, unsigned flags = 0) {
        n98_session_send(session, kind, x, y, flags, nullptr);
    }
};

void input() {
    Boot b;
    for (int i = 1; i <= 4; ++i) b.send(N98SessionPointer, i, i, 2);
    b.send(N98SessionPointer, 5, 5);
    b.send(N98SessionTrackpad, 5, -5, 1);
    b.send(N98SessionTrackpad, 9, -10, 1);
    b.send(N98SessionTrackpad, 1, 5, 1);
    b.send(N98SessionScroll, 120, -240);
    b.send(N98SessionTrackpad, 0);
    b.send(N98SessionTrackpad, INT32_MIN, INT32_MAX);
    b.send(N98SessionTrackpad, -1, 1);
    b.send(N98SessionHardware, 4, 0, 1);
    b.send(N98SessionHardware, 5, 0, 1);
    b.send(N98SessionHardware, 4);
    b.send(N98SessionHardware, 5);
    b.step();
    backend.expect({"ptr 1 1 2", "ptr 4 4 2", "ptr 5 5 0", "pad 5 -5 1", "pad 10 -5 1",
                    "wheel 120 -240", "pad 0 0 0", "pad -2147483648 2147483647 0",
                    "hid 4 1", "hid 5 1", "pump"});
    b.step();
    backend.expect({"hid 4 0", "hid 5 0", "pump"});

    b.send(N98SessionArrow, 39, 0, 1);
    b.send(N98SessionArrow, 38, 0, 1);
    b.send(N98SessionHardware, 39, 0, 1);
    b.send(N98SessionArrow, 39);
    b.send(N98SessionArrow, 38);
    b.send(N98SessionHardware, 39);
    b.step();
    backend.expect({"arrow 39 1", "arrow 38 1", "hid 39 1", "pump"});
    b.step();
    backend.expect({"arrow 39 0", "arrow 38 0", "hid 39 0", "pump"});
    b.send(N98SessionArrow, 38, 0, 1);
    b.send(N98SessionArrow, 38);
    b.step();
    n98_session_release(b.session);
    b.step();
    backend.expect({"arrow 38 1", "pump", "release", "pump"});

    // The second edge is still in the worker batch at the focus change.
    b.send(N98SessionHardware, 4, 0, 1);
    b.send(N98SessionHardware, 4);
    b.send(N98SessionKey, 13);
    b.step();
    b.send(N98SessionPointer, 66);
    b.send(N98SessionScroll, 120);
    n98_session_release(b.session);
    b.send(N98SessionPointer, 12);
    b.step();
    b.step();
    backend.expect({"hid 4 1", "pump", "release", "key 13 0", "pump", "ptr 12 0 0", "pump"});
}

void text() {
    Boot b;
    std::string command = "123456789012345中123456789012345😀结尾";
    n98_session_send(b.session, N98SessionText, 0, 0, 0, command.c_str());
    command.clear();
    n98_session_send(b.session, N98SessionLaunch, 0, 0, 0, "app.exe");
    b.step();
    backend.expect({"123456789012345中", "123456789012345😀", "结尾", "app.exe", "pump"});
    assert(backend.textChecks == 3);

    backend.textReady = false;
    b.send(N98SessionKey, 27, 0, N98TouchDown);
    b.send(N98SessionKey, 27, 0, N98TouchUp);
    b.send(N98SessionKey, 115, 0, 4);
    b.step();
    b.step();
    backend.expect({"key 27 256", "pump", "key 27 512", "key 115 4", "pump"});
    for (int key : {17, 13}) b.send(N98SessionKey, key, 0, N98TouchDown);
    for (int key : {13, 17}) b.send(N98SessionKey, key, 0, N98TouchUp);
    b.step(); b.step();
    backend.expect({"key 17 256", "key 13 256", "pump", "key 13 512", "key 17 512", "pump"});
    b.send(N98SessionKey, 46, 0, 6);
    b.send(N98SessionKey, 9, 0, 4);
    b.send(N98SessionKey, 9, 0, 5);
    b.send(N98SessionKey, 27, 0, 2);
    b.send(N98SessionKey, 0x5b);
    b.send(N98SessionKey, 0x5c);
    b.send(N98SessionKey, 0xad);
    b.send(N98SessionGameKey, 38);
    b.send(N98SessionKey, 65, 0, 1);
    b.send(N98SessionPointer, 15);
    b.step();
    backend.expect({"key 46 6", "key 9 4", "key 9 5", "key 27 2", "key 91 0", "key 92 0",
                    "key 173 0", "game 38", "pump"});
    assert(backend.textChecks == 4);
    backend.time += 0.49;
    b.step();
    backend.time += 0.02;
    b.step();
    backend.expect({"pump", "key 65 1", "ptr 15 0 0", "pump"});
    backend.textReady = true;
    const uint8_t paste[] = "123456789012345\0下一段";
    n98_session_text(b.session, paste, sizeof(paste) - 1);
    b.step();
    backend.expect({"123456789012345", "下一段", "pump"});
}

void suspendAndWake() {
    using namespace std::chrono_literals;
    Boot b;
    auto flushed = backend.flushed.get_future();
    b.send(N98SessionPointer, 87);
    n98_session_pause(b.session, 1);
    b.send(N98SessionKey, 13);
    b.send(N98SessionResize, 820, 615);
    b.send(N98SessionResize, 1180, 820);
    std::thread resume([&] {
        assert(flushed.wait_for(3s) == std::future_status::ready);
        b.send(N98SessionTrackpad, 33);
        n98_session_pause(b.session, 0);
    });
    b.step();
    resume.join();
    backend.expect({"release", "size 1180x820", "pause", "flush", "resume", "pump"});

    auto sleeping = backend.sleeping.get_future();
    backend.idle = 3000000;
    std::thread input([&] {
        assert(sleeping.wait_for(3s) == std::future_status::ready);
        b.send(N98SessionPointer, 20);
    });
    auto start = std::chrono::steady_clock::now();
    n98_session_idle(b.session);
    assert(std::chrono::steady_clock::now() - start < 2s);
    input.join();
    b.step();
    backend.expect({"ptr 20 0 0", "pump"});
}

void quietDesktop() {
    Boot b;
    backend.ready = true;
    assert(b.step().present);
    n98_session_frame_done(b.session, 0);
    auto limit = [&] {
        n98_session_idle(b.session);
        return backend.maximum;
    };
    assert(limit() == 6000);
    backend.time += 0.3;
    assert(!b.step().present && limit() == 24000);
    b.send(N98SessionPointer, 17);
    assert(!b.step().present && limit() == 6000);
    backend.time += 0.3;
    assert(!b.step().present && limit() == 24000);
    ++backend.serial;
    assert(b.step().present && limit() == 6000);
    n98_session_frame_done(b.session, 0);
}

void framePacing() {
    Boot b;
    const auto first = b.step();
    assert(first.present && first.half_width);
    ++backend.paced;
    assert(!b.step().present); // still in flight
    std::thread complete([&] { n98_session_frame_done(b.session, 0); });
    complete.join();
    assert(b.step().present); // a paced flip bypasses the 60 Hz GDI limit
    n98_session_frame_done(b.session, 0);
    ++backend.serial;
    backend.time += 0.018;
    assert(!b.step().present); // flip grace period
    b.send(N98SessionPointer, 5);
    assert(b.step().present); // input bypasses grace
    n98_session_frame_done(b.session, 1);
    backend.time += 0.025;
    assert(b.step().present); // retry with unchanged serial
    n98_session_frame_done(b.session, 0);
    backend.time += 0.1;
    assert(!b.step().present);
    ++backend.serial;
    assert(b.step().present); // the stopped flip chain falls back to GDI
    n98_session_frame_done(b.session, 0);
    ++backend.serial;
    assert(!b.step().present);
}

void synchronousPresentPacing() {
    using namespace std::chrono_literals;
    Boot b;
    auto complete = [&](double elapsed) {
        backend.time += elapsed;
        n98_session_frame_done(b.session, 0);
        n98_session_sync_presented(b.session, elapsed);
    };

    assert(b.step().present);
    complete(0.045);
    ++backend.serial;
    assert(!b.step().present); // Slow synchronous present yields to the guest.
    backend.time += 0.010;
    ++backend.serial;
    assert(!b.step().present);
    backend.time += 0.008;
    assert(b.step().present); // Latest pending GDI update is delivered.

    complete(0.004);
    ++backend.serial;
    backend.time += 0.011;
    assert(!b.step().present);
    backend.time += 0.003;
    assert(b.step().present); // Fast present keeps the original 60 Hz timing.

    complete(0.020);
    ++backend.serial;
    assert(!b.step().present);
    backend.time += 0.004;
    assert(b.step().present); // Small overruns yield only the excess duration.

    complete(0.060);
    ++backend.serial;
    b.send(N98SessionPointer, 5);
    assert(b.step().present); // Input bypasses the slow-present window.

    complete(0.050);
    ++backend.paced;
    assert(b.step().present); // A new flip also bypasses the window.

    backend.time += 0.100;
    ++backend.serial;
    n98_session_sync_presented(b.session, 0.050); // No completed frame yet.
    assert(!b.step().present);
    n98_session_frame_done(b.session, 0);
    assert(b.step().present); // That stale feedback did not delay the next frame.

    backend.time += 0.020;
    n98_session_frame_done(b.session, 1);
    n98_session_sync_presented(b.session, 0.050); // Failed frame has no feedback.
    assert(b.step().present); // Retry can deliver the pending update.
    complete(0.004);
    backend.time += 0.020;
    ++backend.serial;
    n98_session_sync_presented(b.session, 0.050); // Duplicate old feedback.
    assert(b.step().present);

    complete(0.050);
    ++backend.serial;
    b.send(N98SessionResize, 1180, 820);
    assert(b.step().present); // Desktop changes can present immediately.

    complete(0.050);
    ++backend.serial;
    auto flushed = backend.flushed.get_future();
    n98_session_pause(b.session, 1);
    std::thread resume([&] {
        assert(flushed.wait_for(3s) == std::future_status::ready);
        n98_session_pause(b.session, 0);
    });
    assert(b.step().present); // Suspension does not leave a stale window.
    resume.join();
    n98_session_frame_done(b.session, 0);
}

void shellAndVolume() {
    Boot b;
    auto step = b.step();
    assert(!step.shell && step.volume == -1 && backend.volumeChecks == 0);
    backend.ready = true;
    step = b.step();
    assert(step.shell && step.volume == 50 && !step.muted);
    backend.volume = 60;
    backend.muted = true;
    assert(b.step().volume == -1);
    b.send(N98SessionKey, 0xaf);
    step = b.step();
    assert(!step.shell && step.volume == 60 && step.muted);
    backend.time += 0.25;
    assert(b.step().volume == -1 && backend.volumeChecks == 3);
    backend.time = 115;
    b.step();
    backend.expect({"pump", "pump", "pump", "key 175 0", "pump", "pump", "pump", "flush"});
}

void lifecycle() {
    {
        Boot b;
        assert(b.step().present);
        n98_session_frame_done(b.session, 0);
        n98_session_stop(b.session);
        n98_session_stop(b.session);
        assert(b.step().status == N98SessionStopped);
        backend.expect({"pump", "finish"});
    }
    Boot failed(false);
    assert(std::string(n98_session_error(failed.session)) == "expected failure");
    backend.expect({"finish"});
    for (int result : {N98SessionFailed, N98SessionStopped, N98SessionReboot}) {
        Boot b;
        backend.pump = result == N98SessionFailed ? -1 : 0;
        backend.restart = result != N98SessionStopped;
        assert(n98_session_step(b.session, observed).status == result);
        assert(b.step().status == result);
        if (result == N98SessionFailed)
            assert(std::string(n98_session_error(b.session)) == "expected failure");
        backend.expect({"pump", "observer", "finish"});
    }
}
} // namespace

int main() {
    input();
    text();
    suspendAndWake();
    quietDesktop();
    framePacing();
    synchronousPresentPacing();
    shellAndVolume();
    lifecycle();
    puts("Session queue, pause/wake, frame pacing, volume and boot lifecycle passed");
}
