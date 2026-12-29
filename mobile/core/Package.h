// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    N98PackageOK, N98PackageDamaged, N98PackageIncompatible, N98PackageUnsafe,
    N98PackageSpace, N98PackageChecksum, N98PackageMissing, N98PackageCancelled
};

// All callbacks run synchronously on the caller's import thread. The adapter
// supplies the platform Unicode/JSON codecs and incremental SHA-256 provider.
// No pointer to a ZIP member or buffer is valid past the callback.
typedef struct {
    void *context;
    int (*cancelled)(void *);
    void (*progress)(void *, double);
    // Return a malloc-owned case-folded NFC name, NULL for invalid UTF-8.
    char *(*canonical_name)(const char *path);
    // Return 0 for missing metadata. Leave the 64 digest bytes zero for
    // directories. The input path includes the trailing slash for directories.
    int (*metadata)(void *, const char *path, int64_t *ns, int *readonly, char *digest);
    void (*update)(void *, const uint8_t *data, size_t count);
    // Write 32 bytes and reset for the next file, including empty files.
    void (*finish)(void *, uint8_t *digest);
} N98PackageHooks;

typedef struct N98Package N98Package;
// Owns a single import. Close on every exit to roll back any uncommitted
// staging directory. The host owns the context until close.
N98Package *n98_package_create(const N98PackageHooks *hooks);
void n98_package_close(N98Package *package);
int n98_package_scan(N98Package *package, const char *archive);
// Borrowed until extract or close. Decode into owned host metadata first.
const uint8_t *n98_package_manifest(N98Package *package, size_t *length);
int64_t n98_package_bytes(const N98Package *package);
const char *n98_package_detail(const N98Package *package);
// The caller supplies a new, trusted destination under its application root.
// Write the platform's Machine.json and rebase the JSON registry_journal
// field in stage before commit. A NULL journal means no C.registry in ZIP.
int n98_package_extract(N98Package *package, const char *format, int64_t version,
                        size_t entries, const char *destination);
const char *n98_package_stage(const N98Package *package);
const char *n98_package_journal(const N98Package *package);
int n98_package_commit(N98Package *package);

// 'read' decodes Machine.json, validates the folder ID and returns creation
// time or NaN on invalid metadata. 'emit' receives successful read indices
// in most-recent-first order, skipping hidden or incomplete installations.
void n98_installed(const char *root, void *context,
                   double (*read)(void *, const char *json, const char *id),
                   void (*emit)(void *, size_t index));
#ifdef __cplusplus
}
#endif
