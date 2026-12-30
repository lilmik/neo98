// SPDX-License-Identifier: GPL-2.0-or-later
#include "Mobile.h"
#include "../../mobile/core/DrivePaths.h"
#include "../../mobile/runtime/Outputs.h"
#include "win_image.h"
// Access the same host entry points as tools/neo98_host.cpp.
#define private public
#include "x86_app.h"
#undef private
#include "x86_state_fields.h"
#include "profile_files.h"
#include "win98_wininit.h"
#include "host_chinese_input.h"
#include "host_registry.h"
#include "host_windows_data.h"
#include "host_chinese_font.h"
#include "host_dos_vm.h"
#include "host_net.h"
#include "sound.h"
#include "sound_synth.h"
#include "registry_file.h"
#include "HardwareKeyboard.h"
#include "../../mobile/core/HeldArrows.h"
#include "../../mobile/core/DosTouchKeys.h"
#include "VolumeKeys.h"
#include "user_settings.h"
#include <atomic>
#include <chrono>
#include <ctime>
#include <memory>
#ifdef NEO98_DEVICE_TESTING
#include "MobileProfile.h"
#include <mutex>
namespace {
N98TrialStats trial{}, published{};
std::mutex trialMutex;
MobileProfile::Time::time_point lastStage, nextSample;
void stage(uint64_t &elapsed) {
    const auto now = MobileProfile::Time::now();
    elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - lastStage).count();
    lastStage = now;
}
// Called only on the guest thread. Keep the counters themselves off the
// main thread and publish at most 20 snapshots per second.
void sampleTrial() {
    using namespace MobileProfile;
    ++trial.pumps;
    const auto now = Time::now();
    if (now < nextSample) return;
    nextSample = now + std::chrono::milliseconds(50);
    trial.replay = replay.micros();
    trial.audio = n98_audio_callbacks();
    trial.shared = shared;
    trial.resident = resident;
    trial.unchanged = unchanged;
    trial.copies = copies;
    trial.engine = engine.micros();
    trial.display = display.micros();
    trial.display_wait = displayWait.micros();
    timespec consumed{};
    if (!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &consumed))
        trial.worker_cpu = uint64_t(consumed.tv_sec) * 1000000 + consumed.tv_nsec / 1000;
    std::lock_guard<std::mutex> lock(trialMutex);
    published = trial;
}
}
N98TrialStats neo98_trial_stats() {
    std::lock_guard<std::mutex> lock(trialMutex);
    return published;
}
void neo98_profile_begin(const char *path) {
    if (MobileProfile::log) return;
    if (auto *file = std::fopen(path, "wx")) {
        MobileProfile::log = file;
        MobileProfile::started = MobileProfile::Time::now();
        std::fputs("seconds,presents,copies,engine_us,draw_us,copy_us,wait_us,draws,submitted,tnl,tnl_primitives,screen,"
                   "textures,dxt,completed,timed,gpu_us,errors,resident,shared,unchanged,display_us,"
                   "bind_requests,bind_changes,vertex_offsets,uniform_requested,uniform_written,texture_misses,"
                   "source_checks,source_matches,color_downloads,depth_downloads,display_wait_us,depth_wait_us\n", file);
    }
}
#endif

// Live drive and registry persistence work independently of the macOS
// debugger's optional whole-process save states.
namespace MachineState {
void Region(const char *, void *, unsigned long long) {}
}

