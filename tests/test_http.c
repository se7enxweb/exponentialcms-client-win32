/*
 * test_http.c - the portable core's HTTP/1.1 against a mock server in memory: this file is the transport
 * (exp__conn_open, _write, _read, _close), so the request the core writes is what the mock server reads, and its
 * answer is what the core parses, with no network and no TLS. The socket transports of the client (Watt-32 or
 * Winsock with Mbed TLS) carry the same bytes. It checks the request (method, path, query escaping, comma separated
 * lists, the API key and the siteaccess, a POST with a JSON body and its Content-Type and Content-Length, a POST
 * without one, If-None-Match, /resolve with urlAlias and path), and the answers: a plain body with
 * X-Exponential-Schema and an ETag, a chunked body, 304 Not Modified, and RFC 9457 problems for 401, 403 and 404,
 * decoded. The same checks as the mock server test of exponentialcms-client-c, where the canonical core is.
 *
 * Built on the host with the core's sources instead of the library (which holds tests/stub_net.c there), and run
 * from the top of the source tree: it reads tests/fixtures/.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "exp_internal.h"

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

/* ------------------------------------------------------------------ the mock server */

static char *slurp(const char *path, long *len)
{
    FILE *f = fopen(path, "rb");
    char *data;
    long n;

    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = (char *) malloc((size_t) n + 1);
    if (data == NULL || fread(data, 1, (size_t) n, f) != (size_t) n) {
        fclose(f);
        free(data);
        return NULL;
    }
    data[n] = '\0';
    fclose(f);
    *len = n;
    return data;
}

/* A growing buffer: the request the core writes, the answer it reads. */
typedef struct Buf {
    char *s;
    long len;
    long cap;
} Buf;

static void put(Buf *b, const char *data, long len)
{
    if (b->len + len + 1 > b->cap) {
        b->cap = (b->len + len + 1) * 2;
        b->s = (char *) realloc(b->s, (size_t) b->cap);
        if (b->s == NULL) {
            printf("FAIL out of memory\n");
            exit(1);
        }
    }
    memcpy(b->s + b->len, data, (size_t) len);
    b->len += len;
    b->s[b->len] = '\0';
}

static void puts_(Buf *b, const char *text)
{
    put(b, text, (long) strlen(text));
}

static int starts_with(const char *text, const char *start)
{
    return strncmp(text, start, strlen(start)) == 0;
}

static int has_header(const char *request, const char *line)
{
    const char *p;
    size_t n = strlen(line), i;

    for (p = strstr(request, "\r\n"); p != NULL; p = strstr(p + 2, "\r\n")) {
        for (i = 0; i < n && p[2 + i] != '\0' && tolower((unsigned char) p[2 + i]) == tolower((unsigned char) line[i]);
             i++) {
        }
        if (i == n && p[2 + n] == '\r') {
            return 1;
        }
    }
    return 0;
}

static void answer(Buf *out, int status, const char *reason, const char *fixture, const char *problem, int chunked)
{
    char head[512];
    char *body = NULL;
    long len = 0, i, n;

    if (fixture != NULL) {
        body = slurp(fixture, &len);
    }
    if (body == NULL) {
        body = (char *) malloc(512);
        sprintf(body, "{\"type\":\"about:blank\",\"title\":\"%s\",\"status\":%d,\"detail\":\"%s\",\"code\":\"%s\"}",
                reason, status, problem != NULL ? problem : "no fixture",
                status == 401 ? "unauthorized" : status == 403 ? "forbidden" : "not_found");
        len = (long) strlen(body);
    }
    sprintf(head, "HTTP/1.1 %d %s\r\nContent-Type: application/%s\r\nX-Exponential-Schema: %s\r\n%s"
            "Connection: close\r\n", status, reason, status < 300 ? "json" : "problem+json", EXP_SCHEMA_HASH,
            status < 300 ? "ETag: \"v1\"\r\n" : "");
    puts_(out, head);
    if (chunked) {
        puts_(out, "Transfer-Encoding: chunked\r\n\r\n");
        for (i = 0; i < len; i += n) {
            n = len - i < 100 ? len - i : 100;
            sprintf(head, "%lx\r\n", n);
            puts_(out, head);
            put(out, body + i, n);
            puts_(out, "\r\n");
        }
        puts_(out, "0\r\n\r\n");
    } else {
        sprintf(head, "Content-Length: %ld\r\n\r\n", len);
        puts_(out, head);
        put(out, body, len);
    }
    free(body);
}

