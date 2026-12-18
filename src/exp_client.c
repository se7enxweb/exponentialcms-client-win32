/*
 * exp_client.c - the client: base URL, requests over HTTP/1.1 (GET, POST, PUT, PATCH, DELETE with a JSON body,
 * If-None-Match and 304), answers and problems, readers for the generated decoders (C89).
 *
 * A copy of the portable core of the Exponential C clients (this file, exp_json.c, exp_internal.h and the
 * generator), unchanged but for this comment; the canonical copy is in exponentialcms-client-c (libexponentialcms),
 * see its CORE.md. EXP_NATIVE_HTTP hands the whole exchange to a transport that speaks HTTP itself
 * (WinHTTP) instead of a socket.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#include "exp_internal.h"

#define EXP_MAX_ANSWER (8UL * 1024UL * 1024UL)

struct ExpClient {
    char host[256];
    char base_path[256];
    unsigned short port;
    int tls;
    int verify;
    int timeout;
    char *api_key;
    char *siteaccess;
    int status;
    char served_schema[64];
    char etag[256];
    int not_modified;
    ExpArena *problem_arena;
    ExpProblem *problem;
    char error[256];
};

/* ------------------------------------------------------------------ client */

static char *dup_string(const char *s)
{
    char *copy;

    if (s == NULL) {
        return NULL;
    }
    copy = (char *) malloc(strlen(s) + 1);
    if (copy != NULL) {
        strcpy(copy, s);
    }
    return copy;
}

static int ends_with_api_root(const char *path)
{
    /* ".../api/content/v<digits>" */
    const char *v = strstr(path, "/api/content/v");
    const char *d;

    if (v == NULL) {
        return 0;
    }
    d = v + 14;
    if (*d == '\0') {
        return 0;
    }
    while (*d >= '0' && *d <= '9') {
        d++;
    }
    return *d == '\0' && strstr(v + 1, "/api/content/v") == NULL;
}

ExpClient *exp_client_new(const char *base_url)
{
    ExpClient *c;
    const char *p, *host_end, *port_start;
    unsigned long n;

    if (base_url == NULL) {
        return NULL;
    }
    c = (ExpClient *) calloc(1, sizeof(ExpClient));
    if (c == NULL) {
        return NULL;
    }
    c->verify = 1;
    c->timeout = 30;
    if (strncmp(base_url, "https://", 8) == 0) {
        c->tls = 1;
        c->port = 443;
        p = base_url + 8;
    } else if (strncmp(base_url, "http://", 7) == 0) {
        c->port = 80;
        p = base_url + 7;
    } else {
        free(c);
        return NULL;
    }
    host_end = p;
    while (*host_end != '\0' && *host_end != '/' && *host_end != ':') {
        host_end++;
    }
    n = (unsigned long) (host_end - p);
    if (n == 0 || n >= sizeof(c->host)) {
        free(c);
        return NULL;
    }
    memcpy(c->host, p, n);
    c->host[n] = '\0';
    if (*host_end == ':') {
        port_start = host_end + 1;
        c->port = (unsigned short) strtol(port_start, NULL, 10);
        host_end = port_start;
        while (*host_end >= '0' && *host_end <= '9') {
            host_end++;
        }
    }
    if (strlen(host_end) >= sizeof(c->base_path) - 20) {
        free(c);
        return NULL;
    }
    strcpy(c->base_path, host_end);
    n = (unsigned long) strlen(c->base_path);
    while (n > 0 && c->base_path[n - 1] == '/') {
        c->base_path[--n] = '\0';
    }
    if (!ends_with_api_root(c->base_path)) {
        strcat(c->base_path, "/api/content/v1");
    }
    return c;
}

void exp_client_free(ExpClient *client)
{
    if (client != NULL) {
        if (client->problem_arena != NULL) {
            exp_arena_free(client->problem_arena);
        }
        free(client->api_key);
        free(client->siteaccess);
        free(client);
    }
}

void exp_client_set_api_key(ExpClient *client, const char *api_key)
{
    free(client->api_key);
    client->api_key = dup_string(api_key);
}

void exp_client_set_siteaccess(ExpClient *client, const char *siteaccess)
{
    free(client->siteaccess);
    client->siteaccess = dup_string(siteaccess);
}

