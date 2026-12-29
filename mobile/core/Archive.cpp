// SPDX-License-Identifier: GPL-2.0-or-later
#include "Archive.h"
#include <cstring>
#include <memory>
#include <vector>
#include <sys/stat.h>
#include "unzip.h"

// Store central-directory positions, not the contents of the C: drive.
// Package.cpp validates the manifest and supplies all destination paths.
struct N98Zip {
    unzFile file;
    std::vector<unz64_file_pos> positions;
    char name[4097];
    explicit N98Zip(unzFile f) : file(f) {}
    ~N98Zip() { unzClose(file); }
};

N98Zip *n98_zip_open(const char *path) {
    auto file = unzOpen64(path);
    if (!file) return nullptr;
    auto zip = std::make_unique<N98Zip>(file);
    unz_global_info64 info{};
    if (unzGetGlobalInfo64(file, &info) != UNZ_OK || !info.number_entry ||
        info.number_entry > 250000 || unzGoToFirstFile(file) != UNZ_OK) return nullptr;
    zip->positions.resize(info.number_entry);
    for (size_t i = 0; i < zip->positions.size(); ++i) {
        if (i && unzGoToNextFile(file) != UNZ_OK) return nullptr;
        if (unzGetFilePos64(file, &zip->positions[i]) != UNZ_OK) return nullptr;
    }
    if (unzGoToNextFile(file) != UNZ_END_OF_LIST_OF_FILE) return nullptr;
    return zip.release();
}

int n98_zip_count(N98Zip *zip) { return int(zip->positions.size()); }

const char *n98_zip_entry(N98Zip *zip, int index, uint64_t *length) {
    if (index < 0 || size_t(index) >= zip->positions.size()) return nullptr;
    unz_file_info64 info{};
    if (unzGoToFilePos64(zip->file, &zip->positions[index]) != UNZ_OK ||
        unzGetCurrentFileInfo64(zip->file, &info, zip->name, sizeof(zip->name), nullptr, 0, nullptr, 0) != UNZ_OK ||
        info.size_filename == 0 || info.size_filename >= sizeof(zip->name) ||
        std::strlen(zip->name) != info.size_filename || info.disk_num_start || (info.flag & 1) ||
        (info.compression_method != 0 && info.compression_method != Z_DEFLATED)) return nullptr;
    const auto kind = (info.external_fa >> 16) & S_IFMT;
    bool isDir = zip->name[info.size_filename - 1] == '/';
    if ((kind && kind != (isDir ? S_IFDIR : S_IFREG)) || (isDir && info.uncompressed_size != 0)) return nullptr;
    *length = info.uncompressed_size;
    return zip->name;
}

int n98_zip_begin(N98Zip *zip) { return unzOpenCurrentFile(zip->file) == UNZ_OK; }
int n98_zip_read(N98Zip *zip, void *data, unsigned bytes) { return unzReadCurrentFile(zip->file, data, bytes); }
int n98_zip_end(N98Zip *zip) { return unzCloseCurrentFile(zip->file) == UNZ_OK; }
void n98_zip_close(N98Zip *zip) { delete zip; }
