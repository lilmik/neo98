// SPDX-License-Identifier: GPL-2.0-or-later
#include "../ElementalShortcut.h"
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

static std::string read(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

static void write(const fs::path &path, const std::string &bytes) {
    std::ofstream(path, std::ios::binary) << bytes;
}

static std::string hex(std::string_view text) {
    std::string bytes;
    for (size_t i = 0; i < text.size(); i += 2)
        bytes += char(std::stoul(std::string(text.substr(i, 2)), nullptr, 16));
    return bytes;
}

// Exact bytes from ios/game_shortcuts.py::game_link('Elemarts','FT.exe',6,'D',arguments='setup').
static const auto expected = hex(
    "4c0000000114020000000000c0000000000000463700000020000000000000000000000000000000000000000000000000000000000000000000000001000000000000000000000000000000"
    "5d0014001f0fe04fd020ea3a6910a2d808002b30309d190023443a5c000000000000000000000000000000000000001800310000000000000000001080456c656d617274730000160032000600000000000000208046542e65786500000000"
    "410000001c000000010000001c0000002d00000000000000400000001100000003000000000000001000000000443a5c456c656d617274735c46542e6578650000060046542e6578650b00443a5c456c656d617274730500736574757000000000");

int main() {
    auto pattern = (fs::temp_directory_path() / "neo98-shortcut.XXXXXX").string();
    auto temporary = mkdtemp(pattern.data());
    assert(temporary);
    const fs::path root(temporary), c = root / "C", d = root / "D";
    const auto games = c / "WINDOWS/Desktop/游戏", game = d / "Elemarts";
    const auto original = games / "魔法少年.lnk", setup = games / "魔法少年设置.lnk";
    const auto pif = games / "魔法少年设置.pif";
    auto ensure = [&]() { return N98Drives::EnsureElementalShortcut(c.c_str()); };
    assert(!N98Drives::EnsureElementalShortcut(nullptr));
    assert(!ensure());
    fs::create_directories(games);
    fs::create_directories(game);
    for (const char *name : {"FT.exe", "Arts.dat", "game00.dat", "game01.dat"})
        write(game / name, "123456");
    assert(!ensure());
    auto entry = expected;
    entry[20] = 0x17; // HasArguments clear.
    entry.erase(entry.size() - 11, 7);
    write(original, entry);
    fs::remove(game / "game01.dat");
    assert(!ensure() && !fs::exists(setup));
    write(game / "game01.dat", "123456");
    assert(ensure());
    assert(read(setup) == expected);
    assert(read(original) == entry);
    assert(ensure());
    const auto time = fs::last_write_time(setup);
    assert(ensure() && fs::last_write_time(setup) == time);
    auto resolved = expected;
    resolved[29] = 9; // Explorer writes target times and expands the volume label.
    const size_t info = 78 + 93;
    for (size_t offset : {0, 16, 24}) ++resolved[info + offset];
    ++resolved[info + 28];
    resolved.insert(info + 44, "D");
    resolved.replace(info + 46, 18, R"(D:\ELEMARTS\FT.EXE)");
    write(setup, resolved);
    assert(ensure() && read(setup) == resolved);
    auto wrong = resolved;
    wrong[info + 46] = 'E';
    write(setup, wrong);
    assert(!ensure() && read(setup) == wrong);
    wrong = resolved;
    wrong[wrong.size() - 5] = 'X';
    write(setup, wrong);
    assert(!ensure() && read(setup) == wrong);
    wrong = resolved;
    wrong[info + 3] = char(0xff);
    write(setup, wrong);
    assert(!ensure() && read(setup) == wrong);
    write(setup, "user entry");
    assert(!ensure() && read(setup) == "user entry");
    fs::remove(setup);

    write(pif, "user PIF");
    assert(!ensure() && read(pif) == "user PIF");
    fs::remove(pif);
    const auto outside = root / "outside";
    write(outside, "outside");
    fs::create_symlink(outside, setup);
    assert(!ensure() && fs::is_symlink(setup) && read(outside) == "outside");
    fs::remove(setup);
    fs::remove(original);
    fs::create_symlink(outside, original);
    assert(!ensure());
    fs::remove(original);
    write(original, "not a link");
    assert(!ensure());
    write(original, entry);

    fs::rename(game / "FT.exe", game / "backup");
    fs::create_symlink(game / "backup", game / "FT.exe");
    assert(!ensure());
    fs::remove(game / "FT.exe");
    fs::rename(game / "backup", game / "FT.exe");
    fs::rename(game, d / "backup");
    fs::create_directory_symlink(d / "backup", game);
    assert(!ensure());
    fs::remove(game);
    fs::rename(d / "backup", game);

    fs::rename(games, games.parent_path() / "other");
    fs::create_directory_symlink(games.parent_path() / "other", games);
    assert(!ensure());
    fs::remove(games);
    fs::rename(games.parent_path() / "other", games);

    fs::rename(d, root / "otherD");
    fs::create_directory_symlink(root / "otherD", d);
    assert(!ensure());
    fs::remove(d);
    fs::rename(root / "otherD", d);

    // Legacy game imports on C use C in all three link path fields.
    fs::rename(game, c / "Elemarts");
    auto legacy = expected;
    for (size_t i = 0; i + 1 < legacy.size(); ++i)
        if (legacy[i] == 'D' && legacy[i + 1] == ':') legacy[i] = 'C';
    auto legacy_entry = legacy;
    legacy_entry[20] = 0x17;
    legacy_entry.erase(legacy_entry.size() - 11, 7);
    write(original, legacy_entry);
    assert(ensure() && read(setup) == legacy);
    fs::remove_all(root);
}