static void send_text(Buf *out, const char *json)
{
    char head[200];

    sprintf(head, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %ld\r\nConnection: close\r\n\r\n",
            (long) strlen(json));
    puts_(out, head);
    puts_(out, json);
}

/* The server's answer to one whole request. */
static void serve(const char *request, Buf *out)
{
    char method[16], path[1024];
    const char *head_end = strstr(request, "\r\n\r\n");
    const char *body = head_end != NULL ? head_end + 4 : "";

    method[0] = '\0';
    path[0] = '\0';
    sscanf(request, "%15s %1000s HTTP/1.1", method, path);
    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/version") == 0
        && has_header(request, "If-None-Match: \"v1\"")) {
        puts_(out, "HTTP/1.1 304 Not Modified\r\nETag: \"v1\"\r\nConnection: close\r\n\r\n");
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/version") == 0
               && has_header(request, "Accept: application/json")) {
        answer(out, 200, "OK", "tests/fixtures/version.json", NULL, 0);
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/locations/2/children?limit=2") == 0) {
        answer(out, 200, "OK", "tests/fixtures/children.json", NULL, 1);
    } else if (strcmp(method, "GET") == 0
               && strcmp(path, "/api/content/v1/search?q=caf%C3%A9%20%26%20tea&limit=5") == 0) {
        answer(out, 200, "OK", "tests/fixtures/children.json", NULL, 0);
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/resolve?urlAlias=%2FAbout&path=%2FAbout") == 0) {
        /* urlAlias for a current kernel and path for an older one, both sent */
        answer(out, 200, "OK", "tests/fixtures/content.json", NULL, 0);
    } else if (strcmp(method, "GET") == 0
               && strcmp(path, "/api/content/v1/access/check?functions=content%2Fread,content%2Fedit") == 0) {
        answer(out, 403, "Forbidden", NULL, "not allowed for this user", 0);
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/content/v1/editorial/objects/90/drafts") == 0
               && has_header(request, "Content-Type: application/json")
               && has_header(request, "Content-Length: 37")
               && strcmp(body, "{\"fromVersion\":3,\"language\":\"eng-GB\"}") == 0) {
        send_text(out, "{\"objectId\":90,\"version\":4,\"status\":\"draft\",\"mine\":true,\"languages\":[\"eng-GB\"]}");
    } else if (strcmp(method, "POST") == 0
               && strcmp(path, "/api/content/v1/editorial/objects/90/versions/4/publish") == 0
               && has_header(request, "Content-Length: 0") && body[0] == '\0') {
        send_text(out, "{\"objectId\":90,\"version\":4,\"status\":\"published\"}");
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/content/90") == 0) {
        if (has_header(request, "Authorization: Bearer expk_test") && has_header(request, "X-Siteaccess: site")) {
            answer(out, 200, "OK", "tests/fixtures/content.json", NULL, 1);
        } else {
            answer(out, 401, "Unauthorized", NULL, "an API key is needed", 0);
        }
    } else {
        answer(out, 404, "Not Found", NULL, "no such path", 0);
    }
}

/* ------------------------------------------------------------------ the transport: the mock server in memory */

struct ExpConn {
    Buf request;
    Buf answer;
    long read_at;
    int served;
};

static char last_request[8192];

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
    return "memory";
}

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

ExpConn *exp__conn_open(const char *host, unsigned short port, int tls, int verify, int timeout,
                        char *error, int error_size)
{
    ExpConn *conn;

    (void) tls;
    (void) verify;
    (void) timeout;
    if (strcmp(host, "127.0.0.1") != 0 || port != 8080) {
        strncpy(error, "could not connect (nothing listens there)", (size_t) error_size - 1);
        error[error_size - 1] = '\0';
        return NULL;
    }
    conn = (ExpConn *) calloc(1, sizeof(ExpConn));
    return conn;
}

