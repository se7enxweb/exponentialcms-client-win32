/*
 * exp_net_mbedtls.c - the socket transport with TLS 1.2/1.3 through Mbed TLS: Winsock on Windows (the legacy build
 * for Windows 2000, XP and Vista, whose own TLS stacks are too old), Watt-32 sockets on DOS. EXP_NO_TLS leaves
 * Mbed TLS out (plain http:// only). The same file is in exponentialcms-client-win32 and exponentialcms-client-dos.
 *
 * Mbed TLS brings no root certificates: the first https:// request reads them from the PEM text of
 * exp_net_set_ca_pem(), else the file of exp_net_set_ca_file(), else the file named by the environment variable
 * EXP_CA_FILE, else cacert.pem next to the program (Windows) or in the current directory (DOS).
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
typedef SOCKET exp_socket;
#define EXP_BAD_SOCKET INVALID_SOCKET
#define exp_closesocket closesocket
#elif defined(__DJGPP__)
#include <tcp.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <sys/time.h>
typedef int exp_socket;
#define EXP_BAD_SOCKET (-1)
#define exp_closesocket close_s
#define EXP_WATT32 1
#else
#error exp_net_mbedtls.c is for Windows (Winsock) and DOS (Watt-32)
#endif

#ifndef EXP_NO_TLS
#include "mbedtls/build_info.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"
#include "psa/crypto.h"
#endif

#include "exp_internal.h"

struct ExpConn {
    exp_socket sock;
#ifndef EXP_NO_TLS
    int tls;
    mbedtls_ssl_context ssl;
#endif
};

static int net_open = 0;
static char net_error[200] = "";
#ifndef EXP_NO_TLS
static char *ca_path = NULL;              /* exp_net_set_ca_file() */
static const char *ca_text = NULL;        /* exp_net_set_ca_pem() */
#endif

#ifndef EXP_NO_TLS
static int tls_ready = 0;                 /* the generator is seeded */
static mbedtls_entropy_context entropy;
static mbedtls_ctr_drbg_context drbg;
static int roots_loaded = 0;
static mbedtls_x509_crt roots;
static int conf_ready[2] = { 0, 0 };      /* [0] without verification, [1] with */
static mbedtls_ssl_config conf[2];
#endif

int exp_net_open(void)
{
#if defined(_WIN32)
    WSADATA wsa;
#elif defined(EXP_WATT32)
    int rc;
#endif

    if (net_open) {
        return 1;
    }
#if defined(_WIN32)
    if (WSAStartup(MAKEWORD(2, 0), &wsa) != 0) {
        strcpy(net_error, "Winsock 2 is not there (ws2_32.dll)");
        return 0;
    }
#elif defined(EXP_WATT32)
    rc = sock_init();
    if (rc != 0) {
        sprintf(net_error, "the network is not ready: %.100s (packet driver loaded? WATTCP.CFG?)", sock_init_err(rc));
        return 0;
    }
#endif
    net_open = 1;
    return 1;
}

void exp_net_close(void)
{
    if (!net_open) {
        return;
    }
#ifndef EXP_NO_TLS
    if (conf_ready[0]) {
        mbedtls_ssl_config_free(&conf[0]);
    }
    if (conf_ready[1]) {
        mbedtls_ssl_config_free(&conf[1]);
    }
    if (roots_loaded) {
        mbedtls_x509_crt_free(&roots);
    }
    if (tls_ready) {
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&entropy);
        mbedtls_psa_crypto_free();
    }
    conf_ready[0] = conf_ready[1] = roots_loaded = tls_ready = 0;
    free(ca_path);
    ca_path = NULL;
#endif
#if defined(_WIN32)
    WSACleanup();
#endif
    net_open = 0;
}

const char *exp_net_error(void)
{
    return net_error;
}

const char *exp_net_transport(void)
{
#ifdef EXP_NO_TLS
    return "plain";
#else
    return "mbedtls";
#endif
}

int exp_net_set_ca_file(const char *path)
{
#ifdef EXP_NO_TLS
    (void) path;
    return 0;
#else
    char *copy = NULL;

    if (path != NULL) {
        copy = (char *) malloc(strlen(path) + 1);
        if (copy == NULL) {
            return 0;
        }
        strcpy(copy, path);
    }
    free(ca_path);
    ca_path = copy;
    return 1;
#endif
}

int exp_net_set_ca_pem(const char *pem)
{
#ifdef EXP_NO_TLS
    (void) pem;
    return 0;
#else
    ca_text = pem;
    return 1;
#endif
}

#ifndef EXP_NO_TLS

static void tls_message(const char *what, int rc, char *error, int error_size)
{
    char reason[100], text[220];

    mbedtls_strerror(rc, reason, sizeof(reason));
    sprintf(text, "%.80s: %.100s (-0x%04X)", what, reason, (unsigned) -rc);
    strncpy(error, text, (size_t) error_size - 1);
    error[error_size - 1] = '\0';
}

/* The root certificate file: exp_net_set_ca_file(), EXP_CA_FILE, else cacert.pem beside the program (Windows) or
 * here (DOS). */
