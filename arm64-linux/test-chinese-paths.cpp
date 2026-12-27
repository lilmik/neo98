// SPDX-License-Identifier: GPL-2.0-or-later
#include "../tools/host_volume.h"
#include "../src/files.h"
#include "../src/registry.h"
#include "../src/text_edit.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <memory>
#include <filesystem>

static unsigned seconds;
static Files::TimeStamp clock_value()
{
    return {(46u << 9) | (12u << 5) | 28, (10u << 11) | (18u << 5) | seconds, 0};
}

static void editing()
{
    TextEdit edit;
    int widths[256];
    for (auto &w : widths) w = 7;
    edit.Reset("A\xd6\xd0\xce\xc4" "B");
    edit.Metrics(widths, 16, 200, 100);
    edit.SetSelection(5, 5);
    assert(edit.CursorX() == 39);
    edit.Move(TextEdit::Left);
    assert(edit.Cursor() == 3 && edit.CursorX() == 23);
    assert(edit.Erase(false) && !std::strcmp(edit.Data(),"A\xce\xc4" "B"));
    assert(edit.Undo() && edit.Length() == 6);
    edit.SetSelection(2, 4);
    assert(edit.SelectionStart() == 1 && edit.SelectionEnd() == 3);
    assert(edit.Insert("\x81\x5c",2));
    edit.Move(TextEdit::Right);
    assert(edit.Cursor() == 5);
    edit.SetLimit(4);
    edit.Reset("A\xd6\xd0\xce\xc4");
    assert(edit.Length() == 3 && !std::strcmp(edit.Data(),"A\xd6\xd0"));
}

int main(int argc, char **argv) {
    assert(argc == 3);
    std::ifstream stream(std::string(argv[1]) + "/WINDOWS/SYSTEM/CP_936.NLS", std::ios::binary);
    std::vector<unsigned char> bytes(std::istreambuf_iterator<char>(stream), {});
    Win98Ansi::dbcs = {bytes.data(), unsigned(bytes.size())};
    assert(Win98Ansi::dbcs.Valid());
    editing();
    Files::SetClock(clock_value);
    // GBK 815C contains the Windows directory separator. 817C contains
    // a reserved pipe. 8141 and 8161 differ only by an ASCII case bit.
    assert(HostVolume::ToGuest(u8"乗亅丄乤") == "\x81\x5c\x81\x7c\x81\x41\x81\x61");
    assert(!HostVolume::Same("\x81\x41", "\x81\x61"));
    assert(HostVolume::ToHost(HostVolume::ToGuest(u8"中文文档")) == u8"中文文档");
    const std::string dir = "C:\\" + HostVolume::ToGuest(u8"开始菜单乗");
    const std::string path = dir + "\\" + HostVolume::ToGuest(u8"测试亅丄乤.txt");
    const auto root = std::filesystem::path(argv[2]);
    char alias[13];
    Win98ShortAlias::Candidate(HostVolume::ToGuest(u8"中文文档测试.txt").c_str(), 10, alias);
    assert(HostVolume::ToHost(alias) == u8"中文~10.TXT");
    for (int run = 0; run < 2; ++run) {
        Volume::Clear();
        HostVolume::Drive c;
        assert(c.Open(argv[2], true, "NEO98"));
        Volume::Mount('C', &c, Volume::Fixed, true);
        auto store = std::make_unique<Files::Store>();
        Files::Session session(*store);
        char canonical[260]{};
        assert(!session.FullPath(path.c_str(), canonical) && canonical == path);
        assert(!session.FullPath((dir + "\\..\\xyz").c_str(), canonical) && !std::strcmp(canonical,"C:\\xyz"));
        if (!run) assert(!store->MakeDirectory(dir.c_str()));
        unsigned handle = 0, status = 0, done = 0;
        assert(!session.Open(path.c_str(), 3, 0, run ? 3 : 2, 0, handle, status));
        if (!run) {
            // A second write on the same handle must refresh the FAT
            // timestamp even with the archive bit already present.
            for (unsigned index = 0; index < 2; ++index) {
                seconds = index * 5;
                assert(!session.Write(handle, &"OK"[index], 1, done) && done == 1);
                Volume::Entry entry{};
                assert(c.Find(path.c_str(), entry));
                assert((entry.attributes & 32) && entry.size == index + 1);
                assert(entry.times[2].date == clock_value().date && entry.times[2].time == clock_value().time);
            }
        }
        else {
            char buf[2];
            assert(!session.Read(handle, buf, 2, done) && done == 2 && !std::memcmp(buf, "OK", 2));
        }
        session.Close(handle);
        assert(std::filesystem::file_size(root / u8"开始菜单乗" / u8"测试亅丄乤.txt") == 2);
        Volume::Clear();
    }
    auto registry = std::make_unique<Registry::Store>();
    bool created = false;
    unsigned value = 0, parent = 0;
    assert(!registry->Open(registry->roots[2], dir.c_str() + 3, true, parent, created) && created);
    assert(!registry->Open(registry->roots[2], path.c_str() + 3, true, value, created) && created);
    assert(registry->nodes[value].parent == parent);
    assert(!std::strcmp(registry->nodes[parent].name, dir.c_str() + 3));
    puts("CP936 edits, DOS paths, short names, host files, write times, remount and registry PASS");
}
