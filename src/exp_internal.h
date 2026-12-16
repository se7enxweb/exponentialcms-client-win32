/*
 * exp_internal.h - what the hand-written core gives the generated code (exp_api.c) and the transports.
 * Not installed; not part of the API.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#ifndef EXPONENTIAL_EXP_INTERNAL_H
#define EXPONENTIAL_EXP_INTERNAL_H

#include "exponential/exp_client.h"

/* ---- a growing string: the path and query of a request */
typedef struct ExpUrl {
    char *s;
    unsigned long len;
    unsigned long cap;
    int failed;
    int has_query;
} ExpUrl;

void exp__url_init(ExpUrl *url);
void exp__url_add(ExpUrl *url, const char *literal);
void exp__url_seg_str(ExpUrl *url, const char *value);   /* one path segment, escaped */
void exp__url_seg_long(ExpUrl *url, long value);
void exp__url_q_str(ExpUrl *url, const char *name, const char *value);   /* nothing when value is NULL */
void exp__url_q_long(ExpUrl *url, const char *name, long value);         /* nothing when value is EXP_UNSET */
void exp__url_free(ExpUrl *url);

/* ---- a request: the parsed JSON of a 2xx answer in a new arena, or NULL with the client's error set */
const ExpJson *exp__get(ExpClient *client, ExpUrl *url, ExpArena **arena);

/* ---- an answer block: a struct of size bytes in arena that exp_free() releases with the arena */
void *exp__answer(ExpArena *arena, unsigned long size);
void exp__set_error(ExpClient *client, const char *message);

/* ---- readers for the generated decoders */
const char *exp__str(const ExpJson *object, const char *key);
long exp__long(const ExpJson *object, const char *key);
int exp__bool(const ExpJson *object, const char *key);
double exp__num(const ExpJson *object, const char *key, unsigned char *has);
const ExpJson *exp__node(const ExpJson *object, const char *key);    /* NULL for a JSON null */
const ExpJson *exp__obj(const ExpJson *object, const char *key);     /* the member when it is an object */
const ExpJson *exp__arr(const ExpJson *object, const char *key);     /* the member when it is an array */
const char **exp__strings(ExpArena *arena, const ExpJson *array, long *count);
long *exp__longs(ExpArena *arena, const ExpJson *array, long *count);
void **exp__list(ExpArena *arena, const ExpJson *array, long *count, void *(*decode)(ExpArena *, const ExpJson *));

/* ---- the transport: a socket (exp_net_mbedtls.c: Winsock or Watt-32 sockets, TLS through Mbed TLS) ... */
typedef struct ExpConn ExpConn;

ExpConn *exp__conn_open(const char *host, unsigned short port, int tls, int verify, int timeout,
                        char *error, int error_size);
long exp__conn_write(ExpConn *conn, const char *data, long len);
long exp__conn_read(ExpConn *conn, char *buffer, long size);   /* 0 at the end, -1 on an error */
void exp__conn_close(ExpConn *conn);

/* ---- ... or, with EXP_NATIVE_HTTP, a system HTTP stack that does the whole exchange (exp_net_winhttp.c) */
typedef struct ExpHttpRequest {
    const char *host;
    unsigned short port;
    int tls;
    int verify;
    int timeout;               /* seconds */
    const char *path;          /* the path and query on the host, escaped */
    const char *api_key;       /* NULL: anonymous */
    const char *siteaccess;    /* NULL: the host's choice */
    const char *user_agent;
} ExpHttpRequest;

/* The body of the answer (any status) in a malloc()ed, NUL-terminated buffer, its length, the status and the
 * X-Exponential-Schema header; NULL with a message in error when there is no answer. */
char *exp__http_native(const ExpHttpRequest *request, unsigned long *body_len, int *status,
                       char *served_schema, int schema_size, char *error, int error_size);

#endif
