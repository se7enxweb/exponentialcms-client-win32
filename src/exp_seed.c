/*
 * exp_seed.c - what Mbed TLS needs from the platform (config/exp_mbedtls_config.h): the entropy source, the clock in
 * milliseconds and gmtime_r. The same file is in exponentialcms-client-win32 and exponentialcms-client-dos.
 *
 * Windows: CryptGenRandom (advapi32, from Windows 95 OSR2 and NT 4 on; Mbed TLS itself would use BCryptGenRandom,
 * which Windows XP does not have).
 *
 * DOS has no entropy source. It collects the jitter between the 8253/8254 timer (uclock(), 1.19 MHz), the BIOS
 * clock and the CPU's time stamp counter where there is one (Pentium and later; CPUID tells), over many short busy
 * loops, and mixes it with SHA-256; Mbed TLS's CTR_DRBG then stretches it. On a real machine the jitter between the
 * CPU and the timer gives some unpredictability, in an emulator less; it is not a hardware random source. The
 * connection is encrypted and the server is authenticated, but an attacker who could reproduce the machine's timing
 * might guess session keys: good enough to read a public site, not to protect secrets sent from DOS.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <string.h>
#include <time.h>

#include "mbedtls/build_info.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/platform_util.h"

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen);

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    static HCRYPTPROV provider = 0;

    (void) data;
    *olen = 0;
    if (provider == 0
        && !CryptAcquireContextA(&provider, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT | CRYPT_SILENT)) {
        provider = 0;
        return -1;
    }
    if (!CryptGenRandom(provider, (DWORD) len, output)) {
        return -1;
    }
    *olen = len;
    return 0;
}

mbedtls_ms_time_t mbedtls_ms_time(void)
{
    FILETIME ft;

    GetSystemTimeAsFileTime(&ft);
    return (mbedtls_ms_time_t) ((((unsigned long long) ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 10000ULL);
}

#elif defined(__DJGPP__)

#include "mbedtls/sha256.h"

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen);

static int has_tsc(void)
{
    unsigned long before, after, edx = 0;

    /* CPUID exists when bit 21 of EFLAGS can be changed (later 486s and up); a 386 would fault on it */
    __asm__ __volatile__("pushfl\n\tpopl %0\n\tmovl %0, %1\n\txorl $0x200000, %0\n\tpushl %0\n\tpopfl\n\t"
                         "pushfl\n\tpopl %0\n\tpushl %1\n\tpopfl"
                         : "=&r"(after), "=&r"(before));
    if (((after ^ before) & 0x200000UL) == 0) {
        return 0;
    }
    __asm__ __volatile__("pushl %%ebx\n\tmovl $1, %%eax\n\tcpuid\n\tpopl %%ebx"
                         : "=d"(edx) : : "eax", "ecx");
    return (edx & 0x10UL) != 0;   /* TSC */
}

static unsigned long long tsc(void)
{
    unsigned long lo, hi;

    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((unsigned long long) hi << 32) | lo;
}

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    static unsigned long counter = 0;
    static int tsc_ok = -1;
    mbedtls_sha256_context sha;
    unsigned char digest[32];
    unsigned long long sample;
    size_t done = 0, n;
    unsigned int i;
    volatile unsigned long spin;
    time_t now = time(NULL);

    (void) data;
    if (tsc_ok < 0) {
        tsc_ok = has_tsc();
    }
    while (done < len) {
        mbedtls_sha256_init(&sha);
        if (mbedtls_sha256_starts(&sha, 0) != 0) {
            return -1;
        }
        counter++;
        mbedtls_sha256_update(&sha, (const unsigned char *) &counter, sizeof(counter));
        mbedtls_sha256_update(&sha, (const unsigned char *) &now, sizeof(now));
        for (i = 0; i < 256; i++) {
            /* a busy loop whose length the timers measure differently each time */
            for (spin = 0; spin < 50UL + (i & 15UL); spin++) {
            }
            sample = (unsigned long long) uclock();
            if (tsc_ok) {
                sample ^= tsc() << 7;
            }
            sample ^= (unsigned long long) clock() << 40;
            mbedtls_sha256_update(&sha, (const unsigned char *) &sample, sizeof(sample));
        }
        mbedtls_sha256_finish(&sha, digest);
        mbedtls_sha256_free(&sha);
        n = len - done < sizeof(digest) ? len - done : sizeof(digest);
        memcpy(output + done, digest, n);
        done += n;
    }
    *olen = len;
    return 0;
}

mbedtls_ms_time_t mbedtls_ms_time(void)
{
    /* uclock() counts from the program's start at 1.19 MHz; time() gives the seconds since 1970 */
    static mbedtls_ms_time_t base = 0;

    if (base == 0) {
        base = (mbedtls_ms_time_t) time(NULL) * 1000;
    }
    return base + (mbedtls_ms_time_t) (uclock() / (UCLOCKS_PER_SEC / 1000));
}

#else
#error exp_seed.c is for Windows and DJGPP
#endif

/* gmtime_r through gmtime(): the client runs on one thread. */
struct tm *mbedtls_platform_gmtime_r(const mbedtls_time_t *tt, struct tm *tm_buf)
{
    time_t t = (time_t) *tt;
    struct tm *tm = gmtime(&t);

    if (tm == NULL) {
        return NULL;
    }
    *tm_buf = *tm;
    return tm_buf;
}