namespace {
using App = X86::Application;
std::unique_ptr<App> guestSession;
std::vector<unsigned char> exe, font;
std::string error, program;
constexpr char explorer[] = "C:\\WINDOWS\\EXPLORER.EXE";
// The iOS process stays alive across a guest reboot. Keep the requested
// PIF and its exact command line for one boot, as the desktop host does
// across exec. Nothing is persisted to the mounted volume.
struct DosBoot {
    std::string path, command;
} nextDosBoot;
bool dosExited, placePointer;
unsigned hostButtons;
bool ended, mounted, initialized;
std::string mountedDrive, mountedData;
int pendingWidth, pendingHeight;
bool awaitingRepaint;
std::chrono::steady_clock::time_point repaintDeadline;
bool tracing;
void logLine(const char *line) {
    if (tracing && std::strncmp(line, "APP ", 4))
        std::fprintf(stderr, "%s\n", line);
}
bool dosWindow() {
    char name[64] = {};
    User::GetClassName(User::GetForegroundWindow(), name, sizeof name);
    return Win98Ansi::Same(name, "tty") || Win98Ansi::Same(name, "ttyGrab");
}
// The DOS window consumes PC set-1 scan codes. Use the same HID table and
// modifier events as the desktop host, including the releases after each tap.
UsbKeys::Key physicalKey(unsigned vk) {
    if (vk == 0x5b || vk == 0x5c) return {vk, vk, true};
    for (unsigned usage = 1; usage < 128; ++usage) {
        const auto key = UsbKeys::Map(usage, 0x0409, true);
        if (key.vk == vk) return key;
    }
    return {};
}
// Polling games must see the down state between pumps. Text input and
// shortcuts still use immediate taps, including at the DOS prompt.
using GameClock = std::chrono::steady_clock;
HardwareKeyboard hardware;
DosTouchKeys dosTouches;
void sendDosTouch(unsigned vk, bool down) {
    if (hardware.pressed(vk)) return;
    const auto key = physicalKey(vk);
    const unsigned scan = vk == 0xa0 ? 0x2a : vk == 0xa2 ? 0x1d : vk == 0xa4 ? 0x38 : key.scan;
    guestSession->RawKey(vk, down && vk == 13 ? '\r' : 0, down, scan, key.extended);
}
HeldArrows arrows;
VolumeKeys volumeKeys;
std::atomic<unsigned> compatibility{7};
int currentBank = -1;
void configureAudio(bool dls) {
    if (currentBank == int(dls)) return;
    currentBank = int(dls);
    // Do this on the guest worker, before any audio callbacks can start.
    HostWindowsData::Bytes bank;
    if (dls && HostRegistry::ReadMountedFile("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\GM.DLS", bank) &&
        !bank.empty()) {
        logLine(Sound::LoadMidiBank(std::move(bank)) ? "MIDI: GM.DLS loaded" :
                                                       "MIDI: unsupported GM.DLS, using built-in synth");
    } else {
        Sound::LoadMidiBank({});
    }
}
unsigned gameKey;
GameClock::time_point releaseAt;
void releaseGameKey() {
    const auto mapped = physicalKey(gameKey);
    guestSession->RawKey(gameKey, 0, false, mapped.scan, mapped.extended);
    gameKey = 0;
}
void tapKey(unsigned vk, unsigned character, unsigned modifiers) {
    // A virtual tap must not send key-up for a still-held physical key.
    if (hardware.pressed(vk) || arrows.active(vk)) return;
    if (hardware.pressed(0xa0) || hardware.pressed(0xa1)) modifiers &= ~1u;
    if (hardware.pressed(0xa2) || hardware.pressed(0xa3)) modifiers &= ~2u;
    if (hardware.pressed(0xa4) || hardware.pressed(0xa5)) modifiers &= ~4u;
    const auto mapped = physicalKey(vk);
    if (modifiers & 1) guestSession->RawKey(0xa0, 0, true, 0x2a);
    if (modifiers & 2) guestSession->RawKey(0xa2, 0, true, 0x1d);
    if (modifiers & 4) guestSession->RawKey(0xa4, 0, true, 0x38);
    if (modifiers & 8) guestSession->RawKey(0x5b, 0, true, 0x5b, true);
    guestSession->RawKey(vk, character, true, mapped.scan, mapped.extended);
    guestSession->RawKey(vk, 0, false, mapped.scan, mapped.extended);
    if (modifiers & 8) guestSession->RawKey(0x5b, 0, false, 0x5b, true);
    if (modifiers & 4) guestSession->RawKey(0xa4, 0, false, 0x38);
    if (modifiers & 2) guestSession->RawKey(0xa2, 0, false, 0x1d);
    if (modifiers & 1) guestSession->RawKey(0xa0, 0, false, 0x2a);
}
int fail(const char *message) {
    error = message;
    return 0;
}
void startClock() {
    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    tm t{};
    localtime_r(&now.tv_sec, &t);
    const unsigned short fields[] = {
        (unsigned short)(t.tm_year+1900), (unsigned short)(t.tm_mon+1),
        (unsigned short)t.tm_wday, (unsigned short)t.tm_mday, (unsigned short)t.tm_hour,
        (unsigned short)t.tm_min, (unsigned short)std::min(59, t.tm_sec), (unsigned short)(now.tv_nsec/1000000)};
    App::StartGuestClock(fields);
}
}

