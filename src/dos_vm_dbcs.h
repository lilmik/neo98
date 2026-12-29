// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "dib_dbcs.h"
#include "win98_ansi.h"

// DOS video memory interleaves character and attribute bytes. Draw plain
// ASCII and confirmed DBCS pairs on one grid. Keep VGA symbols and rules.
namespace DosVmDbcs
{
// An optional DOS face. Missing glyphs use the Windows face.
inline DibDbcs::Rasterize rasterize = nullptr;
inline constexpr unsigned Palette[16] = {
    0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
    0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff};

inline bool Enabled() { return Win98Ansi::Active() && DibDbcs::rasterize; }

// A sequence of DOS box-drawing characters can also be valid GBK. Keep
// horizontal rules, repeated block fills and vertical borders intact.
inline bool Border(const unsigned short *cells, unsigned at, unsigned columns, unsigned count)
{
    const unsigned c = cells[at] & 255;
    if (c < 0xb0 || c > 0xdf) return false;
    auto same = [&](unsigned i) { return (cells[i] & 255) == c; };
    if ((c == 0xb3 || c == 0xba) && at >= columns && at + columns < count &&
        same(at - columns) && same(at + columns)) return true;
    if (c != 0xc4 && c != 0xcd && c != 0xdb && c != 0xdc && c != 0xdf && c > 0xb2) return false;
    const unsigned col = at % columns;
    return (col >= 2 && same(at - 1) && same(at - 2)) ||
           (col && col + 1 < columns && same(at - 1) && same(at + 1)) ||
           (col + 2 < columns && same(at + 1) && same(at + 2));
}

inline void Draw(const unsigned short *cells, unsigned columns, unsigned rows,
                 unsigned *pixels, unsigned width, unsigned height, unsigned cursor = ~0u)
{
    if (!Enabled() || !cells || !pixels || columns < 2 || !rows || width < columns || height < rows ||
        columns > 80 * 60 / rows) return;
    const unsigned count = columns * rows;
    // Match the inverse nearest-neighbour projection in DosVmScale, even
    // when the display is not an integer multiple of the DOS grid.
    auto left = [&](unsigned col) { return (col * width + columns - 1) / columns; };
    auto top = [&](unsigned row) { return (row * height + rows - 1) / rows; };
    // One em per screen. Rounding the width for each individual glyph
    // would alternate 20 and 21 pixels across an 820-pixel, 80-column row.
    unsigned size = 2 * (width / columns);
    if (size > height / rows) size = height / rows;
    if (size > DibDbcs::Limit) size = DibDbcs::Limit;
    for (unsigned i = 0; i < count; ++i)
    {
        unsigned unicode = cells[i] & 255;
        const bool wide = unicode >= 0x80;
        if (wide)
        {
            if (i + 1 >= count || (cells[i] >> 8) != (cells[i + 1] >> 8)) continue;
            const unsigned char pair[] = {(unsigned char)cells[i], (unsigned char)cells[i + 1]};
            if (!Win98Ansi::Pair(pair, 2) || Border(cells, i, columns, count) ||
                Border(cells, i + 1, columns, count)) continue;
            unicode = Win98Ansi::dbcs.Wide(Win98Ansi::Code(pair));
            if (unicode < 0x80 || unicode == 0xfffd || unicode == 0xffff) continue;
        }
        else if (!rasterize || unicode <= 0x20 || unicode >= 0x7f || size < 2) continue;
        const unsigned col = i % columns;
        const unsigned cw = left(col + 1) - left(col);
        const unsigned w = !wide ? cw : cw + (col + 1 == columns ? left(1) : left(col + 2) - left(col + 1));
        const unsigned advance = wide ? size : (size + 1) / 2;
        DibDbcs::Glyph glyph;
        if (!(rasterize && rasterize(unicode, size, glyph)) &&
            !(wide && DibDbcs::rasterize(unicode, size, glyph)))
        {
            if (wide) ++i;
            continue;
        }
        const unsigned attr = cells[i] >> 8, fg = Palette[attr & 15], bg = Palette[(attr >> 4) & 7];
        // COMMAND.COM can wrap a long name between the two bytes. Project
        // each half separately so it never spills off the right edge.
        for (unsigned half = 0; half < (wide ? 2u : 1u); ++half)
        {
            const unsigned c = (i + half) % columns, r = (i + half) / columns;
            const unsigned x0 = left(c), y0 = top(r), x1 = left(c + 1), y1 = top(r + 1);
            for (unsigned y = y0; y < y1; ++y)
            {
                unsigned *out = pixels + y * width;
                // On the raw VGA path the core has already blinked the
                // cursor into this cell. Preserve its solid scan lines.
                if (i + half == cursor)
                {
                    unsigned x = x0;
                    while (x < x1 && (out[x] & 0xffffff) == fg) ++x;
                    if (x == x1) continue;
                }
                const unsigned gy = y - y0 - (y1 - y0 - size) / 2;
                for (unsigned x = x0; x < x1; ++x)
                {
                    const unsigned gx = x - x0 + (half ? cw : 0) - (w - advance) / 2;
                    out[x] = gx < advance && gy < size && glyph.Ink(gx, gy) ? fg : bg;
                }
            }
        }
        if (wide) ++i;
    }
}
}