static const char *ca_file(char *buffer, int size)
{
    const char *env = getenv("EXP_CA_FILE");
#if defined(_WIN32)
    char *slash;
    DWORD n;
#endif

    if (ca_path != NULL) {
        return ca_path;
    }
    if (env != NULL && env[0] != '\0') {
        return env;
    }
#if defined(_WIN32)
    n = GetModuleFileNameA(NULL, buffer, (DWORD) size - 16);
    if (n > 0 && n < (DWORD) size - 16) {
        buffer[n] = '\0';
        slash = strrchr(buffer, '\\');
        if (slash != NULL) {
            strcpy(slash + 1, "cacert.pem");
            return buffer;
        }
    }
#else
    (void) size;
#endif
    strcpy(buffer, "cacert.pem");
    return buffer;
}

static int io_send(void *ctx, const unsigned char *buf, size_t len)
{
    int n = (int) send(*(exp_socket *) ctx, (const char *) buf, (int) len, 0);

    return n >= 0 ? n : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int io_recv(void *ctx, unsigned char *buf, size_t len)
{
    int n = (int) recv(*(exp_socket *) ctx, (char *) buf, (int) len, 0);

    return n >= 0 ? n : MBEDTLS_ERR_SSL_INTERNAL_ERROR;   /* 0: the peer closed */
}

/* The configuration for verify (1) or not (0): the generator, the root certificates, TLS 1.2 and 1.3. */
static mbedtls_ssl_config *config(int verify, char *error, int error_size)
{
    static const char personal[] = "exponentialcms-client";
    char path[300], what[260];
    const char *file = NULL;
    int rc;

    verify = verify ? 1 : 0;
    if (conf_ready[verify]) {
        return &conf[verify];
    }
    if (!tls_ready) {
        if (psa_crypto_init() != PSA_SUCCESS) {
            strncpy(error, "TLS: the crypto library did not start", (size_t) error_size - 1);
            return NULL;
        }
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&drbg);
        rc = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, (const unsigned char *) personal,
                                   sizeof(personal) - 1);
        if (rc != 0) {
            tls_message("TLS: no random numbers", rc, error, error_size);
            mbedtls_ctr_drbg_free(&drbg);
            mbedtls_entropy_free(&entropy);
            return NULL;
        }
        tls_ready = 1;
    }
    if (verify && !roots_loaded) {
        mbedtls_x509_crt_init(&roots);
        if (ca_text != NULL) {
            rc = mbedtls_x509_crt_parse(&roots, (const unsigned char *) ca_text, strlen(ca_text) + 1);
        } else {
            file = ca_file(path, (int) sizeof(path));
            rc = mbedtls_x509_crt_parse_file(&roots, file);
        }
        if (rc < 0 || roots.version == 0) {
            sprintf(what, "TLS: no root certificates in %.160s (exp_net_set_ca_file() or EXP_CA_FILE)",
                    ca_text != NULL ? "the PEM text" : file);
            tls_message(what, rc < 0 ? rc : MBEDTLS_ERR_X509_FILE_IO_ERROR, error, error_size);
            mbedtls_x509_crt_free(&roots);
            return NULL;
        }
        roots_loaded = 1;   /* rc > 0: some certificates of the file were not understood; the rest are used */
    }
    mbedtls_ssl_config_init(&conf[verify]);
    rc = mbedtls_ssl_config_defaults(&conf[verify], MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                     MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc != 0) {
        tls_message("TLS", rc, error, error_size);
        mbedtls_ssl_config_free(&conf[verify]);
        return NULL;
    }
    mbedtls_ssl_conf_min_tls_version(&conf[verify], MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_rng(&conf[verify], mbedtls_ctr_drbg_random, &drbg);
    if (verify) {
        mbedtls_ssl_conf_authmode(&conf[verify], MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&conf[verify], &roots, NULL);
    } else {
        mbedtls_ssl_conf_authmode(&conf[verify], MBEDTLS_SSL_VERIFY_NONE);
    }
    conf_ready[verify] = 1;
    return &conf[verify];
}

#endif /* EXP_NO_TLS */