static int mountDrive(const char *drive) {
#ifdef NEO98_DEVICE_TESTING
    lastStage = MobileProfile::Time::now();
#endif
    if (!drive || !*drive || !HostWindowsData::PrimeAnsi(drive))
        return fail("Cannot load the Windows character set.");
    // Match SystemTreeHost::Mount before Files::System() creates its store.
    Files::Configure(24576, 192u * 1024 * 1024);
    HostVolume::Options options{};
    options.drive_c = drive;
    mountedData = N98Drives::Data(drive);
    if (!mountedData.empty()) options.extra[options.count++] = {'D', mountedData.c_str()};
    if (!HostVolume::Mount(options)) return fail("Cannot mount Windows drives.");
#ifdef NEO98_DEVICE_TESTING
    stage(trial.mount);
#endif
    mounted = true;
    mountedDrive = drive;
    {
        Files::Session files(Files::System());
        auto read = [&](const char *name, HostWindowsData::Bytes &out) {
            return HostRegistry::ReadGuestFile(files, name, out);
        };
        if (!HostWindowsData::Load(read, error) ||
            !HostChineseFont::Load(read, error, HostRegistry::ReadMountedFile)) return 0;
    }
#ifdef NEO98_DEVICE_TESTING
    stage(trial.fonts);
#endif
    if (!RegistryFile::Attach(0, nullptr, drive) || !HostRegistry::Start())
        return fail("Cannot read the registry hives or journal.");
#ifdef NEO98_DEVICE_TESTING
    stage(trial.registry);
#endif
    HostRegistry::FinishImportedSetup(Registry::System(), drive);
    // WSOCK2.VXD needs its host before the first Win98 logon. Keep the
    // provider alive across reboots and through the session's exit handler.
    static HostNet::PosixSockets sockets;
    NetHost::Install(&sockets);
    initialized = true;
    // Static destructors run in reverse registration order. These stores
    // must still be live when an active session releases its USER handles.
    (void)App::SharedIcons();
    (void)App::SharedImageLists();
    std::atexit([] { n98_audio_uninstall(); neo98_flush(); guestSession.reset(); HostDosVm::Uninstall(); });
    return 1;
}

#ifdef NEO98_ANDROID_TRIAL
static std::string trialCommand;
void neo98_trial_command(const char *command) { trialCommand = command; }
unsigned neo98_trial_flips() { return guestSession ? guestSession->HalPresents() : 0; }
#endif