long exp__conn_write(ExpConn *conn, const char *data, long len)
{
    put(&conn->request, data, len);
    return len;
}

long exp__conn_read(ExpConn *conn, char *buffer, long size)
{
    long n;

    if (!conn->served) {
        /* the core writes the whole request before it reads */
        conn->served = 1;
        strncpy(last_request, conn->request.s != NULL ? conn->request.s : "", sizeof(last_request) - 1);
        last_request[sizeof(last_request) - 1] = '\0';
        serve(conn->request.s != NULL ? conn->request.s : "", &conn->answer);
    }
    n = conn->answer.len - conn->read_at;
    if (n > size) {
        n = size;
    }
    if (n > 37) {
        n = 37;   /* small pieces: the core must put the answer together */
    }
    if (n > 0) {
        memcpy(buffer, conn->answer.s + conn->read_at, (size_t) n);
        conn->read_at += n;
    }
    return n;
}

void exp__conn_close(ExpConn *conn)
{
    if (conn != NULL) {
        free(conn->request.s);
        free(conn->answer.s);
        free(conn);
    }
}

char *exp__http_native(const ExpHttpRequest *request, unsigned long *body_len, int *status,
                       char *served_schema, int schema_size, char *error, int error_size)
{
    (void) request;
    (void) body_len;
    (void) served_schema;
    (void) schema_size;
    *status = 0;
    strncpy(error, "the test is built without EXP_NATIVE_HTTP", (size_t) error_size - 1);
    error[error_size - 1] = '\0';
    return NULL;
}

/* ------------------------------------------------------------------ the tests */

