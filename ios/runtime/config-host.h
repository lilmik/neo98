/* SPDX-License-Identifier: GPL-2.0-or-later */
/* ARM64. TCI operates entirely on data, without executable mappings. */
#define HOST_AARCH64 1
#define CONFIG_POSIX 1
#ifdef __ANDROID__
#define CONFIG_LINUX 1
#define HOST_DSOSUF ".so"
#else
#define CONFIG_DARWIN 1
#define CONFIG_BSD 1
#define CONFIG_PTHREAD_SETNAME_NP_WO_TID 1
#define HOST_DSOSUF ".dylib"
#endif
#define QEMU_VERSION "5.0.1"
#define QEMU_VERSION_MAJOR 5
#define QEMU_VERSION_MINOR 0
#define QEMU_VERSION_MICRO 1
#define CONFIG_TCG 1
#define CONFIG_TCG_INTERPRETER 1
#define CONFIG_MADVISE 1
#define CONFIG_POSIX_MADVISE 1
#define CONFIG_POSIX_MEMALIGN 1
#define CONFIG_PRAGMA_DIAGNOSTIC_AVAILABLE 1
#define CONFIG_INT128 1
#define CONFIG_CMPXCHG128 1
#define CONFIG_STATIC_ASSERT 1
#define CONFIG_THREAD_SETNAME_BYTHREAD 1
