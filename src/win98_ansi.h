// SPDX-License-Identifier: GPL-2.0-or-later
// The host and the native GDI code use the mounted installation's code
// page. This view owns no storage. HostWindowsData sets it before startup.
#pragma once
#include "win98_nls.h"
namespace Win98Ansi {
inline Win98Nls::Table dbcs, big5, sjis;
// dbcs always holds the installed system's ANSI/OEM page. A simplified
// installation can additionally supply CP950 for a BIG5_CHARSET font.
inline unsigned chinesePage = 936;
inline unsigned Charset() { return chinesePage == 950 ? 136 : 134; }
inline unsigned Locale() { return chinesePage == 950 ? 0x404 : 0x804; }
// Keep the mounted ACP independent of the charset of each drawing call.
inline const Win98Nls::Table *Page(unsigned page)
{
    const auto *t = page == chinesePage ? &dbcs : page == 950 ? &big5 : page == 932 ? &sjis : nullptr;
    return t && t->data ? t : nullptr;
}
inline unsigned CharsetPage(unsigned charset)
{
    // Some localized installations provide a combined GBK/Big5 glyph map
    // under CP936. Only select it for a BIG5_CHARSET font when it actually
    // maps Big5 中 and 文, and a separate CP950 table is unavailable.
    // Keep Page(950) and the system ACP unchanged for file and NLS calls.
    if (charset == 136 && chinesePage == 936 && !big5.data && dbcs.data &&
        dbcs.Wide(0xa4a4) == 0x4e2d && dbcs.Wide(0xa4e5) == 0x6587) return 936;
    return charset == 136 ? 950 : charset == 128 ? 932 : charset == 134 ? 936 : chinesePage;
}
// Number of bytes to send to the Unicode rasterizer. Leave ASCII and
// ordinary single-byte font runs on the existing raster/outline path.
inline unsigned GlyphBytes(unsigned page, const Win98Nls::Table &table,
                           const unsigned char *s, unsigned n)
{
    if (!n) return 0;
    if (page == 932 && s[0] >= 0xa1 && s[0] <= 0xdf) return 1;
    if (n < 2 || !table.Lead(s[0])) return 0;
    const unsigned trail = s[1];
    if (trail < 0x40 || trail == 0x7f || trail > (page == 932 ? 0xfc : 0xfe)) return 0;
    if (page == 950 && trail >= 0x80 && trail < 0xa1) return 0;
    return 2;
}
inline bool Active() { return dbcs.data != nullptr; }
inline bool Lead(unsigned ch) { return Active() && dbcs.Lead(ch); }
inline bool Pair(const unsigned char *s, unsigned n)
{
    // ASCII never starts a GBK or Big5 pair. Test the first byte only
    // at a character boundary, so a trail byte can still be a backslash.
    return n >= 2 && s[0] >= 0x80 && Active() && GlyphBytes(chinesePage, dbcs, s, n) == 2;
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
