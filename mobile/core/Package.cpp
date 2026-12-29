// SPDX-License-Identifier: GPL-2.0-or-later
#include "Package.h"
#include "Archive.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <memory>
#include <new>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;
namespace {
struct Member {
    int index;
    std::string path;
    uint64_t bytes;
    int64_t timestamp = 0;
    bool readonly = false;
    std::array<char,64> digest{};
    bool directory() const { return path.back() == '/'; }
};

bool safe(const std::string &path) {
    if (path.empty()) return false;
    unsigned parts = 0;
    for (size_t start = 0; start < path.size(); ) {
        const auto stop = std::min(path.find('/', start), path.size());
        const auto len = stop - start;
        if (++parts > 256 || !len || len > 255 || path.compare(start, len, ".") == 0 ||
            path.compare(start, len, "..") == 0) return false;
        for (auto i = start; i < stop; ++i)
            if (static_cast<unsigned char>(path[i]) < 32 || path[i] == ':' || path[i] == '\\') return false;
        start = stop + 1;
    }
    return true;
}

bool timestamp(const fs::path &path, int64_t ns) {
    timespec times[2] = {{0, UTIME_OMIT}, {time_t(ns / 1000000000), long(ns % 1000000000)}};
    if (times[1].tv_nsec < 0) {
        --times[1].tv_sec;
        times[1].tv_nsec += 1000000000;
    }
    return utimensat(AT_FDCWD, path.c_str(), times, AT_SYMLINK_NOFOLLOW) == 0;
}

bool writeAll(int fd, const uint8_t *data, size_t length) {
    while (length) {
        const auto n = write(fd, data, length);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        data += n;
        length -= size_t(n);
    }
    return true;
}
} // namespace

struct N98Package {
    N98PackageHooks hooks;
    std::unique_ptr<N98Zip, decltype(&n98_zip_close)> zip{nullptr, n98_zip_close};
    std::vector<Member> members;
    std::vector<uint8_t> manifest;
    std::array<uint8_t, 256 * 1024> buffer;
    uint64_t total = 0;
    fs::path stage, destination, journal;
    std::string detail;
    bool scanned = false, staged = false, ready = false;

    explicit N98Package(const N98PackageHooks &io) : hooks(io) {}
    ~N98Package() {
        if (staged) { std::error_code error; fs::remove_all(stage, error); }
    }

    // File-provider documents may change. Recheck the name and length
    // immediately before reading, then validate the end-of-stream CRC.
    int stream(const Member &file, int fd) {
        uint64_t length = 0;
        const auto path = n98_zip_entry(zip.get(), file.index, &length);
        if (!path || file.path != path || file.bytes != length || !n98_zip_begin(zip.get()))
            return N98PackageDamaged;
        int result = N98PackageOK;
        uint64_t written = 0;
        while (true) {
            if (hooks.cancelled(hooks.context)) { result = N98PackageCancelled; break; }
            const auto count = n98_zip_read(zip.get(), buffer.data(), unsigned(buffer.size()));
            if (count < 0 || uint64_t(count) > length - written) { result = N98PackageDamaged; break; }
            if (!count) break;
            if (fd == -1) {
                std::memcpy(manifest.data() + written, buffer.data(), count);
            } else {
                if (!writeAll(fd, buffer.data(), count)) { result = N98PackageSpace; break; }
                hooks.update(hooks.context, buffer.data(), count);
            }
            written += count;
        }
        const bool closed = n98_zip_end(zip.get());
        if (result != N98PackageOK) return result;
        return closed && written == length ? N98PackageOK : N98PackageDamaged;
    }