ExpConn *exp__conn_open(const char *host, unsigned short port, int tls, int verify, int timeout,
                        char *error, int error_size)
{
    ExpConn *conn;
    struct hostent *he;
    struct sockaddr_in addr;
    int i;
#if defined(_WIN32)
    DWORD ms = (DWORD) timeout * 1000UL;
#else
    struct timeval tv;
#endif
#ifndef EXP_NO_TLS
    mbedtls_ssl_config *cfg = NULL;
    int rc;
    unsigned int flags;
    char what[160];
#endif

    error[0] = '\0';
#ifdef EXP_NO_TLS
    (void) verify;
    if (tls) {
        strncpy(error, "this build has no TLS: use an http:// address", (size_t) error_size - 1);
        return NULL;
    }
#endif
    if (!exp_net_open()) {
        strncpy(error, net_error, (size_t) error_size - 1);
        return NULL;
    }
#ifndef EXP_NO_TLS
    if (tls && (cfg = config(verify, error, error_size)) == NULL) {
        return NULL;
    }
#endif
    /* gethostbyname: IPv4, and there on Windows 2000 and in Watt-32 alike */
    he = gethostbyname(host);
    if (he == NULL || he->h_addrtype != AF_INET) {
        sprintf(error, "the host %.100s is not known", host);
        return NULL;
    }
    conn = (ExpConn *) calloc(1, sizeof(ExpConn));
    if (conn == NULL) {
        strncpy(error, "out of memory", (size_t) error_size - 1);
        return NULL;
    }
    conn->sock = EXP_BAD_SOCKET;
    for (i = 0; he->h_addr_list[i] != NULL; i++) {
        conn->sock = socket(AF_INET, SOCK_STREAM, 0);
        if (conn->sock == EXP_BAD_SOCKET) {
            break;
        }
#if defined(_WIN32)
        setsockopt(conn->sock, SOL_SOCKET, SO_RCVTIMEO, (const char *) &ms, sizeof(ms));
        setsockopt(conn->sock, SOL_SOCKET, SO_SNDTIMEO, (const char *) &ms, sizeof(ms));
#else
        tv.tv_sec = timeout;
        tv.tv_usec = 0;
        setsockopt(conn->sock, SOL_SOCKET, SO_RCVTIMEO, (char *) &tv, sizeof(tv));
#endif
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        memcpy(&addr.sin_addr, he->h_addr_list[i], sizeof(addr.sin_addr));
        if (connect(conn->sock, (struct sockaddr *) &addr, sizeof(addr)) == 0) {
            break;
        }
        exp_closesocket(conn->sock);
        conn->sock = EXP_BAD_SOCKET;
    }
    if (conn->sock == EXP_BAD_SOCKET) {
        sprintf(error, "could not connect to %.100s:%u", host, (unsigned) port);
        free(conn);
        return NULL;
    }
#ifndef EXP_NO_TLS
    if (tls) {
        mbedtls_ssl_init(&conn->ssl);
        conn->tls = 1;
        rc = mbedtls_ssl_setup(&conn->ssl, cfg);
        if (rc == 0) {
            rc = mbedtls_ssl_set_hostname(&conn->ssl, host);   /* SNI, and the name the certificate must have */
        }
        if (rc != 0) {
            tls_message("TLS", rc, error, error_size);
            exp__conn_close(conn);
            return NULL;
        }
        mbedtls_ssl_set_bio(&conn->ssl, &conn->sock, io_send, io_recv, NULL);
        while ((rc = mbedtls_ssl_handshake(&conn->ssl)) != 0) {
            if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE) {
                flags = mbedtls_ssl_get_verify_result(&conn->ssl);
                if (rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED && flags != 0) {
                    sprintf(what, "TLS with %.60s: the certificate %s", host,
                            (flags & MBEDTLS_X509_BADCERT_EXPIRED) ? "has expired (is the clock right?)"
                            : (flags & MBEDTLS_X509_BADCERT_FUTURE) ? "is not valid yet (is the clock right?)"
                            : (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH) ? "is for another host name"
                            : (flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED) ? "is not from a known authority"
                            : "is not valid");
                    strncpy(error, what, (size_t) error_size - 1);
                    error[error_size - 1] = '\0';
                } else {
                    sprintf(what, "TLS with %.80s failed", host);
                    tls_message(what, rc, error, error_size);
                }
                exp__conn_close(conn);
                return NULL;
            }
        }
    }
#endif
    return conn;
}

long exp__conn_write(ExpConn *conn, const char *data, long len)
{
    long done = 0, n;

    while (done < len) {
#ifndef EXP_NO_TLS
        if (conn->tls) {
            n = mbedtls_ssl_write(&conn->ssl, (const unsigned char *) data + done, (size_t) (len - done));
            if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) {
                continue;
            }
        } else
#endif
        {
            n = (long) send(conn->sock, data + done, (int) (len - done), 0);
        }
        if (n <= 0) {
            return -1;
        }
        done += n;
    }
    return done;
}

long exp__conn_read(ExpConn *conn, char *buffer, long size)
{
    long n;

#ifndef EXP_NO_TLS
    if (conn->tls) {
        for (;;) {
            n = mbedtls_ssl_read(&conn->ssl, (unsigned char *) buffer, (size_t) size);
            if (n > 0) {
                return n;
            }
            if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE
                || n == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
                continue;   /* TLS 1.3 sends tickets after the handshake: read on */
            }
            /* the end: close_notify, or the server closed the connection after the answer */
            return n == 0 || n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || n == MBEDTLS_ERR_SSL_CONN_EOF ? 0 : -1;
        }
    }
#endif
    n = (long) recv(conn->sock, buffer, (int) size, 0);
    return n < 0 ? -1 : n;
}

void exp__conn_close(ExpConn *conn)
{
    if (conn == NULL) {
        return;
    }
#ifndef EXP_NO_TLS
    if (conn->tls) {
        mbedtls_ssl_close_notify(&conn->ssl);
        mbedtls_ssl_free(&conn->ssl);
    }
#endif
    if (conn->sock != EXP_BAD_SOCKET) {
        exp_closesocket(conn->sock);
    }
    free(conn);
}
