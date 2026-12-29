// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../src/dib_dbcs.h"
#include "../src/dos_vm_dbcs.h"
#include "../src/win98_ansi.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

// Use the installed SimSun or MingLiU. At Windows UI sizes prefer the hand-drawn
// monochrome strikes from the font's EBLC/EBDT tables over scaled outlines.
namespace HostChineseFont {
using Reader = bool (*)(const char *, std::vector<unsigned char> &);
struct Face {
    FT_Library library = nullptr;
    FT_Face face = nullptr;
    std::vector<unsigned char> bytes;
    unsigned height = 0;
    int ascent = 0;
    Reader pending = nullptr;
    std::mutex guard;
    struct Entry { unsigned key = 0; DibDbcs::Glyph glyph{}; };
    Entry cache[512];
    void Reset() {
        pending = nullptr;
        if (face) FT_Done_Face(face);
        if (library) FT_Done_FreeType(library);
        library = nullptr; face = nullptr; height = 0;
        std::vector<unsigned char>().swap(bytes);
        for (auto &entry : cache) entry.key = 0;
    }
    bool Open(const char *path = nullptr) {
        if (FT_Init_FreeType(&library)) return false;
        if (path) {
            if (FT_New_Face(library, path, 0, &face)) return false;
        } else if (bytes.empty() || FT_New_Memory_Face(library, bytes.data(), bytes.size(), 0, &face)) return false;
        if (FT_Select_Charmap(face, FT_ENCODING_UNICODE)) return false;
        const auto *os2 = static_cast<const TT_OS2 *>(FT_Get_Sfnt_Table(face, ft_sfnt_os2));
        // hhea may include extra line spacing. DOS assigns its own row height.
        ascent = os2 && os2->sTypoAscender > 0 ? os2->sTypoAscender : face->ascender;
        return true;
    }
    ~Face() { Reset(); }
};
inline Face &Font() { static Face font; return font; }
inline Face &DosFont() { static Face font; return font; }
inline bool Render(Face &font, unsigned unicode, unsigned pixels, DibDbcs::Glyph &out, bool dos) {
    FT_Face face = font.face;
    if (!face || !pixels || pixels > DibDbcs::Limit || !unicode) return false;
    const unsigned key = (pixels << 16) | unicode;
    auto &entry = font.cache[(unicode * 13 + pixels * 113) % std::size(font.cache)];
    if (entry.key == key) { out = entry.glyph; return true; }
    if (font.height != pixels) {
        if (FT_Set_Pixel_Sizes(face, 0, pixels)) return false;
        font.height = pixels;
    }
    FT_UInt index = FT_Get_Char_Index(face, unicode);
    // SimSun may contain full-width kana only. Keep the CP932 character
    // and advance, but fit its full-width counterpart into the half cell.
    const bool compress = !index && unicode >= 0xff61 && unicode <= 0xff9f;
    if (compress) {
        static constexpr char16_t kana[] =
            u"。「」、・ヲァィゥェォャュョッーアイウエオカキクケコサシスセソ"
            u"タチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワン゛゜";
        static_assert(std::size(kana) == 64);
        index = FT_Get_Char_Index(face, kana[unicode - 0xff61]);
    }
    if (!index || FT_Load_Glyph(face, index, FT_LOAD_RENDER | FT_LOAD_MONOCHROME | FT_LOAD_TARGET_MONO)) return false;
    const auto slot = face->glyph;
    const auto &bitmap = slot->bitmap;
    if (bitmap.pixel_mode != FT_PIXEL_MODE_MONO && bitmap.pixel_mode != FT_PIXEL_MODE_GRAY) return false;
    int x0 = slot->bitmap_left, y0 = int((face->size->metrics.ascender + 32) >> 6) - slot->bitmap_top;
    if (x0 < 0 || x0 + int(bitmap.width) > int(pixels)) x0 = (int(pixels) - int(bitmap.width)) / 2;
    if (dos) {
        // The rounded-up FreeType ascender can push descenders past the
        // last row. Centering each such glyph independently breaks the
        // baseline (e.g. the p in .pif). Round once in font units instead.
        const int baseline = int((FT_MulFix(font.ascent, face->size->metrics.y_scale) + 32) >> 6);
        const int latin = int(pixels) - int((pixels + 3) / 6);
        y0 = (unicode < 128 && baseline > latin ? latin : baseline) - slot->bitmap_top;
        if (unicode >= 128 && y0 + int(bitmap.rows) > int(pixels)) y0 = int(pixels) - int(bitmap.rows);
        if (unicode >= 128 && y0 < 0) y0 = 0;
    } else if (y0 < 0 || y0 + int(bitmap.rows) > int(pixels)) y0 = (int(pixels) - int(bitmap.rows)) / 2;
    out = {};
    // If the font reserves extra space below the em (Noto CJK), fit
    // only the descender into the available rows. Keep the x-height fixed.
    const int below = int(bitmap.rows) - slot->bitmap_top;
    const int room = int(pixels) - (y0 + slot->bitmap_top);
    for (unsigned y = 0; y < bitmap.rows; ++y) {
        if (unsigned(y0 + int(y)) >= pixels) continue;
        int source = int(y);
        if (dos && unicode < 128 && room > 0 && below > room && source >= slot->bitmap_top)
            source = slot->bitmap_top + ((source - slot->bitmap_top) * below + below / 2) / room;
        const auto *line = bitmap.buffer + ptrdiff_t(source) * bitmap.pitch;
        for (unsigned x = 0; x < bitmap.width; ++x) {
            if (unsigned(x0 + int(x)) >= pixels) continue;
            const bool ink = bitmap.pixel_mode == FT_PIXEL_MODE_MONO ?
                (line[x / 8] & (0x80 >> (x & 7))) != 0 : line[x] >= 128;
            if (ink) out.Set(compress ? (x0 + x) / 2 : x0 + x, y0 + y);
        }
    }
    entry.glyph = out; entry.key = key;
    return true;
}
inline bool Glyph(unsigned unicode, unsigned pixels, DibDbcs::Glyph &out) {
    Face &font = Font();
    std::lock_guard<std::mutex> lock(font.guard);
    return Render(font, unicode, pixels, out, false);
}
inline bool DosGlyph(unsigned unicode, unsigned pixels, DibDbcs::Glyph &out) {
    Face &font = DosFont();
    std::lock_guard<std::mutex> lock(font.guard);
    // The optional 7 MiB outline font is needed only for Chinese DOS text.
    // Read it at most once per mounted system, even when it is missing.
    if (auto read = font.pending) {
        font.pending = nullptr;
        // Optional host-side monospaced font, never installed on drive C.
        if (const char *path = std::getenv("NEO98_DOS_FONT"); path && *path) {
            // iOS may move the data container when installing a new build.
            std::string resolved = path;
            if (const char *home = std::getenv("HOME"); home && resolved.rfind("~/", 0) == 0)
                resolved.replace(0, 1, home);
            if (font.Open(resolved.c_str()) && FT_Get_Char_Index(font.face, 0x4e2d))
                return Render(font, unicode, pixels, out, true);
            font.Reset();
        }
        if (!read("C:\\WINDOWS\\FONTS\\SIMHEI.TTF", font.bytes) || !font.Open())
            font.Reset();
    }
    return Render(font, unicode, pixels, out, true);
}
template<class Read> bool Load(Read read, std::string &error, Reader readDos = nullptr) {
    DibDbcs::rasterize = nullptr;
    DosVmDbcs::rasterize = nullptr;
    DosFont().Reset();
    Face &font = Font();
    font.Reset();
    if (!Win98Ansi::Active()) return true;
    const bool taiwan = Win98Ansi::chinesePage == 950;
    const bool found = taiwan ? read("C:\\WINDOWS\\FONTS\\MINGLIU.TTC", font.bytes)
                              : read("C:\\WINDOWS\\FONTS\\SIMSUN.TTF", font.bytes) ||
                                read("C:\\WINDOWS\\FONTS\\SIMSUN.TTC", font.bytes);
    if (!found || !font.Open()) {
        font.Reset();
        error = taiwan ? "Cannot load the Windows MingLiU font." : "Cannot load the Windows SimSun font.";
        return false;
    }
    DibDbcs::Glyph test;
    if (!Glyph(0x4e2d, 12, test)) {
        font.Reset();
        error = "Cannot read Chinese glyphs from the installed font.";
        return false;
    }
    DibDbcs::rasterize = Glyph;
    if (Win98Ansi::chinesePage == 936 && readDos) {
        DosFont().pending = readDos;
        DosVmDbcs::rasterize = DosGlyph;
    }
    return true;
}
}
