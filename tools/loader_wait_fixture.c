/* SPDX-License-Identifier: GPL-2.0-or-later */
/* FreeLibrary while a different guest thread is blocked inside the DLL.
   The host runner builds this file once as an EXE and once with BUILD_DLL.
   The DLL's DllMain reports detach through an observer in the EXE. */
#include <windows.h>

#ifdef BUILD_DLL

static volatile LONG *detach_counter;
static HANDLE detach_event;

__declspec(dllexport) void WINAPI SetDetachObserver(volatile LONG *counter, HANDLE event)
{
    detach_counter = counter;
    detach_event = event;
}

__declspec(dllexport) DWORD WINAPI WaitInDll(HANDLE ready, HANDLE release)
{
    if (!SetEvent(ready)) return 0xe001;
    if (WaitForSingleObject(release, 10000) != WAIT_OBJECT_0) return 0xe002;
    if (detach_counter && InterlockedCompareExchange(detach_counter, 0, 0) != 0) return 0xe003;
    return 0x51a7;
}

__declspec(dllexport) DWORD WINAPI ProbeDll(void)
{
    return 0x71a9;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)instance;
    (void)reserved;
    if (reason == DLL_PROCESS_DETACH && detach_counter)
    {
        InterlockedIncrement(detach_counter);
        if (detach_event) SetEvent(detach_event);
    }
    return TRUE;
}

#else

typedef DWORD (WINAPI *WaitInDllFn)(HANDLE, HANDLE);
typedef void (WINAPI *SetDetachObserverFn)(volatile LONG *, HANDLE);
typedef DWORD (WINAPI *ProbeDllFn)(void);

static volatile LONG detach_count;
static WaitInDllFn wait_in_dll;
static HANDLE ready_event;
static HANDLE release_event;

static void write_result(const char *text)
{
    HANDLE file = CreateFileA("C:\\LOADER_WAIT.TXT", GENERIC_WRITE, FILE_SHARE_READ,
                              0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (file != INVALID_HANDLE_VALUE)
    {
        DWORD written = 0;
        WriteFile(file, text, lstrlenA(text), &written, 0);
        CloseHandle(file);
    }
}

static void finish(DWORD code, const char *message)
{
    write_result(message);
    ExitProcess(code);
}

static DWORD WINAPI worker(void *unused)
{
    (void)unused;
    return wait_in_dll(ready_event, release_event);
}

static int clean_mode(void)
{
    const char *line = GetCommandLineA();
    while (line && *line)
    {
        if (line[0] == '/' && (line[1] == 'c' || line[1] == 'C') &&
            (line[2] == 'l' || line[2] == 'L') && (line[3] == 'e' || line[3] == 'E') &&
            (line[4] == 'a' || line[4] == 'A') && (line[5] == 'n' || line[5] == 'N'))
            return 1;
        ++line;
    }
    return 0;
}

void mainCRTStartup(void)
{
    const int clean = clean_mode();
    HANDLE ready = CreateEventA(0, TRUE, FALSE, 0);
    HANDLE release = CreateEventA(0, TRUE, FALSE, 0);
    HANDLE detached = CreateEventA(0, FALSE, FALSE, 0);
    if (!ready || !release || !detached) finish(1, "FAIL 1 event creation\r\n");
    ready_event = ready;
    release_event = release;

    HMODULE module = LoadLibraryA("LOADERWAIT.DLL");
    if (!module) finish(2, "FAIL 2 LoadLibrary\r\n");
    SetDetachObserverFn set_observer = (SetDetachObserverFn)GetProcAddress(module, "SetDetachObserver");
    wait_in_dll = (WaitInDllFn)GetProcAddress(module, "WaitInDll");
    if (!set_observer || !wait_in_dll) finish(3, "FAIL 3 exports\r\n");
    set_observer(&detach_count, detached);

    HANDLE thread = CreateThread(0, 0, worker, 0, 0, 0);
    if (!thread) finish(4, "FAIL 4 CreateThread\r\n");
    if (WaitForSingleObject(ready, 5000) != WAIT_OBJECT_0)
    {
        SetEvent(release);
        WaitForSingleObject(thread, 5000);
        finish(5, "FAIL 5 worker ready timeout\r\n");
    }

    if (clean)
    {
        if (!SetEvent(release) || WaitForSingleObject(thread, 5000) != WAIT_OBJECT_0)
            finish(6, "FAIL 6 clean worker completion\r\n");
        DWORD worker_result = 0;
        if (!GetExitCodeThread(thread, &worker_result) || worker_result != 0x51a7 || detach_count)
            finish(7, "FAIL 7 clean worker result or early detach\r\n");
        if (!FreeLibrary(module) || WaitForSingleObject(detached, 5000) != WAIT_OBJECT_0 || detach_count != 1)
            finish(8, "FAIL 8 clean FreeLibrary did not detach\r\n");
    }
    else
    {
        if (!FreeLibrary(module))
        {
            SetEvent(release);
            WaitForSingleObject(thread, 5000);
            finish(9, "FAIL 9 FreeLibrary returned false\r\n");
        }
        if (detach_count)
        {
            write_result("FAIL 10 DLL detached while worker was active\r\n");
            SetEvent(release);
            WaitForSingleObject(thread, 5000);
            finish(10, "FAIL 10 DLL detached while worker was active\r\n");
        }
        if (!SetEvent(release) || WaitForSingleObject(thread, 5000) != WAIT_OBJECT_0)
            finish(11, "FAIL 11 worker did not resume\r\n");
        DWORD worker_result = 0;
        if (!GetExitCodeThread(thread, &worker_result) || worker_result != 0x51a7)
            finish(12, "FAIL 12 worker returned wrong value\r\n");
        if (WaitForSingleObject(detached, 5000) != WAIT_OBJECT_0 || detach_count != 1)
            finish(13, "FAIL 13 deferred DLL detach did not complete\r\n");
    }

    CloseHandle(thread);
    HMODULE again = LoadLibraryA("LOADERWAIT.DLL");
    if (!again) finish(14, "FAIL 14 reload after detach\r\n");
    ProbeDllFn probe = (ProbeDllFn)GetProcAddress(again, "ProbeDll");
    set_observer = (SetDetachObserverFn)GetProcAddress(again, "SetDetachObserver");
    if (!probe || !set_observer || probe() != 0x71a9)
        finish(15, "FAIL 15 reloaded DLL probe\r\n");
    set_observer(&detach_count, detached);
    if (!FreeLibrary(again) || WaitForSingleObject(detached, 5000) != WAIT_OBJECT_0 || detach_count != 2)
        finish(16, "FAIL 16 reloaded DLL did not unload\r\n");

    CloseHandle(ready);
    CloseHandle(release);
    CloseHandle(detached);
    finish(0, clean ? "PASS clean unloads=2\r\n" : "PASS active-call unloads=2\r\n");
}

#endif
