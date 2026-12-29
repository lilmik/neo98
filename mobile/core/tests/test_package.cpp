// SPDX-License-Identifier: GPL-2.0-or-later
#include "../Package.h"
#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <vector>
#include <zlib.h>

namespace fs = std::filesystem;
using Names = std::vector<std::string>;

// Write a small stored ZIP so the test exercises the actual minizip reader.
// No guest files, system packages or installed ZIP utilities are required.
static void fixture(const fs::path &path, const Names &names) {
    auto u16 = [](unsigned n) { return std::string{char(n), char(n >> 8)}; };
    auto u32 = [&](unsigned n) { return u16(n) + u16(n >> 16); };
    std::string central, records;
    for (auto &name : names) {
        std::string data;
        if (name == "Neo98.json") data = "{}"; // JSON codec supplied below.
        if (name == "C/WINDOWS/EXPLORER.EXE") data = std::string(300000, 'x');
        if (name == "D/GAME/SAVE.DAT") data = "xxx";
        auto crc = crc32(0, reinterpret_cast<const Bytef *>(data.data()), unsigned(data.size()));
        auto common = u16(20) + u16(0) + u16(0) + u32(0) + u32(crc) + u32(data.size()) +
                      u32(data.size()) + u16(name.size()) + u16(0);
        central += u32(0x02014b50) + u16(20) + common + std::string(10, 0) + u32(records.size()) + name;
        records += u32(0x04034b50) + common + name + data;
    }
    std::ofstream(path, std::ios::binary) << records << central << u32(0x06054b50) << u32(0)
        << u16(names.size()) << u16(names.size()) << u32(central.size()) << u32(records.size()) << u16(0);
}

// Deterministic codec callbacks let this test verify the exact bytes sent
// to the provider and force a mismatch without depending on Apple frameworks.
struct Import {
    bool cancel = false, badDigest = false, badSave = false;
    int chunks = 0;
    double progress = -1;
    N98Package *package;
    Import() {
        N98PackageHooks hooks{};
        hooks.context = this;
        hooks.cancelled = [](void *p) { return int(static_cast<Import *>(p)->cancel); };
        hooks.progress = [](void *p, double value) {
            auto &last = static_cast<Import *>(p)->progress;
            assert(value >= last && value <= 1);
            last = value;
        };
        hooks.canonical_name = [](const char *name) {
            auto key = strdup(name);
            for (auto it = key; *it; ++it) *it = char(std::tolower(static_cast<unsigned char>(*it)));
            return key;
        };
        hooks.metadata = [](void *p, const char *name, int64_t *ns, int *ro, char *digest) {
            *ns = 1234567890000000000;
            *ro = !std::strcmp(name, "C/WINDOWS/EXPLORER.EXE");
            std::memset(digest, 'a', 64);
            if (static_cast<Import *>(p)->badSave && !std::strcmp(name, "D/GAME/SAVE.DAT")) digest[0] = 'b';
            return 1;
        };
        hooks.update = [](void *p, const uint8_t *bytes, size_t count) {
            assert(count && count <= 256*1024 && std::all_of(bytes, bytes + count, [](auto c) { return c == 'x'; }));
            ++static_cast<Import *>(p)->chunks;
        };
        hooks.finish = [](void *p, uint8_t *bytes) {
            std::memset(bytes, static_cast<Import *>(p)->badDigest ? 0 : 0xaa, 32);
        };
        package = n98_package_create(&hooks);
        assert(package);
    }
    ~Import() { n98_package_close(package); }
};

