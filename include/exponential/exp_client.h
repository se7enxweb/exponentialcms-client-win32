/*
 * exp_client.h - the Exponential content REST API client for Windows (Windows 7 and later through WinHTTP; Windows
 * 2000/XP and later through Winsock and Mbed TLS).
 *
 *     ExpClient *c = exp_client_new("https://www.example.com");
 *     ExpContentPage *page = exp_list_children(c, 2, NULL, NULL, 20, EXP_UNSET, NULL, NULL, NULL, NULL, EXP_UNSET,
 *                                              NULL);
 *     if (page == NULL) printf("%s\n", exp_client_error(c));
 *     ...
 *     exp_free(page);
 *     exp_client_free(c);
 *
 * The operations and value types are generated from the kernel's contract (exp_api.h). Every answer is one block of
 * memory: exp_free() releases the answer with everything it points to.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#ifndef EXPONENTIAL_EXP_CLIENT_H
#define EXPONENTIAL_EXP_CLIENT_H

#include "exponential/exp_json.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EXP_CLIENT_VERSION "0.0.3"

/* The product name in the User-Agent header. */
#ifndef EXP_CLIENT_NAME
#define EXP_CLIENT_NAME "exponentialcms-client-win32"
#endif

/* An integer that is absent: pass it for an optional integer parameter; a null or absent integer field reads so. */
#define EXP_UNSET (-2147483647L - 1L)

typedef struct ExpClient ExpClient;

/*
 * Opens the network once per program: nothing to do for WinHTTP; Winsock (WSAStartup) and Mbed TLS for the legacy
 * build, which reads its root certificates from EXP_CA_FILE or cacert.pem next to the program on the first https://
 * request. Returns 0 and a message in exp_net_error() when something is missing; the first request calls it when
 * needed.
 */
int exp_net_open(void);
void exp_net_close(void);
const char *exp_net_error(void);
/* The transport this library was built with: "winhttp", "mbedtls" (the legacy build) or "plain". */
const char *exp_net_transport(void);

/*
 * The root certificates for https://, for every client of the program; call before the first request.
 * exp_net_set_ca_file(): a PEM file (NULL: the default: the file EXP_CA_FILE names, else cacert.pem next to the
 * program). exp_net_set_ca_pem(): PEM text in memory, kept by pointer. Both are for the legacy build (Mbed TLS); with
 * WinHTTP the system's certificate store is used and both return 0.
 */
int exp_net_set_ca_file(const char *path);
int exp_net_set_ca_pem(const char *pem);

/* base_url: "https://www.example.com" or a full ".../api/content/v1". NULL when out of memory or the URL is not valid. */
ExpClient *exp_client_new(const char *base_url);
void exp_client_free(ExpClient *client);

/* An API key (expk_...) or OAuth2 access token, sent as Authorization: Bearer. NULL: anonymous. */
void exp_client_set_api_key(ExpClient *client, const char *api_key);
/* The siteaccess, sent as X-Siteaccess. NULL: the one the host chooses. */
void exp_client_set_siteaccess(ExpClient *client, const char *siteaccess);
/* Seconds to wait for the server (default 30). */
void exp_client_set_timeout(ExpClient *client, int seconds);
/* 0 turns certificate verification off (only for a test installation with a self-signed certificate). */
void exp_client_set_verify(ExpClient *client, int verify);

/* The message of the last failure (network, TLS, HTTP status with the problem title, JSON). */
const char *exp_client_error(const ExpClient *client);
/* The HTTP status of the last answer, 0 when there was none. */
int exp_client_status(const ExpClient *client);
/* The X-Exponential-Schema of the last answer; when it differs from EXP_SCHEMA_HASH, regenerate the client. */
const char *exp_client_served_schema(const ExpClient *client);
/* The ETag of the last answer ("" when it had none); pass it as if_none_match to ask again only for a change. */
const char *exp_client_etag(const ExpClient *client);
/* 1 when the last answer was 304 Not Modified (the operation returned NULL: the copy of if_none_match is current). */
int exp_client_not_modified(const ExpClient *client);
/* The problem (RFC 9457, application/problem+json) of the last answer that was an error: its type, title, status,
 * detail, code and requestId; NULL when the last answer was not a problem. Valid until the next request. */
const struct ExpProblem *exp_client_problem(const ExpClient *client);

/* Releases an answer returned by an operation (NULL is allowed). */
void exp_free(void *answer);

/* The answer of an operation the contract gives no type for: the JSON as parsed. */
typedef struct ExpDocument {
    const ExpJson *raw;
} ExpDocument;

/* A GET of path (with its query, relative to the API root, e.g. "/version"); the parsed JSON or NULL. */
ExpDocument *exp_client_get(ExpClient *client, const char *path_and_query);
/* Any request: method "GET", "POST", "PUT", "PATCH" or "DELETE", path with its query, and the body as JSON text
 * (NULL: none); the parsed JSON of the answer or NULL. */
ExpDocument *exp_client_request(ExpClient *client, const char *method, const char *path_and_query,
                                const char *body_json);

#ifdef __cplusplus
}
#endif

#include "exponential/exp_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Resolves a URL alias ("/Fit-Healthy") to its content. The alias is sent as urlAlias and as the deprecated path:
 * a kernel before the 6.0.15 contract knows only path, a current one takes urlAlias when both are sent. */
ExpContent *exp_resolve(ExpClient *client, const char *alias, const char *lang, const char *image_aliases);

#ifdef __cplusplus
}
#endif

#endif
