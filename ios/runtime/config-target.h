/* SPDX-License-Identifier: GPL-2.0-or-later */
#define TARGET_X86_64 1
#define TARGET_NAME "x86_64"
#define TARGET_I386 1
#ifdef __ANDROID__
#define HOST_VARIANT_DIR linux
#else
#define HOST_VARIANT_DIR darwin
#endif
#define CONFIG_SOFTMMU 1
#define TARGET_SUPPORTS_MTTCG 1
