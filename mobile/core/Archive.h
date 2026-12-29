// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct N98Zip N98Zip;
N98Zip *n98_zip_open(const char *path);
int n98_zip_count(N98Zip *zip);
const char *n98_zip_entry(N98Zip *zip, int index, uint64_t *length);
int n98_zip_begin(N98Zip *zip);
int n98_zip_read(N98Zip *zip, void *data, unsigned bytes);
int n98_zip_end(N98Zip *zip);
void n98_zip_close(N98Zip *zip);
#ifdef __cplusplus
}
#endif
