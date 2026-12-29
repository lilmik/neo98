// SPDX-License-Identifier: GPL-2.0-or-later
// Win32 guest workload. Build without a C runtime to work on stock Win98 SE.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static char report[512];
static unsigned used;
static void append(const char *s)
{
    while (*s && used + 1 < sizeof(report)) report[used++] = *s++;
}
static void decimal(DWORD n)
{
    if (n >= 10) decimal(n / 10);
    report[used++] = (char)('0' + n % 10);
}
static void line(const char *name, DWORD start, BOOL ok)
{
    DWORD elapsed = GetTickCount() - start;
    append(name);
    append(ok ? "  PASS  " : "  FAIL  ");
    decimal(elapsed);
    append(" ms\r\n");
}
void start(void)
{
    DWORD startTick;
    unsigned count, result;
    int passed = 1;
    append("Neo98   x86 / Win32\r\n\r\n");

    count = 6000000;
    result = 0;
    startTick = GetTickCount();
    __asm__ volatile ("1: incl %%eax; decl %%ecx; jnz 1b"
                      : "+a"(result), "+c"(count) : : "cc");
    line("Register loop (6M)", startTick, result == 6000000 && count == 0);
    passed &= result == 6000000 && count == 0;

    volatile unsigned memory = 0;
    count = 4000000;
    startTick = GetTickCount();
    __asm__ volatile ("1: movl %2, %%eax; incl %%eax; movl %%eax, %2; decl %%ecx; jnz 1b"
                      : "=&a"(result), "+c"(count), "+m"(memory) : : "cc", "memory");
    int checked = result == 4000000 && memory == 4000000 && count == 0;
    line("RAM loop (4M)", startTick, checked);
    passed &= checked;

    static volatile unsigned data[1024];
    startTick = GetTickCount();
    unsigned sum = 0;
    for (unsigned i = 0; i < 1024; ++i) data[i] = i;
    for (unsigned i = 0; i < 1048576; ++i) sum += data[(i * 73u) & 1023u];
    line("Indexed reads (1M)", startTick, sum == 536346624u);
    passed &= sum == 536346624u;

    volatile double v = 1.0;
    startTick = GetTickCount();
    for (unsigned i = 0; i < 100000; ++i) v += 0.25;
    line("x87 (100K)", startTick, v == 25001.0);
    passed &= v == 25001.0;
    append(passed ? "\r\nAll checks passed.\r\n" : "\r\nCheck failed.\r\n");
    HANDLE file = CreateFileA("C:\\N98TEST\\CPU.TXT", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD n = 0;
    if (file != INVALID_HANDLE_VALUE) {
        WriteFile(file, report, used, &n, NULL);
        CloseHandle(file);
    }
    append(n == used ? "C:\\N98TEST\\CPU.TXT" : "Could not save the report.");
    MessageBoxA(NULL, report, "Neo98 x86", MB_OK | (passed ? MB_ICONINFORMATION : MB_ICONERROR));
    ExitProcess(passed ? 0 : 1);
}