    int scan(const char *source) {
        if (zip || !source) return N98PackageDamaged;
        zip.reset(n98_zip_open(source));
        if (!zip) return N98PackageDamaged;
        std::unordered_set<std::string> names;
        const int count = n98_zip_count(zip.get());
        members.reserve(count);
        for (int i = 0; i < count; ++i) {
            if (hooks.cancelled(hooks.context)) return N98PackageCancelled;
            uint64_t bytes = 0;
            const auto raw = n98_zip_entry(zip.get(), i, &bytes);
            if (!raw) return N98PackageUnsafe;
            Member file{i, raw, bytes};
            if (!safe(file.path)) return N98PackageUnsafe;
            auto name = file.path;
            if (file.directory()) name.pop_back();
            std::unique_ptr<char, decltype(&std::free)> key(hooks.canonical_name(name.c_str()), std::free);
            if (!key || !names.emplace(key.get()).second) return N98PackageUnsafe;
            if (file.path == "Neo98.json") {
                if (bytes > 64u << 20) return N98PackageDamaged;
                manifest.resize(bytes);
                const auto result = stream(file, -1);
                if (result != N98PackageOK) return result;
            } else {
                if (file.path.compare(0, 2, "C/") && file.path.compare(0, 2, "D/") && file.path != "C.registry") return N98PackageIncompatible;
                if (bytes > uint64_t(INT64_MAX) - total) return N98PackageSpace;
                total += bytes;
                members.push_back(std::move(file));
            }
        }
        scanned = !manifest.empty();
        return scanned ? N98PackageOK : N98PackageIncompatible;
    }

    int verify(const char *format, int64_t version, size_t entries) {
        if (!format || std::strcmp(format, "neo98-system") || version != 1) return N98PackageIncompatible;
        if (entries != members.size()) return N98PackageDamaged;
        bool drive = false;
        for (auto &file : members) {
            if (hooks.cancelled(hooks.context)) return N98PackageCancelled;
            int readonly = 0;
            if (!hooks.metadata(hooks.context, file.path.c_str(), &file.timestamp, &readonly, file.digest.data()))
                return N98PackageDamaged;
            file.readonly = readonly != 0;
            if (file.path == "C/") drive = true;
            if (file.path == "C.registry") journal = destination / "C.registry";
        }
        if (!drive) return N98PackageDamaged;
        for (const char *name : {"C/WINDOWS/EXPLORER.EXE", "C/WINDOWS/USER.DAT", "C/WINDOWS/SYSTEM.DAT",
                                 "C/WINDOWS/FONTS/VGAFIX.FON", "C/.neo98-setup.json", "C/.neo98-index"}) {
            auto found = std::find_if(members.begin(), members.end(), [name](const Member &file) { return file.path == name; });
            if (found == members.end() || !found->digest[0]) { detail = name; return N98PackageMissing; }
        }
        return N98PackageOK;
    }

