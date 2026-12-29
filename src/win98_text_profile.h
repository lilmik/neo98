// SPDX-License-Identifier: GPL-2.0-or-later
// Presentation only. File names, NLS APIs and the shell retain the mounted ACP.
#pragma once
#include "win98_ansi.h"

namespace Win98Text {
enum class Profile { System, Big5WithSjis };
// Saved per USER process and restored on every task switch, including a
// cross-process SendMessage. No changes to the mounted code page tables.
inline Profile active = Profile::System;

inline Profile ForImage(const char *image)
{
    return image && (Win98Ansi::Same(image, "D:\\Elemarts\\FT.exe") ||
                     Win98Ansi::Same(image, "C:\\Elemarts\\FT.exe"))
        ? Profile::Big5WithSjis : Profile::System;
}

// The engine creates ANSI controls from both Big5 strings and UTF-16
// dialog resources. Keep the control captions in the same encoding. The
// window title, class and face names are handled by the system as before.
inline unsigned TemplateCode(unsigned word, bool control)
{
    if (control && active == Profile::Big5WithSjis && Win98Ansi::Active()) {
        if (auto *table = Win98Ansi::Page(950)) return table->Narrow(word);
    }
    return Win98Ansi::Active() ? Win98Ansi::dbcs.Narrow(word) : word < 256 ? word : '?';
}

// Only Shift-JIS pairs retained by the localized scripts.
// A general Shift-JIS fallback would also change legitimate Big5 pairs.
inline unsigned ScriptCharacter(unsigned code)
{
    switch (code) {
    case 0x8140: return 0x3000; // ideographic space
    case 0x8142: return 0x3002;
    case 0x8148: return 0xff1f;
    case 0x8149: return 0xff01;
    case 0x9242: return 0x9054; // 達, also used after Big5 names
    default: return 0;
    }
}

// Some stat labels are entirely Japanese. Require a half-width kana
// sequence with voicing marks followed by a Shift-JIS kanji in the
// Big5 user-defined range. Don't guess from ambiguous kana bytes alone.
inline bool KanaLabel(const unsigned char *s, unsigned n)
{
    const auto *sjis = Win98Ansi::Page(932);
    if (!sjis || n < 6 || s[n-2] < 0x89 || s[n-2] > 0xa0 ||
        Win98Ansi::GlyphBytes(932, *sjis, s+n-2, 2) != 2) return false;
    bool marked = false;
    for (unsigned i = 0; i < n-2; ++i) {
        if (s[i] < 0xa6 || s[i] > 0xdf) return false;
        if (i && (s[i] == 0xde || s[i] == 0xdf)) marked = true;
    }
    const auto u = sjis->Wide(Win98Ansi::Code(s+n-2));
    return marked && u >= 0x4e00 && u <= 0x9fff;
}

inline unsigned RunPage(unsigned charset, const unsigned char *text, unsigned n)
{
    const unsigned page = Win98Ansi::CharsetPage(charset);
    if (active != Profile::Big5WithSjis || (charset != 0 && charset != 136)) return page;
    if (KanaLabel(text, n)) return 932;
    if (charset != 0 || page != 936) return page;
    const auto *table = Win98Ansi::Page(950);
    if (!table) return page;
    // For ANSI_CHARSET, localized
    // driver names can still arrive in the system ACP. Don't split such
    // runs at a Big5 user-defined character or an invalid byte pair.
    for (unsigned i = 0; i < n; ++i) {
        if (text[i] < 128) continue;
        if (Win98Ansi::GlyphBytes(950, *table, text + i, n - i) != 2) return page;
        const unsigned code = Win98Ansi::Code(text + i);
        const unsigned u = table->Wide(code);
        if ((!u || u == '?' || (u >= 0xe000 && u <= 0xf8ff)) && !ScriptCharacter(code)) return page;
        ++i;
    }
    return 950;
}

inline unsigned Glyph(unsigned page, const Win98Nls::Table &table, unsigned code)
{
    if (active == Profile::Big5WithSjis && page == 950 && code < 0xa140) {
        if (auto character = ScriptCharacter(code)) {
            if (auto *sjis = Win98Ansi::Page(932)) return sjis->Wide(code);
            return character;
        }
    }
    return table.Wide(code);
}
}
