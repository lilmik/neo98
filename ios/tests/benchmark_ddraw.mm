// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>
#include "Mobile.h"
#ifdef NEO98_VERIFY_TEXTURE_LOCKS
#include "../../mobile/runtime/MobileProfile.h"
#endif
#include <cstdio>
#include <cstring>
#include <unistd.h>

int main(int argc, char **argv) { @autoreleasepool {
    if (argc != 3 || std::strcmp(argv[1], "--disposable-copy")) return 2;
    int status = -1;
#ifdef NEO98_VERIFY_TEXTURE_LOCKS
    const char *program = "C:\\N98LCK.EXE";
#else
    const char *program = "C:\\N98BLT.EXE";
#endif
    if (neo98_start(argv[2], program, 800, 600) && neo98_enable_display()) {
        do @autoreleasepool {
            status = neo98_pump();
            if (status == 1 && neo98_idle()) usleep(1000);
        } while (status == 1);
    }
    if (status) std::fprintf(stderr, "DirectDraw test failed: %s\n", neo98_error());
    neo98_finish();
#ifdef NEO98_VERIFY_TEXTURE_LOCKS
    std::printf("textures %llu %llu %llu\n", MobileProfile::submitted,
                MobileProfile::textureMisses, MobileProfile::errors.load());
#endif
    return status ? 1 : 0;
}}