    int restore(const Member &file) {
        const auto path = stage / file.path;
        fs::create_directories(file.directory() ? path : path.parent_path());
        if (file.directory()) return N98PackageOK;
        if (!file.digest[0]) return N98PackageDamaged;
        int fd = open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW, 0600);
        if (fd < 0) return errno == EEXIST ? N98PackageUnsafe : N98PackageSpace;
        const int result = stream(file, fd);
        const bool closed = close(fd) == 0;
        if (result != N98PackageOK) return result;
        if (!closed) return N98PackageSpace;
        std::array<uint8_t, 32> digest{};
        hooks.finish(hooks.context, digest.data());
        constexpr char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < digest.size(); ++i) {
            if (hex[digest[i] >> 4] != file.digest[2*i] || hex[digest[i] & 15] != file.digest[2*i+1]) {
                detail = file.path;
                return N98PackageChecksum;
            }
        }
        if (chmod(path.c_str(), file.readonly ? 0400 : 0600) != 0 || !timestamp(path, file.timestamp))
            return N98PackageSpace;
        return N98PackageOK;
    }

    int extract(const char *format, int64_t version, size_t entries, const char *folder) {
        if (!scanned || !folder || staged) return N98PackageDamaged;
        scanned = false;
        // The host has decoded its own copy. Reclaim up to 64 MiB before
        // extraction and before asking the platform for per-file digests.
        std::vector<uint8_t>().swap(manifest);
        destination = folder;
        const auto valid = verify(format, version, entries);
        if (valid != N98PackageOK) return valid;
        const auto root = destination.parent_path();
        if (destination.filename().empty() || fs::exists(destination)) return N98PackageUnsafe;
        std::error_code error;
        const auto disk = fs::space(root, error);
        if (!error && total + uint64_t(entries) * 4096 > disk.available) return N98PackageSpace;
        stage = root / (".import-" + destination.filename().string());
        if (!fs::create_directory(stage)) return N98PackageUnsafe;
        staged = true;
        uint64_t done = 0;
        for (size_t i = 0; i < members.size(); ++i) {
            if (hooks.cancelled(hooks.context)) return N98PackageCancelled;
            const auto result = restore(members[i]);
            if (result != N98PackageOK) return result;
            done += members[i].bytes;
            if (i % 64 == 0) hooks.progress(hooks.context, 0.98 * double(done) / double(std::max<uint64_t>(1, total)));
        }
        ready = true;
        return N98PackageOK;
    }

    int commit() {
        if (!ready || !staged || !fs::is_regular_file(stage / "Machine.json")) return N98PackageDamaged;
        // Restore the directories after the adapter atomically updates the
        // registry journal path in the marker, with the parent restored last.
        std::vector<const Member *> directories;
        for (auto &file : members) if (file.directory()) directories.push_back(&file);
        std::sort(directories.begin(), directories.end(),
                  [](auto x, auto y) { return x->path.size() > y->path.size(); });
        for (auto file : directories) {
            if (hooks.cancelled(hooks.context)) return N98PackageCancelled;
            if (!timestamp(stage / file->path, file->timestamp)) return N98PackageSpace;
        }
        if (hooks.cancelled(hooks.context)) return N98PackageCancelled;
        if (fs::exists(destination)) return N98PackageUnsafe;
        fs::rename(stage, destination);
        staged = false;
        hooks.progress(hooks.context, 1.0);
        return N98PackageOK;
    }
};

N98Package *n98_package_create(const N98PackageHooks *hooks) {
    if (!hooks || !hooks->canonical_name || !hooks->cancelled || !hooks->progress ||
        !hooks->metadata || !hooks->update || !hooks->finish) return nullptr;
    return new (std::nothrow) N98Package(*hooks);
}
void n98_package_close(N98Package *p) { delete p; }
int n98_package_scan(N98Package *p, const char *source) try {
    return p->scan(source);
} catch (...) { return N98PackageDamaged; }
const uint8_t *n98_package_manifest(N98Package *p, size_t *length) {
    *length = p->manifest.size();
    return p->manifest.data();
}
int64_t n98_package_bytes(const N98Package *p) { return int64_t(p->total); }
const char *n98_package_detail(const N98Package *p) { return p->detail.c_str(); }
int n98_package_extract(N98Package *p, const char *format, int64_t version, size_t entries, const char *folder) try {
    return p->extract(format, version, entries, folder);
} catch (...) { return N98PackageSpace; }
const char *n98_package_stage(const N98Package *p) { return p->ready && p->staged ? p->stage.c_str() : nullptr; }
const char *n98_package_journal(const N98Package *p) { return p->journal.empty() ? nullptr : p->journal.c_str(); }
int n98_package_commit(N98Package *p) try {
    return p->commit();
} catch (...) { return N98PackageSpace; }

void n98_installed(const char *root, void *context,
                   double (*read)(void *, const char *, const char *), void (*emit)(void *, size_t)) try {
    std::vector<std::pair<double, size_t>> valid;
    std::error_code error;
    for (const auto &folder : fs::directory_iterator(root)) {
        const auto id = folder.path().filename().string();
        if (id.empty() || id.front() == '.' || !fs::is_directory(folder.symlink_status(error)) ||
            !fs::is_regular_file(folder.path() / "C/.neo98-setup.json", error)) continue;
        const double created = read(context, (folder.path() / "Machine.json").c_str(), id.c_str());
        if (std::isfinite(created)) valid.emplace_back(created, valid.size());
    }
    std::stable_sort(valid.begin(), valid.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    for (const auto &entry : valid) emit(context, entry.second);
} catch (...) { /* An empty or missing Systems root is a normal first launch. */ }
