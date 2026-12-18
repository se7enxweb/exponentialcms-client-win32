/*
 * exp_net_winhttp.c - the transport on Windows 7 and later: WinHTTP does the whole exchange (EXP_NATIVE_HTTP), with
 * the system's proxy settings, its TLS (SChannel) and its root certificates.
 *
 * TLS: 1.2 is asked for explicitly, so Windows 7 SP1 and Server 2008 R2 speak it without the registry change that
 * makes it their default (KB3140245); 1.3 is added where the system has it (Windows 11, Server 2022) and dropped
 * quietly where it does not. Windows XP and Vista have no WinHTTP that speaks TLS 1.2: use the legacy build
 * (exp_net_mbedtls.c) there.
 *
 * The method (GET, POST, PUT, PATCH, DELETE) and the JSON body (Content-Type: application/json) are sent as the core
 * gives them, If-None-Match when it is set, and the ETag of the answer is handed back.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exp_internal.h"

#ifndef EXP_NATIVE_HTTP
#error exp_net_winhttp.c needs EXP_NATIVE_HTTP (the build sets it)
#endif

#define EXP_MAX_ANSWER (8UL * 1024UL * 1024UL)

/* Older SDK headers (MinGW-w64, the Windows 7 SDK) lack these. */
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 0x00000200
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 0x00000800
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#ifndef WINHTTP_QUERY_ETAG
#define WINHTTP_QUERY_ETAG 54
#endif

int exp_net_open(void)
{
    return 1;
}

void exp_net_close(void)
{
}

const char *exp_net_error(void)
{
    return "";
}

const char *exp_net_transport(void)
{
    return "winhttp";
}

/* WinHTTP takes the root certificates of the system's store: neither a file nor PEM text. */
int exp_net_set_ca_file(const char *path)
{
    (void) path;
    return 0;
}

int exp_net_set_ca_pem(const char *pem)
{
    (void) pem;
    return 0;
}

/* UTF-8 to a new UTF-16 string (free()), or NULL. */
static WCHAR *wide(const char *text)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    WCHAR *w;

    if (n <= 0) {
        return NULL;
    }
    w = (WCHAR *) malloc((size_t) n * sizeof(WCHAR));
    if (w != NULL) {
        MultiByteToWideChar(CP_UTF8, 0, text, -1, w, n);
    }
    return w;
}