void exp_client_set_timeout(ExpClient *client, int seconds)
{
    client->timeout = seconds > 0 ? seconds : 30;
}

void exp_client_set_verify(ExpClient *client, int verify)
{
    client->verify = verify;
}

const char *exp_client_error(const ExpClient *client)
{
    return client->error;
}

int exp_client_status(const ExpClient *client)
{
    return client->status;
}

const char *exp_client_served_schema(const ExpClient *client)
{
    return client->served_schema;
}

const char *exp_client_etag(const ExpClient *client)
{
    return client->etag;
}

int exp_client_not_modified(const ExpClient *client)
{
    return client->not_modified;
}

const struct ExpProblem *exp_client_problem(const ExpClient *client)
{
    return client->problem;
}

void exp__set_error(ExpClient *client, const char *message)
{
    strncpy(client->error, message, sizeof(client->error) - 1);
    client->error[sizeof(client->error) - 1] = '\0';
}

/* ------------------------------------------------------------------ answers */

void *exp__answer(ExpArena *arena, unsigned long size)
{
    char *block = (char *) exp_arena_alloc(arena, size + 8);

    if (block == NULL) {
        return NULL;
    }
    *(ExpArena **) block = arena;
    return block + 8;
}

void exp_free(void *answer)
{
    if (answer != NULL) {
        exp_arena_free(*(ExpArena **) ((char *) answer - 8));
    }
}

/* ------------------------------------------------------------------ URLs */

void exp__url_init(ExpUrl *url)
{
    url->cap = 256;
    url->len = 0;
    url->failed = 0;
    url->has_query = 0;
    url->s = (char *) malloc(url->cap);
    if (url->s == NULL) {
        url->failed = 1;
    } else {
        url->s[0] = '\0';
    }
}

static void url_put(ExpUrl *url, const char *text, unsigned long n)
{
    char *grown;

    if (url->failed) {
        return;
    }
    if (url->len + n + 1 > url->cap) {
        while (url->len + n + 1 > url->cap) {
            url->cap *= 2;
        }
        grown = (char *) realloc(url->s, url->cap);
        if (grown == NULL) {
            url->failed = 1;
            return;
        }
        url->s = grown;
    }
    memcpy(url->s + url->len, text, n);
    url->len += n;
    url->s[url->len] = '\0';
}

void exp__url_add(ExpUrl *url, const char *literal)
{
    url_put(url, literal, (unsigned long) strlen(literal));
}

static void url_escape(ExpUrl *url, const char *value)
{
    static const char hex[] = "0123456789ABCDEF";
    char enc[3];
    const unsigned char *p;

    for (p = (const unsigned char *) value; *p != 0; p++) {
        if (isalnum(*p) && *p < 0x80) {
            url_put(url, (const char *) p, 1);
        } else if (*p == '-' || *p == '_' || *p == '.' || *p == '~') {
            url_put(url, (const char *) p, 1);
        } else {
            enc[0] = '%';
            enc[1] = hex[*p >> 4];
            enc[2] = hex[*p & 15];
            url_put(url, enc, 3);
        }
    }
}

void exp__url_seg_str(ExpUrl *url, const char *value)
{
    if (value == NULL) {
        url->failed = 1;
        return;
    }
    url_escape(url, value);
}

void exp__url_seg_long(ExpUrl *url, long value)
{
    char buf[24];

    sprintf(buf, "%ld", value);
    exp__url_add(url, buf);
}

void exp__url_q_str(ExpUrl *url, const char *name, const char *value)
{
    if (value == NULL) {
        return;
    }
    exp__url_add(url, url->has_query ? "&" : "?");
    url->has_query = 1;
    exp__url_add(url, name);
    exp__url_add(url, "=");
    url_escape(url, value);
}

void exp__url_q_long(ExpUrl *url, const char *name, long value)
{
    char buf[24];

    if (value == EXP_UNSET) {
        return;
    }
    sprintf(buf, "%ld", value);
    exp__url_q_str(url, name, buf);
}

void exp__url_q_bool(ExpUrl *url, const char *name, int value)
{
    if (value == -1) {
        return;
    }
    exp__url_q_str(url, name, value ? "true" : "false");
}

