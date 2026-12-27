// SPDX-License-Identifier: GPL-2.0-or-later
// The host and the native GDI code use the mounted installation's code
// page. This view owns no storage. HostWindowsData sets it before startup.
#pragma once
#include "win98_nls.h"
namespace Win98Ansi {
inline Win98Nls::Table dbcs;
inline bool Active() { return dbcs.data != nullptr; }
inline bool Lead(unsigned ch) { return Active() && dbcs.Lead(ch); }
inline bool Pair(const unsigned char *s, unsigned n)
{
    return n >= 2 && Lead(s[0]) && s[1] >= 0x40 && s[1] != 0x7f && s[1] < 0xff;
}
inline bool Pair(const char *s, unsigned n = 2)
{
    return Pair(reinterpret_cast<const unsigned char *>(s), n);
}
// Round a byte index down to the nearest complete character. A GBK
// trail can itself be in the lead range, so looking back one is not enough.
inline unsigned Boundary(const char *s, unsigned n, unsigned at)
{
    if (at >= n) return n;
    if (!at || !Active() || !Pair(s + at - 1, 2)) return at;
    unsigned run = at - 1;
    while (run && Lead((unsigned char)s[run - 1])) --run;
    return at - ((at - run) & 1);
}
// DrawText and caption truncation must always make progress, even when a
// single glyph is wider than the available rectangle.
inline unsigned FirstRun(const char *s, unsigned n, unsigned bytes)
{
    const unsigned full = Boundary(s, n, bytes);
    return full || !n ? full : Pair(s, n) ? 2u : 1u;
}
// A backslash may be the second byte of a GBK character.
inline const char *LastSlash(const char *s, unsigned n = ~0u)
{
    const char *result = nullptr;
    for (unsigned i = 0; i < n && s[i]; ++i)
        if (Pair(s + i, n - i)) ++i;
        else if (s[i] == '\\' || s[i] == '/') result = s + i;
    return result;
}
inline bool Same(const char *a, const char *b, unsigned n = ~0u)
{
    auto fold = [](unsigned c) { return c >= 'a' && c <= 'z' ? c - 32 : c; };
    for (unsigned i = 0; i < n; ++i)
    {
        if (Pair(a + i, n - i))
        {
            if (a[i] != b[i] || a[i + 1] != b[i + 1]) return false;
            ++i;
        }
        else if (fold((unsigned char)a[i]) != fold((unsigned char)b[i])) return false;
        else if (!a[i]) return true;
    }
    return true;
}
inline unsigned Code(const unsigned char *s)
{
    return (unsigned(s[0]) << 8) | s[1];
}
// A Win16 NE template stores text in the installed ANSI code page. Consume
// one character at a time without looking past the last byte of a resource.
inline unsigned TemplateCharacter(const unsigned char *s, unsigned size, unsigned &at)
{
    const unsigned first = s[at++];
    if (!first || !Active() || first < 128) return first;
    const unsigned code = Pair(s + at - 1, size - at + 1) ? (first << 8) | s[at++] : first;
    const unsigned wide = dbcs.Wide(code);
    return wide ? wide : '?';
}
// Append a packed ANSI character, leaving space for a trailing zero.
inline bool Append(char *s, unsigned limit, unsigned &n, unsigned code)
{
    if (n >= limit || (code > 255 ? 2u : 1u) >= limit - n) return false;
    if (code > 255) s[n++] = char(code >> 8);
    s[n++] = char(code);
    return true;
}
}
