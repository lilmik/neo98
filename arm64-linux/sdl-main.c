// SPDX-License-Identifier: GPL-2.0-or-later
// Win98 MSVCRT startup for the original SDL 1.2 test applications.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "SDL.h"

__declspec(dllimport) void __cdecl __getmainargs(int *, char ***, char ***, int, void *);

void mainCRTStartup(void)
{
    int argc = 0, mode = 0;
    char **argv = NULL, **env = NULL;
    __getmainargs(&argc, &argv, &env, 0, &mode);
    if (argc < 1 || !argv || !*argv) ExitProcess(98);
    if (!freopen("TRACE.TXT", "w", stdout) || !freopen("ERROR.TXT", "w", stderr)) ExitProcess(97);
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    if (argc > 1 && !strcmp(argv[1], "-directx")) {
        if (SDL_putenv("SDL_VIDEODRIVER=directx") != 0) ExitProcess(99);
        argv[1] = argv[0];
        ++argv;
        --argc;
    }
    SDL_SetModuleHandle(GetModuleHandleA(NULL));
    exit(SDL_main(argc, argv));
}