void exp__url_q_strs(ExpUrl *url, const char *name, const char *const *values, long count)
{
    long i;

    if (values == NULL || count <= 0) {
        return;
    }
    exp__url_add(url, url->has_query ? "&" : "?");
    url->has_query = 1;
    exp__url_add(url, name);
    exp__url_add(url, "=");
    for (i = 0; i < count; i++) {
        if (i > 0) {
            exp__url_add(url, ",");
        }
        if (values[i] != NULL) {
            url_escape(url, values[i]);
        }
    }
}

void exp__url_q_longs(ExpUrl *url, const char *name, const long *values, long count)
{
    char buf[24];
    long i;

    if (values == NULL || count <= 0) {
        return;
    }
    exp__url_add(url, url->has_query ? "&" : "?");
    url->has_query = 1;
    exp__url_add(url, name);
    exp__url_add(url, "=");
    for (i = 0; i < count; i++) {
        sprintf(buf, i > 0 ? ",%ld" : "%ld", values[i]);
        exp__url_add(url, buf);
    }
}

void exp__url_free(ExpUrl *url)
{
    free(url->s);
    url->s = NULL;
}

/* ------------------------------------------------------------------ HTTP */

#ifdef EXP_NATIVE_HTTP

/* One request through the transport's own HTTP stack (exp__http_native); the body in a new buffer, or NULL. */
static char *http_call(ExpClient *c, const char *method, const char *path, const char *body,
                       const char *if_none_match, unsigned long *body_len)
{
    ExpHttpRequest r;
    char *full, *answer;
    char agent[64];

    c->status = 0;
    c->served_schema[0] = '\0';
    c->etag[0] = '\0';
    c->error[0] = '\0';
    full = (char *) malloc(strlen(c->base_path) + strlen(path) + 1);
    if (full == NULL) {
        exp__set_error(c, "out of memory");
        return NULL;
    }
    strcpy(full, c->base_path);
    strcat(full, path);
    sprintf(agent, "%s/%s", EXP_CLIENT_NAME, EXP_CLIENT_VERSION);
    r.method = method;
    r.host = c->host;
    r.port = c->port;
    r.tls = c->tls;
    r.verify = c->verify;
    r.timeout = c->timeout;
    r.path = full;
    r.api_key = c->api_key;
    r.siteaccess = c->siteaccess;
    r.user_agent = agent;
    r.body = body;
    r.body_len = body != NULL ? (unsigned long) strlen(body) : 0UL;
    r.if_none_match = if_none_match;
    r.etag = c->etag;
    r.etag_size = (int) sizeof(c->etag);
    answer = exp__http_native(&r, body_len, &c->status, c->served_schema, (int) sizeof(c->served_schema),
                              c->error, (int) sizeof(c->error));
    free(full);
    return answer;
}

#else

typedef struct {
    char *data;
    unsigned long len;
    unsigned long cap;
} ExpBuf;

