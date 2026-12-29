// SPDX-License-Identifier: GPL-2.0-or-later
// A complete run uses a new process and a fresh copy of an installed system.
// No browser, network service or fixture executable is required.
#import <Foundation/Foundation.h>
#include "Mobile.h"
#include "user.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <unistd.h>
#ifdef NEO98_PROFILE_SYSTEM
// Inspect guest module ranges using the same host view as Mobile.cpp.
#define private public
#include "x86_app.h"
#undef private
#endif

namespace {
using Clock = std::chrono::steady_clock;
Clock::time_point start;
clock_t cpu;
int boot;
NSMutableArray *rows;
double elapsed() { return 1000.0 * std::chrono::duration<double>(Clock::now() - start).count(); }
void begin() {
    start = Clock::now();
    cpu = std::clock();
}
#ifdef NEO98_PROFILE_SYSTEM
extern "C" uint64_t neo98_profile_entries;
struct Counts {
    uint64_t blocks = 0, previous = 0, generate = 0, decode = 0, emit = 0;
    uint64_t input = 0, output = 0, instructions = 0;
};
struct Module {
    Counts counts;
    std::unordered_set<unsigned> seen, current;
};
std::unordered_map<std::string, Module> modules;
// Only aggregate module offsets. A repeated entry might have different code,
// translation flags, helper addresses or mapping state. No bytes are saved.
extern "C" void neo98_profile_block(uint64_t pc, unsigned input, unsigned output, unsigned instructions,
                                    uint64_t generate, uint64_t decode, uint64_t emit) {
    using App = X86::Application;
    const auto *app = static_cast<App *>(User::ProcessContextOf(User::CurrentProcess()));
    const char *path = "";
    unsigned offset = 0;
    if (app) {
        for (unsigned i = 0; i < app->module_watermark; ++i) {
            const auto &image = app->modules[i];
            if (!image.kind || !image.pe || pc - image.handle >= image.pe->SizeOfImage()) continue;
            path = image.path;
            offset = unsigned(pc - image.handle);
            break;
        }
    }
    auto &module = modules[path];
    Counts &m = module.counts;
    ++m.blocks;
    m.input += input;
    m.output += output;
    m.instructions += instructions;
    m.generate += generate;
    m.decode += decode;
    m.emit += emit;
    if (*path) {
        m.previous += module.seen.count(offset);
        module.current.insert(offset);
    }
}

void appendTrace(NSMutableDictionary *row) {
    NSMutableArray *detail = [NSMutableArray array];
    Counts total;
    uint64_t mapped = 0;
    for (auto &[name, module] : modules) {
        const auto &m = module.counts;
        if (!m.blocks) continue;
        const char *leaf = strrchr(name.c_str(), '\\');
        NSString *label = name.empty() ? @"(unmapped)" :
            ([NSString stringWithUTF8String:leaf ? leaf + 1 : name.c_str()] ?: @"(non-UTF8)");
        [detail addObject:@{@"module":label, @"blocks":@(m.blocks), @"previous_entries":@(m.previous),
                            @"generate_ms":@(m.generate / 1.e6), @"bytecode_bytes":@(m.output)}];
        if (!name.empty()) mapped += m.blocks;
        total.blocks += m.blocks;
        total.previous += m.previous;
        total.input += m.input;
        total.output += m.output;
        total.instructions += m.instructions;
        total.generate += m.generate;
        total.decode += m.decode;
        total.emit += m.emit;
        module.seen.insert(module.current.begin(), module.current.end());
        module.current.clear();
        module.counts = {};
    }
    [row addEntriesFromDictionary:@{
        @"blocks":@(total.blocks), @"mapped_blocks":@(mapped), @"previous_entries":@(total.previous),
        @"guest_bytes":@(total.input), @"bytecode_bytes":@(total.output), @"guest_instructions":@(total.instructions),
        @"generate_ms":@(total.generate / 1.e6), @"decode_ms":@(total.decode / 1.e6), @"emit_ms":@(total.emit / 1.e6),
        @"entry_checks":@(neo98_profile_entries), @"modules":detail
    }];
    neo98_profile_entries = 0;
}
#endif

void record(NSString *stage, double ready = -1) {
    const double wall = elapsed(), used = 1000.0 * (std::clock() - cpu) / CLOCKS_PER_SEC;
    NSMutableDictionary *row = [@{@"boot":@(boot), @"stage":stage, @"wall_ms":@(wall), @"cpu_ms":@(used)} mutableCopy];
    if (ready >= 0) row[@"foreground_ms"] = @(ready);
#ifdef NEO98_PROFILE_SYSTEM
    appendTrace(row);
#endif
    [rows addObject:row];
    begin();
}

void waitFor(NSString *stage, const char *expected, int settle, int width = 0, int height = 0) {
    double ready = -1;
    for (;;) @autoreleasepool {
        if (neo98_pump() != 1) {
            std::fprintf(stderr, "Win98 stopped at %s: %s\n", stage.UTF8String, neo98_error());
            std::exit(2);
        }
        char active[96] = {};
        User::GetClassName(User::GetForegroundWindow(), active, sizeof active);
        int w, h;
        neo98_extent(&w, &h);
        const double now = elapsed();
        if (!std::strcmp(active, expected) && neo98_shell_ready() &&
            (!width || (width == w && height == h)) && neo98_frame_ready()) {
            if (ready < 0) ready = now;
            if (now - ready >= settle) {
                record(stage, ready);
                return;
            }
        } else {
            ready = -1;
        }
        if (now > 35000) {
            std::fprintf(stderr, "Timeout at %s, foreground %s, size %d x %d\n",
                         stage.UTF8String, active, w, h);
            std::exit(3);
        }
        if (unsigned delay = neo98_idle_wait_us()) usleep(delay);
    }
}
} // namespace

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc != 3 || std::strcmp(argv[1], "--disposable-copy")) return 1;
        rows = [NSMutableArray array];
        for (boot = 1; boot <= 2; ++boot) {
            begin();
            if (!neo98_start(argv[2], nullptr, 1180, 820) || !neo98_enable_metal_display()) {
                std::fprintf(stderr, "Cannot start Win98: %s\n", neo98_error());
                return 4;
            }
            record(@"mount");
            waitFor(@"desktop", "Progman", 0);
            waitFor(@"logon", "Progman", 1500);
            for (int run = 1; run <= 2; ++run) {
                neo98_open("C:\\WINDOWS\\NOTEPAD.EXE");
                waitFor(run == 1 ? @"notepad" : @"reopen", "Notepad", 300);
                neo98_resize_desktop(820, 615);
                waitFor(@"portrait", "Notepad", 400, 820, 615);
                neo98_resize_desktop(1180, 820);
                waitFor(@"landscape", "Notepad", 400, 1180, 820);
                neo98_key(0x73, 4); // Alt+F4
                waitFor(@"close", "Progman", 300);
            }
            neo98_open("C:\\WINDOWS\\CALC.EXE");
            waitFor(@"calculator", "SciCalc", 500);
            neo98_open("C:\\Program Files\\Accessories\\MSPAINT.EXE");
            waitFor(@"paint", "MSPaintApp", 500);
            neo98_open("C:\\Program Files\\Accessories\\WORDPAD.EXE");
            waitFor(@"wordpad", "WordPadClass", 500);
            neo98_finish();
            record(@"stop");
        }
        NSData *data = [NSJSONSerialization dataWithJSONObject:rows options:0 error:nil];
        return [data writeToFile:@"profile.json" atomically:YES] ? 0 : 5;
    }
}
