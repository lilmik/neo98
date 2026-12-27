// SPDX-License-Identifier: GPL-2.0-or-later
// Test against the user's own Windows 98 SE files. No system data is bundled.
#include "../tools/host_windows_data.h"
#include "../src/dialog_template.h"
#include "../src/win98_ansi.h"
#include "../src/win98_draw_text.h"
#include "../src/win98_draw_caption.h"
#include "../src/win98_compare_string_general.h"
#include "../src/win98_sort_order.h"
#include "../src/win98_atoms.h"
#include "../tools/host_chinese_font.h"
#include "../src/gdi_font_catalog.h"
#include <array>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
struct Guest : Win98Nls::Environment
{
    using U = unsigned;
    unsigned char mem[4096]{};
    U error = 0;
    U Ansi() override { return 936; }
    U Oem() override { return 936; }
    const Win98Nls::Table *CodePage(U p) override { return p == 936 ? &Win98Ansi::dbcs : nullptr; }
    void Error(U n) override { error = n; }
    void Unsupported(const char *) override { assert(false); }
    bool Read(U address, void *p, U size) override
    {
        assert(address <= sizeof mem && size <= sizeof mem - address);
        std::memcpy(p, mem + address, size);
        return true;
    }
    bool Write(U address, const void *p, U size) override
    {
        assert(address <= sizeof mem && size <= sizeof mem - address);
        std::memcpy(mem + address, p, size);
        return true;
    }
    U Resize(U, U, U) override { assert(false); return 0; }
    bool Free(U, U) override { assert(false); return false; }
    int Compare(U, U, U, U) override { assert(false); return 0; }
    U call(U ordinal, std::array<U, 8> a) { error = 0; return Win98Nls::Call(*this, ordinal, a.data()); }
    Win98SortOrder::Order order;
    bool Aborted() const { return false; }
    const Win98Nls::Table *DbcsTable(U) { return &Win98Ansi::dbcs; }
    U Read8(U p) { assert(p < sizeof mem); return mem[p]; }
    U Weight(U, U c) { return order.Weight(c); }
    U Expansion(U, U, U) { assert(false); return 0; }
};
struct Atoms : Win98Atoms::Environment {
    unsigned char mem[65536]{};
    unsigned next = 128;
    Atoms() : Environment(mem, OriginalAtomUpper) {}
    unsigned Allocate(unsigned, unsigned size) override {
        unsigned p = next;
        next += (size + 3) & ~3u;
        return p;
    }
    void Free(unsigned) override {}
    bool Valid(unsigned p) const override { return p >= 128 && p < next; }
};
int main(int argc, char **argv) {
    using HostWindowsData::Bytes;
    if (argc != 2) return 2;
    auto read = [&](const char *path, Bytes &out) {
        std::string rel(path + 3);
        for (char &c : rel) if (c == '\\') c = '/';
        std::ifstream in(std::filesystem::path(argv[1]) / rel, std::ios::binary);
        if (!in) return false;
        out.assign(std::istreambuf_iterator<char>(in), {});
        return true;
    };
    std::string error;
    if (!HostWindowsData::Load(read, error)) { std::cerr << error << '\n'; return 1; }
    const auto &cp = Win98Ansi::dbcs;
    assert(cp.Valid() && cp.Multibyte() && cp.Wide(0xd6d0) == 0x4e2d && cp.Narrow(0x6587) == 0xcec4);
    assert(!strcmp(Win98UserResources::DialogLabels[2], "\xca\xc7(&Y)"));
    assert(!strcmp(Win98UserResources::DialogLabels[3], "\xb7\xf1(&N)"));
    struct Width {
        int Extent(const char *, unsigned n) { return int(n) * 6; }
    } width;
    const char words[] = "ab\xd6\xd0\xce\xc4\x81\x5c";
    assert(Win98DrawText::Word(words,0,8,0x10) == 2);
    assert(Win98DrawText::Word(words,2,8,0x10) == 4);
    assert(Win98DrawText::Word(words,0,8,0x80010) == 8);
    assert(Win98DrawText::Word("&\xd6\xd0",0,3,0x10) == 3);
    Win98DrawText::State line{};
    line.width = 2;
    assert(Win98DrawText::Fit(width,line,words+2,6,0x2010) == 2);
    assert(Win98DrawText::Fit(width,line,"&\xd6\xd0",3,0x2010) == 3);
    for (int pixels = 1; pixels < 48; ++pixels) {
        char label[16];
        memcpy(label,words,sizeof words);
        unsigned length = 8;
        assert(Win98Caption::EndEllipsis(width,label,length,sizeof label,pixels,0));
        assert(length >= 4 && !strcmp(label + length - 3,"..."));
        assert(Win98Ansi::Boundary(words,8,length-3) == length-3);
    }
    std::cout << "Chinese message labels, word wrapping, accelerators and ellipses OK\n";
    const unsigned char menu[] = {0xd6, 0xd0, 0xce, 0xc4, '(', '&', 'G', ')', 0, 0x81};
    unsigned cursor = 0;
    for (unsigned wc : {0x4e2du, 0x6587u, 40u, 38u, 71u, 41u, 0u})
        assert(Win98Ansi::TemplateCharacter(menu, sizeof menu, cursor) == wc);
    assert(cursor == 9);
    (void)Win98Ansi::TemplateCharacter(menu, sizeof menu, cursor);
    assert(cursor == sizeof menu);
    unsigned mapped = 0;
    for (unsigned lead = 0x81; lead <= 0xfe; ++lead) {
        assert(cp.Lead(lead));
        for (unsigned trail = 0x40; trail <= 0xfe; ++trail) {
            unsigned value = (lead << 8) | trail;
            unsigned wc = cp.Wide(value);
            if (wc != '?' && wc && cp.Narrow(wc) == value) ++mapped;
        }
    }
    assert(mapped >= 21000);
    bool locale = false;
    for (const auto &record : OriginalLocaleData) if (record.locale == 0x804) {
        for (unsigned j = 0; j < std::size(OriginalLocaleTypes); ++j) {
            auto type = OriginalLocaleTypes[j];
            if (type == 0x1004) assert(!std::strcmp(record.values[j], "936"));
            if (type == 42) { assert(!std::strcmp(record.values[j], "\xd0\xc7\xc6\xda\xd2\xbb")); locale = true; }
        }
    }
    assert(locale);
    assert(OriginalGdiCharsetInfo[1][4] == 936 && OriginalGdiAnsiCharset[65] == 'A');
    assert(Win98GdiPalette::DefaultColors[1] == 0x80);
    assert(Win98UserResources::StripIndex(1, 0) == 0);
    Atoms atoms;
    auto atom = [&](const char *s) {
        return Win98Atoms::Search(atoms, reinterpret_cast<const unsigned char *>(s), 1);
    };
    assert(atom("\x81\x41" "a") == atom("\x81\x41" "A"));
    assert(atom("\x81\x41") != atom("\x81\x61"));
    Guest g;
    assert(g.order.Load(&cp, 0x804));
    std::memcpy(g.mem + 512, "\xb0\xb2" "ab", 5); // 安ab
    std::memcpy(g.mem + 544, "\xd6\xd0" "AB", 5); // 中AB
    std::memcpy(g.mem + 576, "\xb0\xb2" "AB", 5);
    using Win98CompareString::General;
    assert(General(g, 0, 0, 512, 2, 544, 2) == 1);
    assert(General(g, 0, 0, 544, ~0u, 512, ~0u) == 3);
    assert(General(g, 0, 0, 512, 2, 576, 2) == 2);
    assert(General(g, 0, 1, 512, ~0u, 576, ~0u) == 2);
    assert(General(g, 0, 0, 512, 4, 576, 4) != 2);
    const unsigned char sample[] = {'A',0xd6,0xd0,0xce,0xc4,'9','8',0};
    const char16_t wide[] = u"A中文98";
    g.Write(32, sample, sizeof sample);
    assert(g.call(318, {0, 128}) && g.Word(128) == 2 && g.mem[134] == 0x81 && g.mem[135] == 0xfe);
    assert(g.call(537, {0xd6}) && g.call(538, {936,0xfe}) && !g.call(537, {0x80}));
    assert(g.call(594, {0, 0, 32, ~0u, 0, 0}) == 6);
    assert(g.call(594, {1, 0, 32, ~0u, 64, 6}) == 6 && !std::memcmp(g.mem + 64, wide, sizeof wide));
    assert(g.call(811, {936, 0, 64, ~0u, 0, 0}) == 8);
    assert(g.call(811, {0, 0x400, 64, ~0u, 96, 8, 0, 164}) == 8 && !g.Word(164));
    assert(!std::memcmp(g.mem + 96, sample, sizeof sample));
    g.mem[97] = 0xef;
    assert(!g.call(811, {0, 0, 64, 2, 96, 2}) && g.error == 122 && g.mem[97] == 0xef);
    assert(!g.call(594, {0, 8, 33, 1, 64, 1}) && g.error == 1113);
    assert(!g.call(594, {0, 0, 32, 5, 64, 2}) && g.error == 122);
    g.mem[200]=0; g.mem[201]=0xd8;
    assert(g.call(811, {0, 0x400, 200, 1, 96, 2, 33, 164}) == 2 && g.Word(164) == 1);
    assert(!std::memcmp(g.mem + 96, sample + 1, 2));
    Bytes dialog(13,0);
    dialog.insert(dialog.end(),{0,0,0xd6,0xd0,0xce,0xc4,0});
    auto converted = HostWindowsData::dialog(dialog);
    DialogResource::Template parsed;
    assert(parsed.Parse(converted.data(), unsigned(converted.size())));
    assert(!std::strcmp(parsed.title,"\xd6\xd0\xce\xc4"));
    std::cout << "CN locale, CP936, DBCS conversion, dialog and buffer checks PASS. "
              << mapped << " two-byte round trips.\n";
    if (!HostChineseFont::Load(read, error)) { std::cerr << error << '\n'; return 1; }
    Bytes fontFile;
    assert(read("C:\\WINDOWS\\FONTS\\SSERIFE.FON", fontFile));
    assert(GdiFonts::InstallFontFile("SSERIFE.FON", fontFile.data(), unsigned(fontFile.size())));
    std::array<unsigned char, 544 * 128> pixels;
    pixels.fill(255);
    DibEng::Bitmap bitmap{pixels.data(), 544, 128, 544, 8};
    DibText::DrawMode mode;
    mode.foreground = 0; mode.background = 255;
    const DibText::Rect clip = {0, 0, 544, 128};
    std::string text;
    for (unsigned ch : u"开始  文件(F)  编辑(E)  中文 Windows 98")
        if (ch) HostWindowsData::appendAnsi(text, cp.Narrow(ch));
    const auto *bytes = reinterpret_cast<const unsigned char *>(text.c_str());
    unsigned y = 2;
    for (unsigned i = 0; i < GdiFonts::Count() && y < 105; ++i) {
        auto &font = GdiFonts::At(i)->font;
        unsigned extent = DibText::ExtTextOut(nullptr, 0, 0, {}, bytes, -4, font, mode);
        assert((extent & 65535) == font.Height() * 2);
        const short dx[4]{7, 8, 8, 8};
        unsigned adjusted = DibText::ExtTextOut(nullptr, 0, 0, {}, bytes, -4, font, mode, dx);
        if (font.Height() <= 16) assert((adjusted & 65535) == 31);
        assert(!DibText::ExtTextOut(&bitmap, 2, y, clip, bytes, int(text.size()), font, mode));
        unsigned ink = 0;
        for (unsigned row = y; row < std::min(128u, y + font.Height()); ++row)
            for (unsigned col = 2; col < 2 + font.Height(); ++col)
                ink += pixels[row * 544 + col] == 0;
        assert(ink > 4 && ink < font.Height() * font.Height());
        y += font.Height() + 4;
    }
    assert(y > 10);
    std::ofstream preview("build/check/chinese.pgm", std::ios::binary);
    preview << "P5\n544 128\n255\n";
    preview.write(reinterpret_cast<const char *>(pixels.data()), pixels.size());
    GdiFonts::Reset();
    std::cout << "SimSun mixed raster rendering and text measurement PASS\n";
}
