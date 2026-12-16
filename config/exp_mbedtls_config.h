/*
 * exp_mbedtls_config.h - the Mbed TLS build of the Exponential C clients (MBEDTLS_USER_CONFIG_FILE, read after
 * Mbed TLS's default configuration): a TLS 1.2/1.3 client without sockets, timers or files of its own. Shared by the
 * legacy Windows build (Windows 2000, XP, Vista) and the DOS build (DJGPP + Watt-32); the same file is in
 * exponentialcms-client-win32 and exponentialcms-client-dos.
 *
 * exp_seed.c gives what the platform cannot: the entropy source (MBEDTLS_ENTROPY_HARDWARE_ALT: CryptGenRandom on
 * Windows, timer jitter on DOS), the clock in milliseconds and gmtime_r (Windows XP's C library and DJGPP lack the
 * ones Mbed TLS uses).
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#ifndef EXP_MBEDTLS_CONFIG_H
#define EXP_MBEDTLS_CONFIG_H

/* the client does the socket I/O and has no use for these */
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C
#undef MBEDTLS_PSA_ITS_FILE_C
#undef MBEDTLS_PSA_CRYPTO_STORAGE_C
#undef MBEDTLS_SSL_SRV_C
#undef MBEDTLS_SSL_CACHE_C
#undef MBEDTLS_SSL_TICKET_C
#undef MBEDTLS_SSL_COOKIE_C
#undef MBEDTLS_SELF_TEST
#undef MBEDTLS_DEBUG_C

/* these probe the CPU with CPUID, which a 386 does not have */
#undef MBEDTLS_AESNI_C
#undef MBEDTLS_PADLOCK_C
#undef MBEDTLS_AESCE_C

/* what exp_seed.c gives */
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT
#define MBEDTLS_PLATFORM_MS_TIME_ALT
#define MBEDTLS_PLATFORM_GMTIME_R_ALT

#endif