int main(void)
{
    ExpClient *c;
    ExpVersion *v;
    ExpContentPage *page;
    ExpContent *content;
    ExpEditorialVersion *draft;
    ExpEditorialScheduleResult *published;
    ExpAccessChecks *checks;
    ExpDocument *doc;
    const ExpProblem *problem;
    const char *functions[2];
    char etag[64];

    printf("transport %s\n", exp_net_transport());
    c = exp_client_new("http://127.0.0.1:8080");
    CHECK(c != NULL);
    if (c == NULL) {
        return 1;
    }

    /* a plain body and the served schema */
    v = exp_get_version(c, NULL);
    CHECK(v != NULL);
    if (v != NULL) {
        CHECK(strcmp(v->kernel, "6.0.15stable") == 0);
        CHECK(v->classes == 95);
    } else {
        printf("  %s\n", exp_client_error(c));
    }
    CHECK(starts_with(last_request, "GET /api/content/v1/version HTTP/1.1\r\n"));
    CHECK(strstr(last_request, "If-None-Match") == NULL && strstr(last_request, "Content-Type") == NULL);
    CHECK(exp_client_status(c) == 200);
    CHECK(strcmp(exp_client_served_schema(c), EXP_SCHEMA_HASH) == 0);
    CHECK(strcmp(exp_client_etag(c), "\"v1\"") == 0 && !exp_client_not_modified(c));
    exp_free(v);

    /* If-None-Match with the ETag: 304, no answer, not modified, and not a problem */
    strcpy(etag, exp_client_etag(c));
    v = exp_get_version(c, etag);
    CHECK(v == NULL);
    CHECK(exp_client_status(c) == 304 && exp_client_not_modified(c));
    CHECK(exp_client_problem(c) == NULL);
    exp_free(v);

    /* a chunked body */
    page = exp_list_children(c, 2, NULL, NULL, 2, EXP_UNSET, NULL, NULL, NULL, NULL, EXP_UNSET, NULL);
    CHECK(page != NULL);
    if (page != NULL) {
        CHECK(page->items_count == 2 && page->total == 3);
        CHECK(strcmp(page->items[1]->name, "Gr\xC3\xBC\xC3\x9F" "e aus K\xC3\xB6ln \xF0\x9F\x98\x80") == 0);
    } else {
        printf("  %s\n", exp_client_error(c));
    }
    exp_free(page);

    /* the query, escaped */
    page = exp_search(c, "caf\xC3\xA9 & tea", NULL, EXP_UNSET, NULL, NULL, 5, EXP_UNSET, NULL, NULL);
    CHECK(page != NULL && page->items_count == 2);
    exp_free(page);

    /* without the API key: a 401 problem with its title and detail */
    content = exp_get_content(c, 90, NULL, NULL, NULL);
    CHECK(content == NULL);
    CHECK(exp_client_status(c) == 401);
    CHECK(strstr(exp_client_error(c), "HTTP 401: Unauthorized - an API key is needed") != NULL);
    problem = exp_client_problem(c);
    CHECK(problem != NULL);
    if (problem != NULL) {
        CHECK(problem->status == 401 && strcmp(problem->code, "unauthorized") == 0);
        CHECK(strcmp(problem->title, "Unauthorized") == 0 && strcmp(problem->detail, "an API key is needed") == 0);
    }

    /* with the API key and the siteaccess */
    exp_client_set_api_key(c, "expk_test");
    exp_client_set_siteaccess(c, "site");
    content = exp_get_content(c, 90, NULL, NULL, NULL);
    CHECK(content != NULL);
    if (content != NULL) {
        CHECK(content->id == 90 && content->location != NULL && content->location->id == 92);
        CHECK(strcmp(exp_json_string(exp_json_get(exp_json_get(content->fields, "body"), "text"), ""), "Hello") == 0);
    } else {
        printf("  %s\n", exp_client_error(c));
    }
    exp_free(content);

    /* /resolve: the alias as urlAlias and as path */
    content = exp_resolve(c, "/About", NULL, NULL);
    CHECK(content != NULL && content->id == 90);
    exp_free(content);

    /* a POST with a JSON body: the method, Content-Type, Content-Length and the body as sent */
    draft = exp_editorial_drafts_create(c, 90, "{\"fromVersion\":3,\"language\":\"eng-GB\"}");
    CHECK(draft != NULL);
    if (draft != NULL) {
        CHECK(draft->object_id == 90 && draft->version == 4 && strcmp(draft->status, "draft") == 0);
        CHECK(draft->mine == 1 && draft->languages_count == 1);
    } else {
        printf("  %s\n", exp_client_error(c));
    }
    CHECK(starts_with(last_request, "POST /api/content/v1/editorial/objects/90/drafts HTTP/1.1\r\n"));
    CHECK(has_header(last_request, "Content-Type: application/json"));
    exp_free(draft);

    /* a POST without a body: Content-Length 0 */
    published = exp_editorial_drafts_publish(c, 90, 4, NULL);
    CHECK(published != NULL);
    if (published == NULL) {
        printf("  %s\n", exp_client_error(c));
    }
    CHECK(strstr(last_request, "Content-Type") == NULL);
    exp_free(published);

    /* the generic request: any method, path and body */
    doc = exp_client_request(c, "POST", "/editorial/objects/90/drafts", "{\"fromVersion\":3,\"language\":\"eng-GB\"}");
    CHECK(doc != NULL && exp_json_long(exp_json_get(doc->raw, "version"), 0) == 4);
    exp_free(doc);

    /* a list parameter, comma separated, and a 403 problem */
    functions[0] = "content/read";
    functions[1] = "content/edit";
    checks = exp_access_check(c, functions, 2, NULL);
    CHECK(checks == NULL);
    CHECK(exp_client_status(c) == 403 && !exp_client_not_modified(c));
    problem = exp_client_problem(c);
    CHECK(problem != NULL && problem->status == 403 && strcmp(problem->code, "forbidden") == 0);

    /* a 404 problem, and any path through exp_client_get() */
    CHECK(exp_client_get(c, "/nothing") == NULL);
    CHECK(exp_client_status(c) == 404);
    CHECK(strstr(exp_client_error(c), "Not Found") != NULL);
    CHECK(exp_client_problem(c) != NULL && exp_client_problem(c)->status == 404);
    exp_client_free(c);

    /* nothing listens there: a network error, no status */
    c = exp_client_new("http://127.0.0.1:1");
    CHECK(exp_get_version(c, NULL) == NULL);
    CHECK(exp_client_status(c) == 0 && exp_client_error(c)[0] != '\0');
    exp_client_free(c);

    if (failures != 0) {
        printf("FAIL %d checks\n", failures);
        return 1;
    }
    printf("PASS the core against the mock server\n");
    return 0;
}
