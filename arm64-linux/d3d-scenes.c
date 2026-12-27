/* SPDX-License-Identifier: GPL-2.0-or-later
 * Run the repository's pixel checks in a Win32 guest. Use the Windows 98
 * MSVCRT exports directly and keep all reports on a temporary E: drive.
 */
#include <math.h>
/* MinGW exposes the MSVCRT imports separately from its libmingwex wrappers. */
extern double (__cdecl *guest_cos)(double) __asm__("__imp__cos");
extern double (__cdecl *guest_sin)(double) __asm__("__imp__sin");
#define cos(x) guest_cos(x)
#define sin(x) guest_sin(x)
void __main(void) {} /* C fixture with no global constructors. */

#ifdef LEGACY_INTERFACES
#include "../tools/d3d_legacy_devices_fixture.c"
#else
#include "../tools/arm64_d3d_fixture.c"
#endif

void mainCRTStartup(void)
{
    char *args[] = {"SCENES", "E:\\RESULT.TXT", "E:\\", "", NULL};
    const char *command = GetCommandLineA();
    if (strstr(command, " tnl")) args[3] = "tnl";
    if (strstr(command, " rgb")) args[3] = "rgb";
    if (strstr(command, " one")) args[3] = "one";
    ExitProcess(main(4, args));
}
