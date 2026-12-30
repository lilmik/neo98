// SPDX-License-Identifier: GPL-2.0-or-later
// Compare the mobile and full-glyph paths in separate processes. Repeating
// a hinted measurement in the *same* driver context can change its result.
#import <Foundation/Foundation.h>
#include "Mobile.h"
#include "gdi_truetype.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <unistd.h>

namespace TT = GdiTrueType;

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc != 3 || strcmp(argv[1], "--disposable-copy") || !neo98_start(argv[2], nullptr, 1180, 820)) {
            std::fprintf(stderr, "Need a disposable Win98 installation. %s\n", neo98_error());
            return 1;
        }
        const auto start = std::chrono::steady_clock::now();
        while (!neo98_shell_ready()) {
            if (neo98_pump() != 1 || std::chrono::steady_clock::now() - start > std::chrono::seconds(35))
                return 2;
            if (auto wait = neo98_idle_wait_us(6000)) usleep(wait);
        }
        const unsigned faces = TT::FaceCount();
        if (!faces) return 3;
        for (unsigned i = 0; i < faces; ++i) {
            const auto *face = TT::FaceAt(i);
            // Share a base transform with independent style flags. Check a
            // second size on large CJK fonts, shear and scale smaller faces.
            for (int style = 0; style < 3; ++style) {
                const bool shear = face->glyphs <= 2048;
                const auto *font = style == 2 ? TT::Realize(face, 17, shear ? 9 : 0, 400, shear, false, false) :
                    TT::Realize(face, -12, 0, style ? 900 : 400, false, style, style);
                if (!font) return 4;
                std::printf("FNT %s %d", face->leaf, style);
                for (unsigned code = 0; code < 256; ++code) {
                    const auto *p = font->fnt + 148 + 6 * code;
                    std::printf(" %u", unsigned(p[0]) | unsigned(p[1]) << 8);
                }
                std::puts("");
                for (unsigned code : {0x40u, 0x4e2du, 0x6587u, 0x6e2cu, 0x8bd5u}) {
                    const unsigned index = TT::UnicodeIndex(*font, code);
                    if (!index) continue;
                    TT::GlyphImage glyph{};
                    if (!TT::IndexGlyph(*font, index, glyph)) return 5;
                    std::printf("GLYPH %s %d U+%04X %d %d %d %d %d %d ", face->leaf, style, code,
                                glyph.width, glyph.height, glyph.stride, glyph.origin_x, glyph.origin_y, glyph.advance);
                    for (int p = 0; p < glyph.height * glyph.stride; ++p)
                        std::printf("%02x", glyph.bits[p]);
                    std::puts("");
                }
            }
        }
        neo98_finish();
        return 0;
    }
}