void n98_set_compatibility(uint32_t flags) { compatibility.store(flags & 7u); }
int neo98_start(const char *drive, const char *path, int width, int height) {
    if (guestSession) return fail("Windows 已在运行。");
    error.clear();
#if TARGET_OS_SIMULATOR
    tracing = std::getenv("NEO98_MOBILE_TRACE") != nullptr;
#endif
    // A process has one mounted machine and registry. Its Win32 processes,
    // DOS machines, audio and input are recreated at every boot.
    if (mounted && (!initialized || !drive || mountedDrive != drive))
        return fail("切换系统前请重新打开 Neo98。");
    if (!mounted && !mountDrive(drive)) return 0;
    const unsigned options = compatibility.load();
    App::SetFullscreenClose((options & 4) != 0);
    configureAudio((options & 2) != 0);
    ended = false;
    dosExited = false;
    program = path && *path ? path : explorer;
    const bool bootDos = program == explorer && !nextDosBoot.path.empty();
    std::string command;
    if (bootDos) {
        program = std::move(nextDosBoot.path);
        command = std::move(nextDosBoot.command);
    }
    nextDosBoot = {};
    App::SetDosModeBoot(bootDos);
    placePointer = program == explorer;
    pendingWidth = pendingHeight = 0;
    awaitingRepaint = false;
    HostDosVm::Drive dosDrives[2] = {HostDosVm::WindowsDrive(mountedDrive.c_str())};
    if (auto *layer = HostVolume::Layer('C'); layer && Volume::Mounted('C') == layer)
        dosDrives[0] = {'C', layer->BelowRoot().c_str(), false, layer->Root().c_str(), layer->Foreign()};
    if (!mountedData.empty())
        dosDrives[1] = {'D', mountedData.c_str(), false, nullptr, Volume::Mounted('D')};
    HostDosVm::Install(logLine, dosDrives, mountedData.empty() ? 1 : 2);
    if (!bootDos) {
        Win98Wininit::Run(Files::System(), logLine);
        HostRegistry::SyncDirectXVersion();
        ProfileFiles::System().SyncHardware();
    }
    {
        Files::Session files(Files::System());
        if (!HostRegistry::ReadGuestFile(files, program.c_str(), exe) || exe.empty())
            return fail("Cannot read the Windows program.");
    }
    if (!HostSystemFont::Load("C:\\WINDOWS\\FONTS\\VGAFIX.FON", font))
        return fail("Cannot load VGAFIX.FON.");
#ifdef NEO98_DEVICE_TESTING
    stage(trial.setup);
#endif
    auto outputs = N98Media::PlatformOutputs();
    N98Media::StartVideo(outputs.display);
    // As in the desktop host, deliver CPU feature-probe exceptions to
    // Win98 SEH before offering an interactive unhandled-fault dialog.
    App::SetFaultBox(true);
    App::SetHostDisplay(width, height, false);
    User::SetHostFrameFollowsMode(true);
    App::SetRefreshRate(60);
    App::SetSessionEndHook(nullptr, [](void *, App &, unsigned, unsigned) { ended = true; });
    App::SetCrashHook(nullptr, [](void *, App &, const char *reason) { logLine(reason); });
    User::ShowPointer(true);
    startClock();
    n98_audio_install(outputs.audio);
    volumeKeys = {};
    dosTouches = {};
#ifdef NEO98_DEVICE_TESTING
    stage(trial.video);
#endif
    guestSession = std::make_unique<App>(tracing ? logLine : nullptr);
#if TARGET_OS_SIMULATOR
    if (tracing) {
        guestSession->trace_calls = true;
        guestSession->trace_from = ~0u; // Surface creation, without tracing every Win32 call.
    }
#endif
    guestSession->ConfigureKeyboardLayout("US");
    const auto slash = program.find_last_of('\\');
    const auto directory = slash == std::string::npos ? "C:\\WINDOWS" : program.substr(0, slash);
    guestSession->files.SetDirectory(directory.c_str());
    // Match Explorer's exefile open verb. MFC interprets an unquoted
    // remainder of a program path as a document to open at startup.
    if (!bootDos && program.find(' ') != std::string::npos) command = "\"" + program + "\"";
#ifdef NEO98_ANDROID_TRIAL
    if (!bootDos && !trialCommand.empty()) command = trialCommand;
#endif
#ifdef NEO98_DEVICE_TESTING
    // Fixed workload shared with the host interpreter profiling harness.
    if (MobileProfile::log && program == "C:\\N98TEST\\DEMO3D.EXE") {
        command = "DEMO3D.EXE 1024x768 32 detail=2";
        if (std::getenv("NEO98_UNCAPPED")) command += " novsync";
    }
#endif
    if (!guestSession->Start(exe.data(), unsigned(exe.size()), font.data(), unsigned(font.size()),
                        program.c_str(), command.empty() ? nullptr : command.c_str()))
        return fail(guestSession->Error());
    if (program == explorer) guestSession->LogonAtStart();
#ifdef NEO98_DEVICE_TESTING
    stage(trial.start);
#endif

    return 1;
}

int neo98_finish() {
    unsigned flags = 0, code = 0;
    const bool committed = guestSession && App::SessionCommitted(flags, code);
    if (committed && code == App::SessionExitToDos && *App::DosModeProgram())
        nextDosBoot = {App::DosModeProgram(), App::DosModeCommand()};
    const bool restart = (guestSession && dosExited) || !nextDosBoot.path.empty() ||
        (committed && ((flags & 2) || (!(flags & 9) && program == explorer)));
    if (guestSession) {
        // Pump has unwound. End background tasks (including autostart DOS
        // processes) before their parent. The last task tears down USER/GDI.
        neo98_release_input();
        n98_audio_uninstall();
        N98Media::DetachVideo();
        App::TerminateChildren(0);
        guestSession->CloseSessionHandles();
        guestSession.reset();
        N98Media::StopVideo();
    }
    HostDosVm::Uninstall();
    if (initialized) neo98_flush();
    App::ResetHostSession();
    exe.clear();
    font.clear();
    return restart ? 1 : 0;
}