static int buf_put(ExpBuf *b, const char *data, unsigned long n)
{
    char *grown;
    unsigned long cap;

    if (b->len + n + 1 > b->cap) {
        cap = b->cap == 0 ? 8192UL : b->cap;
        while (b->len + n + 1 > cap) {
            cap *= 2;
        }
        if (cap > EXP_MAX_ANSWER + 65536UL) {
            return 0;
        }
        grown = (char *) realloc(b->data, cap);
        if (grown == NULL) {
            return 0;
        }
        b->data = grown;
        b->cap = cap;
    }
    memcpy(b->data + b->len, data, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 1;
}

static int header_is(const char *line, const char *name)
{
    unsigned long n = (unsigned long) strlen(name);
    unsigned long i;

    for (i = 0; i < n; i++) {
        if (line[i] == '\0' || tolower((unsigned char) line[i]) != tolower((unsigned char) name[i])) {
            return 0;
        }
    }
    return line[n] == ':';
}

static const char *header_value(const char *line)
{
    const char *v = strchr(line, ':') + 1;

    while (*v == ' ' || *v == '\t') {
        v++;
    }
    return v;
}

/* Decodes a chunked body in place; returns the decoded length or -1. */
static long dechunk(char *body, unsigned long len)
{
    char *in = body, *out = body, *end = body + len;
    unsigned long size;

    for (;;) {
        char *line_end = in;
        while (line_end < end - 1 && !(line_end[0] == '\r' && line_end[1] == '\n')) {
            line_end++;
        }
        if (line_end >= end - 1) {
            return -1;
        }
        size = strtoul(in, NULL, 16);
        in = line_end + 2;
        if (size == 0) {
            return (long) (out - body);
        }
        if ((unsigned long) (end - in) < size) {
            return -1;
        }
        memmove(out, in, size);
        out += size;
        in += size;
        if (end - in >= 2 && in[0] == '\r' && in[1] == '\n') {
            in += 2;
        }
    }
}

/* One request; the body of the answer (any status) in a new buffer the caller frees, or NULL with the error set. */
static char *http_call(ExpClient *c, const char *method, const char *path, const char *request_body,
                       const char *if_none_match, unsigned long *body_len)
{
    ExpConn *conn;
    ExpBuf req, resp;
    char chunk[2048];
    char line[512];
    long n;
    char *head_end, *p, *eol, *body;
    int chunked = 0;
    long decoded;

    memset(&req, 0, sizeof(req));
    memset(&resp, 0, sizeof(resp));
    c->status = 0;
    c->served_schema[0] = '\0';
    c->etag[0] = '\0';
    c->error[0] = '\0';

    sprintf(line, "%.10s %.200s", method, c->base_path);
    if (!buf_put(&req, line, (unsigned long) strlen(line)) || !buf_put(&req, path, (unsigned long) strlen(path))) {
        exp__set_error(c, "out of memory");
        free(req.data);
        return NULL;
    }
    sprintf(line, " HTTP/1.1\r\nHost: %.200s", c->host);
    buf_put(&req, line, (unsigned long) strlen(line));
    if ((c->tls && c->port != 443) || (!c->tls && c->port != 80)) {
        sprintf(line, ":%u", (unsigned) c->port);
        buf_put(&req, line, (unsigned long) strlen(line));
    }
    sprintf(line, "\r\nUser-Agent: %s/%s\r\nAccept: application/json\r\nConnection: close\r\n",
            EXP_CLIENT_NAME, EXP_CLIENT_VERSION);
    buf_put(&req, line, (unsigned long) strlen(line));
    if (c->api_key != NULL) {
        buf_put(&req, "Authorization: Bearer ", 22);
        buf_put(&req, c->api_key, (unsigned long) strlen(c->api_key));
        buf_put(&req, "\r\n", 2);
    }
    if (c->siteaccess != NULL) {
        buf_put(&req, "X-Siteaccess: ", 14);
        buf_put(&req, c->siteaccess, (unsigned long) strlen(c->siteaccess));
        buf_put(&req, "\r\n", 2);
    }
    if (if_none_match != NULL) {
        buf_put(&req, "If-None-Match: ", 15);
        buf_put(&req, if_none_match, (unsigned long) strlen(if_none_match));
        buf_put(&req, "\r\n", 2);
    }
    if (request_body != NULL) {
        sprintf(line, "Content-Type: application/json\r\nContent-Length: %lu\r\n",
                (unsigned long) strlen(request_body));
        buf_put(&req, line, (unsigned long) strlen(line));
    } else if (strcmp(method, "GET") != 0) {
        buf_put(&req, "Content-Length: 0\r\n", 19);
    }
    if (!buf_put(&req, "\r\n", 2) || (request_body != NULL
                                        && !buf_put(&req, request_body, (unsigned long) strlen(request_body)))) {
        exp__set_error(c, "out of memory");
        free(req.data);
        return NULL;
    }

    conn = exp__conn_open(c->host, c->port, c->tls, c->verify, c->timeout, c->error, (int) sizeof(c->error));
    if (conn == NULL) {
        free(req.data);
        return NULL;
    }
    if (exp__conn_write(conn, req.data, (long) req.len) != (long) req.len) {
        exp__set_error(c, "could not send the request");
        exp__conn_close(conn);
        free(req.data);
        return NULL;
    }
    free(req.data);
    while ((n = exp__conn_read(conn, chunk, (long) sizeof(chunk))) > 0) {
        if (!buf_put(&resp, chunk, (unsigned long) n)) {
            exp__set_error(c, "the answer is too large or memory is short");
            exp__conn_close(conn);
            free(resp.data);
            return NULL;
        }
    }
    exp__conn_close(conn);
    if (n < 0 && resp.len == 0) {
        exp__set_error(c, "the connection failed while reading");
        free(resp.data);
        return NULL;
    }
    if (resp.data == NULL || (head_end = strstr(resp.data, "\r\n\r\n")) == NULL) {
        exp__set_error(c, "no HTTP answer");
        free(resp.data);
        return NULL;
    }
    *head_end = '\0';
    body = head_end + 4;

    /* status line: HTTP/1.x NNN text */
    p = strchr(resp.data, ' ');
    c->status = p != NULL ? atoi(p + 1) : 0;
    for (p = strstr(resp.data, "\r\n"); p != NULL; p = eol) {
        p += 2;
        eol = strstr(p, "\r\n");
        if (eol != NULL) {
            *eol = '\0';
        }
        if (header_is(p, "X-Exponential-Schema")) {
            strncpy(c->served_schema, header_value(p), sizeof(c->served_schema) - 1);
            c->served_schema[sizeof(c->served_schema) - 1] = '\0';
        } else if (header_is(p, "ETag")) {
            strncpy(c->etag, header_value(p), sizeof(c->etag) - 1);
            c->etag[sizeof(c->etag) - 1] = '\0';
        } else if (header_is(p, "Transfer-Encoding") && strstr(header_value(p), "chunked") != NULL) {
            chunked = 1;
        }
        if (eol == NULL) {
            break;
        }
        *eol = '\r';
    }
    *body_len = resp.len - (unsigned long) (body - resp.data);
    if (chunked) {
        decoded = dechunk(body, *body_len);
        if (decoded < 0) {
            exp__set_error(c, "a broken chunked answer");
            free(resp.data);
            return NULL;
        }
        *body_len = (unsigned long) decoded;
    }
    memmove(resp.data, body, *body_len);
    resp.data[*body_len] = '\0';
    return resp.data;
}

#endif

const ExpJson *exp__call(ExpClient *client, const char *method, ExpUrl *url, const char *body,
                         const char *if_none_match, ExpArena **arena)
{
    char *answer;
    unsigned long len = 0;
    const ExpJson *root;
    char message[200];
    const char *title, *detail;

    *arena = NULL;
    client->not_modified = 0;
    client->problem = NULL;
    if (client->problem_arena != NULL) {
        exp_arena_free(client->problem_arena);
        client->problem_arena = NULL;
    }
    if (url->failed) {
        client->status = 0;
        exp__set_error(client, "out of memory, or a required parameter is missing");
        return NULL;
    }
    answer = http_call(client, method, url->s, body, if_none_match, &len);
    if (answer == NULL) {
        return NULL;
    }
    if (client->status == 304) {
        /* If-None-Match: the copy the caller has is current */
        free(answer);
        client->not_modified = 1;
        exp__set_error(client, "HTTP 304: not modified");
        return NULL;
    }
    *arena = exp_arena_new();
    if (*arena == NULL) {
        exp__set_error(client, "out of memory");
        free(answer);
        return NULL;
    }
    root = exp_json_parse(*arena, answer, len, message, (int) sizeof(message));
    free(answer);
    if (client->status < 200 || client->status >= 300) {
        /* an RFC 9457 problem: its title and detail are the message, and exp_client_problem() has all of it */
        title = exp__str(root, "title");
        detail = exp__str(root, "detail");
        sprintf(message, "HTTP %d%s%.80s%s%.100s", client->status, title != NULL ? ": " : "", title != NULL ? title : "",
                detail != NULL ? " - " : "", detail != NULL ? detail : "");
        exp__set_error(client, message);
        if (root != NULL && root->type == EXP_JSON_OBJECT) {
            client->problem_arena = *arena;
            client->problem = (ExpProblem *) exp__dec_problem(*arena, root);
            if (client->problem == NULL) {
                client->problem_arena = NULL;
                exp_arena_free(*arena);
            }
        } else {
            exp_arena_free(*arena);
        }
        *arena = NULL;
        return NULL;
    }
    if (root == NULL) {
        exp__set_error(client, message);
        exp_arena_free(*arena);
        *arena = NULL;
        return NULL;
    }
    return root;
}

const ExpJson *exp__get(ExpClient *client, ExpUrl *url, ExpArena **arena)
{
    return exp__call(client, "GET", url, NULL, NULL, arena);
}

ExpDocument *exp_client_get(ExpClient *client, const char *path_and_query)
{
    return exp_client_request(client, "GET", path_and_query, NULL);
}

ExpContent *exp_resolve(ExpClient *client, const char *alias, const char *lang, const char *image_aliases)
{
    /* urlAlias for a current kernel, path for one before the 6.0.15 contract (urlAlias wins when both are sent) */
    return exp_resolve_path(client, alias, alias, lang, image_aliases, NULL);
}

ExpDocument *exp_client_request(ExpClient *client, const char *method, const char *path_and_query,
                                const char *body_json)
{
    ExpUrl url;
    ExpArena *arena;
    const ExpJson *root;
    ExpDocument *doc;

    exp__url_init(&url);
    exp__url_add(&url, path_and_query);
    root = exp__call(client, method, &url, body_json, NULL, &arena);
    exp__url_free(&url);
    if (root == NULL) {
        return NULL;
    }
    doc = (ExpDocument *) exp__answer(arena, sizeof(ExpDocument));
    if (doc == NULL) {
        exp_arena_free(arena);
        exp__set_error(client, "out of memory");
        return NULL;
    }
    doc->raw = root;
    return doc;
}

/* ------------------------------------------------------------------ readers */

const ExpJson *exp__node(const ExpJson *object, const char *key)
{
    const ExpJson *n = exp_json_get(object, key);
    return n != NULL && n->type != EXP_JSON_NULL ? n : NULL;
}

const ExpJson *exp__obj(const ExpJson *object, const char *key)
{
    const ExpJson *n = exp_json_get(object, key);
    return n != NULL && n->type == EXP_JSON_OBJECT ? n : NULL;
}

const ExpJson *exp__arr(const ExpJson *object, const char *key)
{
    const ExpJson *n = exp_json_get(object, key);
    return n != NULL && n->type == EXP_JSON_ARRAY ? n : NULL;
}

const char *exp__str(const ExpJson *object, const char *key)
{
    return exp_json_string(exp_json_get(object, key), NULL);
}

long exp__long(const ExpJson *object, const char *key)
{
    return exp_json_long(exp_json_get(object, key), EXP_UNSET);
}

int exp__bool(const ExpJson *object, const char *key)
{
    return exp_json_bool(exp_json_get(object, key), -1);
}

double exp__num(const ExpJson *object, const char *key, unsigned char *has)
{
    const ExpJson *n = exp_json_get(object, key);

    *has = (unsigned char) (n != NULL && n->type == EXP_JSON_NUMBER);
    return *has ? n->number : 0.0;
}

const char **exp__strings(ExpArena *arena, const ExpJson *array, long *count)
{
    const char **list;
    const ExpJson *e;
    long i = 0;

    *count = 0;
    if (array == NULL || array->type != EXP_JSON_ARRAY) {
        return NULL;
    }
    list = (const char **) exp_arena_alloc(arena, (unsigned long) (array->count + 1) * sizeof(char *));
    if (list == NULL) {
        return NULL;
    }
    for (e = array->child; e != NULL; e = e->next) {
        if (e->type == EXP_JSON_STRING) {
            list[i++] = e->string;
        }
    }
    *count = i;
    return list;
}

long *exp__longs(ExpArena *arena, const ExpJson *array, long *count)
{
    long *list;
    const ExpJson *e;
    long i = 0;

    *count = 0;
    if (array == NULL || array->type != EXP_JSON_ARRAY) {
        return NULL;
    }
    list = (long *) exp_arena_alloc(arena, (unsigned long) (array->count + 1) * sizeof(long));
    if (list == NULL) {
        return NULL;
    }
    for (e = array->child; e != NULL; e = e->next) {
        if (e->type == EXP_JSON_NUMBER) {
            list[i++] = exp_json_long(e, EXP_UNSET);
        }
    }
    *count = i;
    return list;
}

void **exp__list(ExpArena *arena, const ExpJson *array, long *count, void *(*decode)(ExpArena *, const ExpJson *))
{
    void **list;
    void *item;
    const ExpJson *e;
    long i = 0;

    *count = 0;
    if (array == NULL || array->type != EXP_JSON_ARRAY) {
        return NULL;
    }
    list = (void **) exp_arena_alloc(arena, (unsigned long) (array->count + 1) * sizeof(void *));
    if (list == NULL) {
        return NULL;
    }
    for (e = array->child; e != NULL; e = e->next) {
        item = decode(arena, e);
        if (item != NULL) {
            list[i++] = item;
        }
    }
    *count = i;
    return list;
}