int main() {
    auto pattern = (fs::temp_directory_path() / "neo98-package.XXXXXX").string();
    const auto root = mkdtemp(pattern.data());
    assert(root);
    const auto zip = fs::path(root) / "test.zip", dest = fs::path(root) / "id";
    Names names{"Neo98.json", "C/", "C/WINDOWS/", "C/WINDOWS/EXPLORER.EXE", "C/WINDOWS/SYSTEM.DAT",
                "C/WINDOWS/USER.DAT", "C/WINDOWS/FONTS/VGAFIX.FON", "C/.neo98-setup.json",
                "C/.neo98-index", "C.registry"};
    for (const char *path : {"C/../file", "C//file", "C/./dir/", "C/dir\\x", "C/dir:x", "C/windows", "D/../file"}) {
        Import job;
        fixture(zip, {"C/WINDOWS/", path});
        assert(n98_package_scan(job.package, zip.c_str()) == N98PackageUnsafe);
    }
    for (const char *path : {"E/GAME/", "D.registry", "DUMMY/secret", "D"}) {
        Import job;
        fixture(zip, {"Neo98.json", "C/", path});
        assert(n98_package_scan(job.package, zip.c_str()) == N98PackageIncompatible);
    }
    {
        Import job;
        fixture(zip, {"Neo98.json", "C/"});
        assert(n98_package_scan(job.package, zip.c_str()) == N98PackageOK);
        assert(n98_package_extract(job.package, "neo98-system", 1, 1, dest.c_str()) == N98PackageMissing);
        assert(std::string(n98_package_detail(job.package)) == "C/WINDOWS/EXPLORER.EXE");
    }
    fixture(zip, names);
    for (int run = 0; run < 3; ++run) {
        assert(!fs::exists(dest) && !fs::exists(fs::path(root) / ".import-id"));
        Import job;
        auto package = job.package;
        assert(n98_package_scan(package, zip.c_str()) == N98PackageOK);
        assert(n98_package_bytes(package) == 300000);
        size_t length = 0;
        assert(n98_package_manifest(package, &length) && length == 2);
        job.badDigest = run == 0;
        const auto result = n98_package_extract(package, "neo98-system", 1, names.size() - 1, dest.c_str());
        assert(job.chunks == 2);
        if (job.badDigest) {
            assert(result == N98PackageChecksum);
            assert(std::string(n98_package_detail(package)) == "C/WINDOWS/EXPLORER.EXE");
            continue;
        }
        assert(result == N98PackageOK && !fs::exists(dest));
        const auto stage = fs::path(n98_package_stage(package));
        assert(n98_package_journal(package) == dest / "C.registry");
        std::ofstream(stage / "Machine.json") << "{}";
        job.cancel = run == 1;
        assert(n98_package_commit(package) == (job.cancel ? N98PackageCancelled : N98PackageOK));
        if (!job.cancel) assert(job.progress == 1.0);
    }
    struct stat metadata{};
    assert(stat((dest / "C/WINDOWS/EXPLORER.EXE").c_str(), &metadata) == 0);
    assert(metadata.st_size == 300000 && metadata.st_mtime == 1234567890 && (metadata.st_mode & 0777) == 0400);
    assert(stat((dest / "C").c_str(), &metadata) == 0 && metadata.st_mtime == 1234567890);
    // Import a second system with its own D drive. A damaged save must
    // abort the whole import without changing the existing C-only system.
    const auto other = fs::path(root) / "other";
    names.insert(names.end(), {"D/", "D/.neo98-index", "D/GAME/", "D/GAME/SAVE.DAT"});
    fixture(zip, names);
    for (bool badSave : {true, false}) {
        Import job;
        job.badSave = badSave;
        assert(!fs::exists(other) && !fs::exists(fs::path(root) / ".import-other"));
        assert(n98_package_scan(job.package, zip.c_str()) == N98PackageOK);
        assert(n98_package_bytes(job.package) == 300003);
        auto result = n98_package_extract(job.package, "neo98-system", 1, names.size() - 1, other.c_str());
        assert(job.chunks == 3 && !fs::exists(other));
        if (badSave) {
            assert(result == N98PackageChecksum);
            assert(std::string(n98_package_detail(job.package)) == "D/GAME/SAVE.DAT");
            continue;
        }
        assert(result == N98PackageOK);
        std::ofstream(fs::path(n98_package_stage(job.package)) / "Machine.json") << "{}";
        assert(n98_package_commit(job.package) == N98PackageOK);
    }
    assert(!fs::exists(dest / "D") && fs::is_regular_file(other / "D/.neo98-index"));
    const auto save = other / "D/GAME/SAVE.DAT";
    assert(stat(save.c_str(), &metadata) == 0 && metadata.st_size == 3 &&
           metadata.st_mtime == 1234567890 && (metadata.st_mode & 0777) == 0600);
    std::string contents;
    std::ifstream(save) >> contents;
    assert(contents == "xxx");
    fs::create_directory(fs::path(root) / "incomplete");
    struct Library { Names read, ordered; } library;
    n98_installed(root, &library, [](void *p, const char *, const char *id) {
        static_cast<Library *>(p)->read.emplace_back(id);
        return !std::strcmp(id, "other") ? 10.0 : 1.0;
    }, [](void *p, size_t i) {
        auto &items = *static_cast<Library *>(p);
        items.ordered.push_back(items.read.at(i));
    });
    assert((library.ordered == Names{"other", "id"}));
    fs::remove_all(root);
    puts("Portable package extraction, integrity, cancellation, timestamps and listing passed");
}