void neo98_resize_desktop(int width, int height) {
    if (!guestSession || width < 640 || height < 480 || width > 4096 || height > 4096) return;
    pendingWidth = width;
    pendingHeight = height;
}

int neo98_frame_ready() {
    if (!awaitingRepaint) return 1;
    // Resizing allocates a new screen immediately. Explorer repaints the
    // background, icons and taskbar asynchronously on several guest threads.
    // Leave the previous IOSurface visible until those paints have run.
    // Never hold up an exclusive flip or a window that ignores WM_PAINT.
    if (!User::ExclusiveMode() && !User::ScreenModeActive() &&
        std::chrono::steady_clock::now() < repaintDeadline &&
        (App::HostDisplayPending() || User::PresentationBusy() || User::PaintInProgress() ||
         User::Dirty() || User::PendingPaintWindows(nullptr))) return 0;
    awaitingRepaint = false;
    return 1;
}

static void sendTouchArrow(unsigned vk, bool down) {
    if (hardware.pressed(vk)) return;
    const auto key = physicalKey(vk);
    guestSession->RawKey(vk, 0, down, key.scan, key.extended);
}
int neo98_pump() {
    if (!guestSession || ended) return 0;
    // Keep an application's exclusive display mode until it yields the
    // desktop. Changes enter the same WM_DISPLAYCHANGE path as on macOS.
    if (pendingWidth && !User::ExclusiveMode() && !User::ScreenModeActive() &&
        !User::ScreenLockActive() && !User::PresentationBusy()) {
        int w, h, depth;
        User::DesktopMode(w, h, depth);
        if (w != pendingWidth || h != pendingHeight) {
            awaitingRepaint = true;
            repaintDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(750);
            App::SetHostDisplay(pendingWidth, pendingHeight, true);
            // An idle Explorer may already be sleeping inside GetMessage.
            // WM_NULL gets it to the next USER call without simulating input.
            if (const auto shell = User::FindWindow("Shell_TrayWnd", nullptr))
                User::PostMessage(shell, 0, 0, 0);
        }
        pendingWidth = pendingHeight = 0;
    }
    if (gameKey && GameClock::now() >= releaseAt) releaseGameKey();
    if (arrows.waiting()) arrows.poll(GameClock::now(), sendTouchArrow);
    Sound::Shared().Beat();
    const auto state = guestSession->Pump(8, true);
    // Touch screens have no initial hover event. Give Explorer one plain
    // motion after the shell has a target for WM_SETCURSOR. Never override
    // an earlier touch, a program's cursor placement or an exclusive app.
    if (placePointer && !ended && state != App::Failed && state != App::Exited &&
        User::FindWindow("Shell_TrayWnd", nullptr) && User::FindWindow("Progman", nullptr)) {
        placePointer = false;
        Gdi::POINT position{};
        User::CursorPosition(&position);
        if (!position.x && !position.y && !User::PhysicalMouseButtons() &&
            !User::ExclusiveMode() && !User::ScreenModeActive()) {
            int w, h, depth;
            User::DesktopMode(w, h, depth);
            guestSession->MouseButtons(w / 2, h / 2, 0);
        }
    }
#ifdef NEO98_DEVICE_TESTING
    if (MobileProfile::log) {
        sampleTrial();
        MobileProfile::sample(guestSession->HalPresents());
    }
#endif
    N98Media::FlushVideoIfDue(*guestSession);
    if (state == App::Failed) {
        error = guestSession->Error();
        return -1;
    }
    unsigned flags = 0, code = 0;
    if (ended || (state == App::Exited && App::SessionCommitted(flags, code))) return 0;
    if (state == App::Exited && !App::LiveChildren() && App::DosModeBoot()) {
        dosExited = true;
        return 0;
    }
    if (state == App::Exited && !App::LiveChildren() && guestSession->ExitCode())
    {
        char reason[72] = {};
        std::snprintf(reason, sizeof reason, "程序已退出，错误代码 0x%08X", guestSession->ExitCode());
        error = reason;
        return -1;
    }
    return (state == App::Exited && !App::LiveChildren()) || ended ? 0 : 1;
}
const char *neo98_error() { return error.c_str(); }
int neo98_shell_ready() {
    if (program == explorer) return User::FindWindow("Shell_TrayWnd", nullptr) != 0;
    return User::GetForegroundWindow() != 0;
}
int neo98_half_width() {
    // Suggest ASCII punctuation in COMMAND.COM, a worksheet or a common
    // file picker. Ordinary document editors keep the user's punctuation.
    const auto h = User::GetForegroundWindow();
    char klass[64] = {};
    User::GetClassName(h, klass, sizeof klass);
    if (Win98Ansi::Same(klass, "tty") || Win98Ansi::Same(klass, "ttyGrab") ||
        Win98Ansi::Same(klass, "XLMAIN")) return 1;
    return Win98Ansi::Same(klass, "#32770") && (User::GetDlgItem(h, 0x480) || User::GetDlgItem(h, 0x47c));
}
int neo98_idle() { return guestSession && !guestSession->SystemRunnable(); }
unsigned neo98_idle_wait_us(unsigned maximum) {
    if (maximum > 6000 && (gameKey || arrows.waiting() || hostButtons || pendingWidth || awaitingRepaint ||
        n98_audio_active() || App::HasNetworkSockets() || App::DosModeBoot() ||
        User::ExclusiveMode() || User::ScreenModeActive() || User::ScreenLockActive() ||
        User::PresentationBusy() || User::Dirty())) maximum = 6000;
    const auto delay = guestSession ? guestSession->IdleWaitMicroseconds(maximum) : 0;
#ifdef NEO98_DEVICE_TESTING
    if (delay) ++trial.sleeps;
#endif
    return delay;
}
void neo98_pointer(int x, int y, unsigned buttons) {
    placePointer = false;
    hostButtons = buttons;
    if (guestSession) guestSession->MouseButtons(x, y, buttons);
}
void neo98_trackpad(int dx, int dy, unsigned buttons) {
    if (!guestSession) return;
    placePointer = false;
    hostButtons = buttons;
    Gdi::POINT p{};
    User::CursorPosition(&p);
    const Gdi::POINT motion{std::clamp(dx, -32767, 32767), std::clamp(dy, -32767, 32767)};
    // Keep relative motion available to DirectInput even at a screen edge.
    guestSession->MouseButtons(p.x + motion.x, p.y + motion.y, buttons, &motion);
}
void neo98_scroll(int vertical, int horizontal) {
    if (guestSession) guestSession->MouseScroll(vertical, horizontal, User::ScrollFine);
}
static void sendHardwareKey(UsbKeys::Key key, unsigned character, bool down) {
    if (down && key.vk == gameKey) releaseGameKey();
    if (arrows.active(key.vk) || dosTouches.held(key.vk)) return;
    guestSession->RawKey(key.vk, character, down, key.scan, key.extended);
}
void neo98_arrow(unsigned vk, int down) {
    if (!guestSession || vk < 37 || vk > 40) return;
    if (down) {
        if (vk == gameKey) releaseGameKey();
        User::SystemSettings().typematic = true;
    }
    const auto *app = static_cast<App *>(User::InputContext({}));
    const bool polling = !User::SystemInputThread() && (User::ExclusiveMode() ||
        User::ScreenModeActive() || (dosWindow() && app && app->DosVmGraphicsActive()));
    arrows.change(vk, down != 0, polling, GameClock::now(), sendTouchArrow);
}
void neo98_hardware_key(unsigned usage, int down) {
    if (!guestSession) return;
    // iPad supplies physical transitions, not a stream of host repeat
    // events. Use the Win98 keyboard controller even on a fresh profile
    // where no repeat speed has yet been written to the registry.
    if (down) User::SystemSettings().typematic = true;
    hardware.change(usage, down != 0, User::KeyboardLanguage(), User::GetKeyState(0x90) & 1,
                    User::GetKeyState(0x14) & 1, sendHardwareKey, App::RequestCtrlAltDelete);
}
int neo98_text_ready() {
    // Printable text from an IME is posted straight to the control. Hardware
    // keys go through a separate queue and TranslateMessage first. Never let
    // a later commit overtake those keys, or split a pending DBCS pair.
    const auto focus = User::GetFocus();
    if (!guestSession || !focus) return 1;
    auto *target = static_cast<App *>(User::InputContext({}));
    if (!target) target = guestSession.get();
    if (dosWindow()) return target->input_count < 96;
    return !target->input_count && !User::HardwareInputUnread(target->ProcessId()) &&
           !User::CharacterPending(focus);
}
int neo98_master_volume(void) {
    return VolumeKeys::percent(Sound::Shared().MasterVolume());
}
int neo98_master_muted(void) {
    return Sound::Shared().MasterMute() ? 1 : 0;
}
void neo98_key(unsigned key, unsigned modifiers) {
    if (!guestSession) return;
    const bool contact = (modifiers & N98TouchDown) != 0;
    if (modifiers & N98TouchUp) {
        dosTouches.release(key, sendDosTouch);
        return;
    }
    modifiers &= 15;
    // Only the explicit close shortcut asks WINOLDAP to close. Physical
    // Alt+F4 and manually composed chords remain DOS keyboard input.
    if (!contact && key == 0x73 && modifiers == 4 && (compatibility.load() & 4) &&
        dosWindow() && !User::SystemInputThread() && !User::BarModeActive() &&
        !User::PopupActive() && !User::FrameTrackActive()) {
        const auto front = User::GetForegroundWindow();
        auto *owner = static_cast<App *>(User::CallbackContext(nullptr, front));
        if (owner && owner->DosVmProcess() && User::IsVisible(front) && User::IsEnabled(front)) {
            User::PostMessage(front, 0x10, 0, 0); // WM_CLOSE preserves the DOS close question.
            return;
        }
    }
    // The same Win98 mixer feeds DirectSound, waveOut, MIDI and DOS.
    // Never adjust the iPad's system volume or send a text character.
    if (!modifiers && key >= 0xad && key <= 0xaf) {
        if (volumeKeys.press(Sound::Shared(), key)) {
            guestSession->SaveMixerLevels();
            guestSession->MixerControlChanged(key == 0xad ? 2 : 1);
        }
        return;
    }
    // Win98 handles these above the foreground application's input queue.
    // In particular never deliver an ordinary Delete to a selected file.
    if (key == 46 && modifiers == 6) {
        App::RequestCtrlAltDelete();
        return;
    }
    if (key == 9 && (modifiers == 4 || modifiers == 5)) {
        guestSession->RequestTaskSwitch((modifiers & 1) != 0);
        return;
    }
    if (contact && !User::SystemInputThread() && dosWindow()) {
        auto *target = static_cast<App *>(User::InputContext({}));
        if (target && target->DosVmGraphicsActive()) {
            if (gameKey == key) releaseGameKey();
            User::SystemSettings().typematic = true;
            dosTouches.press(key, modifiers, sendDosTouch);
            return;
        }
    }
    // A DOS game polling scan codes can miss a down/up pair delivered in
    // the same frame, just like a DirectDraw game polling DirectInput.
    if (!modifiers && (key == 13 || key == 27 || key == 32 || (key >= 37 && key <= 40)) &&
        !User::SystemInputThread()) {
        auto *target = static_cast<App *>(User::InputContext({}));
        if (dosWindow() ? target && target->DosVmGraphicsActive() :
            User::ExclusiveMode() || User::ScreenModeActive()) {
            neo98_game_key(key);
            return;
        }
    }
    tapKey(key, key == 13 ? '\r' : 0, modifiers);
}
void neo98_game_key(unsigned key) {
    if (!guestSession || (key != 13 && key != 27 && key != 32 && (key < 37 || key > 40))) return;
    if (hardware.pressed(key) || arrows.active(key)) return;
    if (gameKey) releaseGameKey();
    const auto mapped = physicalKey(key);
    guestSession->RawKey(key, key == 13 ? '\r' : 0, true, mapped.scan, mapped.extended);
    gameKey = key;
    releaseAt = GameClock::now() + std::chrono::milliseconds(120);
}
void neo98_text(const char *text) {
    if (!guestSession || !text) return;
    // Pasting a run of ASCII should have the same semantics as typing it,
    // in particular when entering a formula in a spreadsheet.
    const auto *p = reinterpret_cast<const unsigned char *>(text);
    while (*p && *p < 128) ++p;
    if (*p && !dosWindow() && HostChineseInput::CommitChineseText(text)) return;
    bool cr = false;
    for (unsigned char c : std::string(text)) {
        if (cr && c == '\n') { cr = false; continue; }
        cr = c == '\r';
        if (c == '\r' || c == '\n') { tapKey(13, '\r', 0); continue; }
        if (c > 127) continue;
        const unsigned v = guestSession->KeyScan(c);
        if (v == 0xffff) continue;
        tapKey(v & 255, c, v >> 8);
    }
}
void neo98_open(const char *path) {
    // Program names from Flutter are UTF-8. START.EXE reads the mounted ANSI page.
    if (guestSession && path) App::RequestOpen(HostVolume::ToGuest(path).c_str());
}
void neo98_release_input() {
    if (!guestSession) return;
    hardware.release(sendHardwareKey);
    dosTouches.clear(sendDosTouch);
    arrows.release(sendTouchArrow);
    if (gameKey) releaseGameKey();
    // An exclusive DirectInput mouse consumes the packet before USER.
    if (hostButtons || User::PhysicalMouseButtons()) neo98_trackpad(0, 0, 0);
}
void neo98_pause(int paused) {
    if (paused) neo98_release_input();
    App::PauseMachine(paused != 0);
    HostDosVm::Pause(paused != 0);
    n98_audio_pause(paused != 0);
}
void neo98_flush() {
    if (!mounted) return;
    Files::System().Flush();
    Registry::Flush();
}

