// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../src/dib_dbcs.h"
#include "../src/win98_ansi.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

// Use the installed SimSun or MingLiU. At Windows UI sizes prefer the hand-drawn
// monochrome strikes from the font's EBLC/EBDT tables over scaled outlines.
namespace HostChineseFont {
struct Face {
    FT_Library library = nullptr;
    FT_Face face = nullptr;
    std::vector<unsigned char> bytes;
    unsigned height = 0;
    std::mutex guard;
    struct Entry { unsigned key = 0; DibDbcs::Glyph glyph{}; };
    Entry cache[512];
    void Reset() {
        DibDbcs::rasterize = nullptr;
        if (face) FT_Done_Face(face);
        if (library) FT_Done_FreeType(library);
        library = nullptr; face = nullptr; height = 0;
        bytes.clear();
        for (auto &entry : cache) entry.key = 0;
    }
    ~Face() { Reset(); }
};
inline Face &Font() { static Face font; return font; }
inline bool Glyph(unsigned unicode, unsigned pixels, DibDbcs::Glyph &out) {
    Face &font = Font();
    std::lock_guard<std::mutex> lock(font.guard);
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
    if (y0 < 0 || y0 + int(bitmap.rows) > int(pixels)) y0 = (int(pixels) - int(bitmap.rows)) / 2;
    out = {};
    for (unsigned y = 0; y < bitmap.rows; ++y) {
        const auto *line = bitmap.buffer + ptrdiff_t(y) * bitmap.pitch;
        if (unsigned(y0 + int(y)) >= pixels) continue;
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
template<class Read> bool Load(Read read, std::string &error) {
    Face &font = Font();
    font.Reset();
    if (!Win98Ansi::Active()) return true;
    const bool taiwan = Win98Ansi::chinesePage == 950;
    const bool found = taiwan ? read("C:\\WINDOWS\\FONTS\\MINGLIU.TTC", font.bytes)
                              : read("C:\\WINDOWS\\FONTS\\SIMSUN.TTF", font.bytes) ||
                                read("C:\\WINDOWS\\FONTS\\SIMSUN.TTC", font.bytes);
    if (!found ||
        FT_Init_FreeType(&font.library) ||
        FT_New_Memory_Face(font.library, font.bytes.data(), font.bytes.size(), 0, &font.face) ||
        FT_Select_Charmap(font.face, FT_ENCODING_UNICODE)) {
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
    return true;
}
}
