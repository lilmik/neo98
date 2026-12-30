// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace N98Drives {
namespace ElementalShortcutDetail {
struct File {
    int fd;
    explicit File(int value) : fd(value) {}
    ~File() { if (fd >= 0) close(fd); }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
};

inline int Directory(int parent, const char *name) {
    return openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
}

inline bool Regular(int parent, const char *name, struct stat &info) {
    return fstatat(parent, name, &info, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(info.st_mode);
}

inline void U16(std::string &out, uint16_t value) {
    out += char(value);
    out += char(value >> 8);
}

inline void U32(std::string &out, uint32_t value) {
    U16(out, uint16_t(value));
    U16(out, uint16_t(value >> 16));
}

inline void Field(std::string &out, const std::string &value) {
    U16(out, uint16_t(value.size()));
    out += value;
}

// Match ios/game_shortcuts.py's ANSI Win98 ShellLink and cross-volume PIDL.
inline std::string Build(char drive, uint32_t size) {
    std::string folder(1, drive);
    folder += ":\\Elemarts";
    const auto target = folder + "\\FT.exe";

    std::string out;
    U32(out, 0x4c);
    out.append("\x01\x14\x02\0\0\0\0\0\xc0\0\0\0\0\0\0\x46", 16);
    U32(out, 0x37); // ID list, LinkInfo, description, working directory, arguments.
    U32(out, 0x20);
    out.append(32, '\0'); // Times, size, icon.
    U32(out, 1); // SW_SHOWNORMAL
    out.append(12, '\0'); // Hotkey and reserved.

    std::string ids;
    // Each PIDL item size includes its size prefix, unlike StringData.
    U16(ids, 20);
    ids.append("\x1f\x0f\xe0\x4f\xd0\x20\xea\x3a\x69\x10\xa2\xd8\x08\0\x2b\x30\x30\x9d", 18);
    std::string disk = "\x23";
    disk += drive;
    disk.append(":\\\0", 3);
    disk.append(18, '\0');
    U16(ids, uint16_t(disk.size() + 2));
    ids += disk;
    auto item = [&](uint16_t type, uint32_t length, uint16_t attrs, std::string_view name) {
        U16(ids, uint16_t(16 + name.size()));
        U16(ids, type);
        U32(ids, length);
        U32(ids, 0);
        U16(ids, attrs);
        ids += name;
        ids.append(2, '\0');
    };
    item(0x31, 0, 0x8010, "Elemarts");
    item(0x32, size, 0x8020, "FT.exe");
    U16(ids, 0);
    Field(out, ids);

    // LinkInfo with a fixed-volume ID, absolute local path and empty suffix.
    U32(out, uint32_t(47 + target.size()));
    U32(out, 28);
    U32(out, 1);
    U32(out, 28);
    U32(out, 45);
    U32(out, 0);
    U32(out, uint32_t(46 + target.size()));
    U32(out, 17);
    U32(out, 3);
    U32(out, 0);
    U32(out, 16);
    out += '\0';
    out += target;
    out.append(2, '\0');
    Field(out, "FT.exe");
    Field(out, folder);
    Field(out, "setup");
    U32(out, 0);
    return out;
}

inline std::string ReadLink(int parent, const char *name) {
    File file(openat(parent, name, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC));
    struct stat info{};
    if (file.fd < 0 || fstat(file.fd, &info) || !S_ISREG(info.st_mode) ||
        info.st_size <= 0 || info.st_size > 65536) return {};
    std::string bytes(size_t(info.st_size), '\0');
    size_t offset = 0;
    while (offset < bytes.size()) {
        auto count = read(file.fd, bytes.data() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return {};
        offset += size_t(count);
    }
    return bytes;
}

inline bool GameSize(int volume, uint32_t &size) {
    File game(Directory(volume, "Elemarts"));
    if (game.fd < 0) return false;
    struct stat info{};
    if (!Regular(game.fd, "FT.exe", info) || info.st_size < 0 ||
        uint64_t(info.st_size) > UINT32_MAX) return false;
    size = uint32_t(info.st_size);
    for (const char *name : {"Arts.dat", "game00.dat", "game01.dat"})
        if (!Regular(game.fd, name, info)) return false;
    return true;
}

inline bool WriteAll(int file, const std::string &bytes) {
    size_t offset = 0;
    while (offset < bytes.size()) {
        auto count = write(file, bytes.data() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        offset += size_t(count);
    }
    return true;
}

inline bool Publish(int games, const char *name, const std::string &bytes) {
    // Before the guest mounts the drive, exclusively create the single small
    // file. Some Android app data directories do not allow hard links.
    int fd = openat(games, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return errno == EEXIST && ReadLink(games, name) == bytes;
    struct stat opened{}, current{};
    const bool created = fstat(fd, &opened) == 0;
    const bool written = created && WriteAll(fd, bytes) && fsync(fd) == 0;
    if (close(fd) == 0 && written) return true;
    if (created && Regular(games, name, current) &&
        current.st_dev == opened.st_dev && current.st_ino == opened.st_ino) {
        unlinkat(games, name, 0);
    }
    return false;
}

inline bool Matches(const std::string &link, const std::string &expected) {
    if (link == expected) return true;
    // Win98 can update the target times, file size and volume information
    // when resolving the link. Keep its original PIDL, target and arguments.
    constexpr size_t header = 76;
    auto word = [](const std::string &s, size_t at) {
        return unsigned(uint8_t(s[at])) | (unsigned(uint8_t(s[at + 1])) << 8);
    };
    if (link.size() < header + 2 || link.compare(0, 24, expected, 0, 24)) return false;
    const size_t info = header + 2 + word(expected, header);
    if (link.size() < info + 28 || link.compare(header, info - header, expected, header, info - header))
        return false;
    auto dword = [&](size_t at) { return word(link, at) | (word(link, at + 2) << 16); };
    size_t length = dword(info), offset = dword(info + 16);
    if (length < 28 || length > link.size() - info || offset < 28 || offset >= length) return false;
    const auto target = expected.substr(info + 45, 19); // D:\\Elemarts\\FT.exe and NUL.
    if (length - offset < target.size()) return false;
    for (size_t i = 0; i < target.size(); ++i) {
        auto fold = [](char c) { return 'A' <= c && c <= 'Z' ? c + 32 : int(c); };
        if (fold(link[info + offset + i]) != fold(target[i])) return false;
    }
    return link.substr(info + length) == expected.substr(info + word(expected, info));
}

inline bool Unavailable(const char *stage) {
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "Neo98Library", "Optional shortcut unavailable (%s)", stage);
#else
    (void)stage;
#endif
    return false;
}
} // namespace ElementalShortcutDetail

inline bool EnsureElementalShortcut(const char *drive) {
    namespace fs = std::filesystem;
    using namespace ElementalShortcutDetail;
    if (!drive || !*drive) return false;
    try {
        fs::path c(drive);
        if (!c.has_filename()) c = c.parent_path();
        if (c.filename() != "C") return false;
        const auto parent = c.has_parent_path() ? c.parent_path() : fs::path(".");
        File machine(Directory(AT_FDCWD, parent.c_str()));
        if (machine.fd < 0) return false;
        File system(Directory(machine.fd, "C"));
        if (system.fd < 0) return false;
        File windows(Directory(system.fd, "WINDOWS"));
        if (windows.fd < 0) return false;
        File desktop(Directory(windows.fd, "Desktop"));
        if (desktop.fd < 0) return false;
        File games(Directory(desktop.fd, "游戏"));
        if (games.fd < 0) return Unavailable("games folder");
        const auto original = ReadLink(games.fd, "魔法少年.lnk");
        if (original.size() < 76 || original.compare(0, 20, Build('D', 0), 0, 20) != 0)
            return Unavailable("original link");

        uint32_t size = 0;
        File data(Directory(machine.fd, "D"));
        char volume = 'D';
        if (data.fd < 0 || !GameSize(data.fd, size)) {
            volume = 'C';
            if (!GameSize(system.fd, size)) return Unavailable("data");
        }
        auto lower = original;
        for (auto &ch : lower)
            if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        std::string target(1, volume + ('a' - 'A'));
        target.append(":\\elemarts\\ft.exe\0", 18);
        if (lower.find(target) == std::string::npos) return Unavailable("target");

        const auto bytes = Build(volume, size);
        const char *name = "魔法少年设置.lnk";
        struct stat info{};
        if (fstatat(games.fd, name, &info, AT_SYMLINK_NOFOLLOW) == 0)
            return (S_ISREG(info.st_mode) && Matches(ReadLink(games.fd, name), bytes)) ||
                   Unavailable("existing entry");
        if (errno != ENOENT) return false;
        if (fstatat(games.fd, "魔法少年设置.pif", &info, AT_SYMLINK_NOFOLLOW) == 0 || errno != ENOENT)
            return false;
        return Publish(games.fd, name, bytes) || Unavailable("create");
    } catch (...) {
        // A missing, inaccessible or unsuitable library must not disrupt boot.
        return false;
    }
}
} // namespace N98Drives