#if TARGET_OS_SIMULATOR || defined(NEO98_DEVICE_TESTING) || defined(NEO98_ANDROID_TRIAL)
int neo98_test_audio() {
    return n98_audio_start() ? int(n98_audio_callbacks()) : -1;
}
const char *neo98_test_window() {
    static std::string description;
    auto h = User::GetForegroundWindow();
    // Popup menus do not activate a new foreground window. Expose the
    // visible Win98 menu to the inspection probe while tracking is active.
    User::HWND owner = 0, popup = 0;
    if (User::MenuIdleTarget(owner, popup) && popup && User::IsVisible(popup)) h = popup;
    char klass[64] = {}, text[96] = {};
    Gdi::RECT rect{};
    User::GetClassName(h, klass, sizeof klass);
    User::GetWindowRect(h, &rect);
    const char *child = Win98Ansi::Same(klass, "SciCalc") ? "Static" :
                        Win98Ansi::Same(klass, "Notepad") ? "Edit" : nullptr;
    if (child) User::GetWindowText(User::FindWindowEx(h, 0, child, nullptr), text, sizeof text);
    else if (dosWindow() && HostDosVm::Busy())
        std::strcpy(text, App::DosModeBoot() && !User::FindWindow("Shell_TrayWnd", nullptr) ? "MS-DOS mode" : "DOS");
    else User::GetWindowText(h, text, sizeof text);
    // WinMine and other localized applications also register ANSI class names.
    description = HostVolume::ToHost(klass) + "|" + std::to_string(rect.left) + "|" +
                  std::to_string(rect.top) + "|";
#if TARGET_OS_SIMULATOR
    if (std::getenv("NEO98_TEST_GEOMETRY")) {
        Gdi::RECT work{};
        Gdi::POINT pointer{};
        User::WorkArea(&work);
        User::CursorPosition(&pointer);
        description += std::to_string(rect.right) + "|" + std::to_string(rect.bottom) + "|" +
            std::to_string(work.right) + "|" + std::to_string(work.bottom) + "|" +
            ((User::Style(h) & 0x01000000) ? "max|" : "normal|") +
            std::to_string(pointer.x) + "|" + std::to_string(pointer.y) + "|" +
            (User::PointerVisible() && User::PointerComposited() ? "visible|" : "hidden|");
    }
#endif
    description += HostVolume::ToHost(text);
    return description.c_str();
}
#endif
