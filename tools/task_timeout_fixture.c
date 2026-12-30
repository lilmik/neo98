// SPDX-License-Identifier: GPL-2.0-or-later
// Disposable Win98 desktop test. Stop draining the window queue for 45 s,
// then resume. No files, settings or data are changed.
#include <windows.h>

void mainCRTStartup(void)
{
    HWND w = CreateWindowA("STATIC", "Queue timeout probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           40, 90, 300, 160, NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!w) ExitProcess(1);
    MSG msg;
    UpdateWindow(w);
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&msg);
    Sleep(45000);
    while (IsWindow(w) && GetMessageA(&msg, NULL, 0, 0) > 0)
        DispatchMessageA(&msg);
    ExitProcess(0);
}