/* A header line "Name: value\r\n" appended to the request, as UTF-16. */
static int add_header(HINTERNET request, const char *name, const char *value)
{
    char *line = (char *) malloc(strlen(name) + strlen(value) + 5);
    WCHAR *w;
    BOOL ok;

    if (line == NULL) {
        return 0;
    }
    sprintf(line, "%s: %s\r\n", name, value);
    w = wide(line);
    free(line);
    if (w == NULL) {
        return 0;
    }
    ok = WinHttpAddRequestHeaders(request, w, (DWORD) -1L, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    free(w);
    return ok != FALSE;
}

/* The reason of the last WinHTTP failure, in words. */
static void failure(const char *what, const char *host, char *error, int error_size)
{
    DWORD code = GetLastError();
    char text[200];
    const char *reason;

    switch (code) {
    case 12002: reason = "the server did not answer in time"; break;                     /* ERROR_WINHTTP_TIMEOUT */
    case 12007: reason = "the host name is not known"; break;                            /* NAME_NOT_RESOLVED */
    case 12029: reason = "could not connect"; break;                                     /* CANNOT_CONNECT */
    case 12030: reason = "the connection was closed"; break;                             /* CONNECTION_ERROR */
    case 12152: reason = "the server's answer is not HTTP"; break;                       /* INVALID_SERVER_RESPONSE */
    case 12175: reason = "TLS failed (is TLS 1.2 there? Windows 7 needs SP1)"; break;    /* SECURE_FAILURE */
    case 12045: reason = "the certificate's authority is not trusted"; break;            /* SECURE_INVALID_CA */
    case 12037: reason = "the certificate has expired or is not valid yet"; break;       /* SECURE_CERT_DATE_INVALID */
    case 12038: reason = "the certificate is for another host name"; break;              /* SECURE_CERT_CN_INVALID */
    default: reason = NULL;
    }
    if (reason != NULL) {
        sprintf(text, "%.20s %.100s: %s", what, host, reason);
    } else {
        sprintf(text, "%.20s %.100s failed (WinHTTP error %lu)", what, host, (unsigned long) code);
    }
    strncpy(error, text, (size_t) error_size - 1);
    error[error_size - 1] = '\0';
}

static void set_protocols(HINTERNET session)
{
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;

    /* Windows before 11 refuses the TLS 1.3 flag: then 1.2 alone. */
    if (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
        protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
    }
}

char *exp__http_native(const ExpHttpRequest *r, unsigned long *body_len, int *status,
                       char *served_schema, int schema_size, char *error, int error_size)
{
    HINTERNET session = NULL, connection = NULL, request = NULL;
    WCHAR *w_agent = NULL, *w_host = NULL, *w_path = NULL, *w_method = NULL;
    WCHAR header[96], etag[256];
    DWORD size, code = 0, avail, got, flags;
    char *body = NULL, *grown;
    unsigned long len = 0, cap = 0;
    int ok = 0, ms = r->timeout * 1000;

    *body_len = 0;
    *status = 0;
    served_schema[0] = '\0';
    error[0] = '\0';
    if (r->etag != NULL && r->etag_size > 0) {
        r->etag[0] = '\0';
    }
    w_agent = wide(r->user_agent);
    w_host = wide(r->host);
    w_path = wide(r->path);
    w_method = wide(r->method != NULL ? r->method : "GET");
    if (w_agent == NULL || w_host == NULL || w_path == NULL || w_method == NULL) {
        strncpy(error, "out of memory", (size_t) error_size - 1);
        goto done;
    }
    /* Windows 8.1 and later: the system's proxy, WPAD included; earlier systems: the WinHTTP proxy setting. */
    session = WinHttpOpen(w_agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == NULL) {
        session = WinHttpOpen(w_agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (session == NULL) {
        failure("WinHTTP for", r->host, error, error_size);
        goto done;
    }
    WinHttpSetTimeouts(session, ms, ms, ms, ms);
    set_protocols(session);
    connection = WinHttpConnect(session, w_host, (INTERNET_PORT) r->port, 0);
    if (connection == NULL) {
        failure("connecting to", r->host, error, error_size);
        goto done;
    }
    request = WinHttpOpenRequest(connection, w_method, w_path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 r->tls ? WINHTTP_FLAG_SECURE : 0);
    if (request == NULL) {
        failure("a request to", r->host, error, error_size);
        goto done;
    }
    if (r->tls && !r->verify) {
        flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID
              | SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
        WinHttpSetOption(request, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags));
    }
    if (!add_header(request, "Accept", "application/json")) {
        strncpy(error, "out of memory", (size_t) error_size - 1);
        goto done;
    }
    if (r->api_key != NULL) {
        char *bearer = (char *) malloc(strlen(r->api_key) + 8);
        if (bearer == NULL) {
            strncpy(error, "out of memory", (size_t) error_size - 1);
            goto done;
        }
        sprintf(bearer, "Bearer %s", r->api_key);
        ok = add_header(request, "Authorization", bearer);
        free(bearer);
        if (!ok) {
            strncpy(error, "the API key is not a valid header value", (size_t) error_size - 1);
            goto done;
        }
        ok = 0;
    }
    if (r->siteaccess != NULL && !add_header(request, "X-Siteaccess", r->siteaccess)) {
        strncpy(error, "the siteaccess is not a valid header value", (size_t) error_size - 1);
        goto done;
    }
    if (r->if_none_match != NULL && !add_header(request, "If-None-Match", r->if_none_match)) {
        strncpy(error, "the ETag is not a valid header value", (size_t) error_size - 1);
        goto done;
    }
    if (r->body != NULL && !add_header(request, "Content-Type", "application/json")) {
        strncpy(error, "out of memory", (size_t) error_size - 1);
        goto done;
    }
    /* the body as is (none: Content-Length 0 for a method other than GET) */
    if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            r->body != NULL ? (LPVOID) r->body : WINHTTP_NO_REQUEST_DATA,
                            r->body != NULL ? (DWORD) r->body_len : 0, r->body != NULL ? (DWORD) r->body_len : 0, 0)
        || !WinHttpReceiveResponse(request, NULL)) {
        failure("the request to", r->host, error, error_size);
        goto done;
    }
    size = sizeof(code);
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                             &code, &size, WINHTTP_NO_HEADER_INDEX)) {
        failure("the answer of", r->host, error, error_size);
        goto done;
    }
    *status = (int) code;
    /* WINHTTP_QUERY_CUSTOM: the buffer holds the header's name and receives its value */
    wcscpy(header, L"X-Exponential-Schema");
    size = sizeof(header);
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, header, header, &size, WINHTTP_NO_HEADER_INDEX)) {
        WideCharToMultiByte(CP_UTF8, 0, header, -1, served_schema, schema_size, NULL, NULL);
        served_schema[schema_size - 1] = '\0';
    }
    size = sizeof(etag);
    if (r->etag != NULL && r->etag_size > 0
        && WinHttpQueryHeaders(request, WINHTTP_QUERY_ETAG, WINHTTP_HEADER_NAME_BY_INDEX, etag, &size,
                               WINHTTP_NO_HEADER_INDEX)) {
        WideCharToMultiByte(CP_UTF8, 0, etag, -1, r->etag, r->etag_size, NULL, NULL);
        r->etag[r->etag_size - 1] = '\0';
    }
    /* the body, dechunked by WinHTTP */
    for (;;) {
        avail = 0;
        if (!WinHttpQueryDataAvailable(request, &avail)) {
            failure("reading from", r->host, error, error_size);
            goto done;
        }
        if (avail == 0) {
            break;
        }
        if (len + avail + 1 > cap) {
            unsigned long want = cap == 0 ? 16384UL : cap;
            while (len + avail + 1 > want) {
                want *= 2;
            }
            if (want > EXP_MAX_ANSWER + 65536UL || (grown = (char *) realloc(body, want)) == NULL) {
                strncpy(error, "the answer is too large or memory is short", (size_t) error_size - 1);
                goto done;
            }
            body = grown;
            cap = want;
        }
        got = 0;
        if (!WinHttpReadData(request, body + len, avail, &got)) {
            failure("reading from", r->host, error, error_size);
            goto done;
        }
        if (got == 0) {
            break;
        }
        len += got;
    }
    if (body == NULL && (body = (char *) malloc(1)) == NULL) {
        strncpy(error, "out of memory", (size_t) error_size - 1);
        goto done;
    }
    body[len] = '\0';
    *body_len = len;
    ok = 1;

done:
    if (request != NULL) {
        WinHttpCloseHandle(request);
    }
    if (connection != NULL) {
        WinHttpCloseHandle(connection);
    }
    if (session != NULL) {
        WinHttpCloseHandle(session);
    }
    free(w_agent);
    free(w_host);
    free(w_path);
    free(w_method);
    if (!ok) {
        error[error_size - 1] = '\0';
        free(body);
        return NULL;
    }
    return body;
}
