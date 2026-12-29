// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../src/user.h"
#include "host_volume.h"

namespace HostChineseInput
{
// Host IME commits arrive in UTF-8. The usual SDL_KEYDOWN path already
// translates a single US key. A composed IME string can include ASCII
// characters that arrived without corresponding physical key events.
inline bool CommitChineseText(const char *utf8)
{
    if (!Win98Ansi::Active() || !utf8 || !*utf8 || User::InputBlocked()) return false;
    if ((unsigned char)utf8[0] < 128 && !utf8[1]) return false;
    const unsigned window = User::GetFocus();
    if (!window) return false;
    char klass[64] = {};
    User::GetClassName(window, klass, sizeof klass);
    // Windows 98 WordPad's RICHED20.DLL interprets the whole WM_CHAR
    // value as a UTF-16 code unit even for its ANSI window class.
    const bool wide = Win98Ansi::Same(klass, "RichEdit20A") || Win98Ansi::Same(klass, "RichEdit20W");
    // Office's ANSI editors read just the low byte of each WM_CHAR.
    const bool byteStream = Win98Ansi::Same(klass, "_WwF") || Win98Ansi::Same(klass, "_WwG") ||
                            Win98Ansi::Same(klass, "EXCEL7") || Win98Ansi::Same(klass, "XLMAIN") ||
                            Win98Ansi::Same(klass, "paneClassDC");
    bool sent = false;
    const std::string text = HostVolume::ToGuest(utf8);
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned code = (unsigned char)text[i];
        if (code < 32 || code == 127) continue;
        if (Win98Ansi::Pair(text.data()+i, unsigned(text.size()-i)))
            code = (code << 8) | (unsigned char)text[++i];
        // Native controls consume a packed pair, RichEdit a UTF-16 code unit.
        if (wide && code >= 128) code = Win98Ansi::dbcs.Wide(code);
        if (byteStream && code > 255) {
            if (!User::PostDbcsCharacter(window, code)) break;
        } else if (!User::PostMessage(window, 0x102, code, 1)) break;
        sent = true;
    }
    return sent;
}
}
