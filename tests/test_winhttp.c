/*
 * test_winhttp.c - the WinHTTP transport against a mock server: a Winsock server on 127.0.0.1 in a thread of this
 * test, and the library as built (WinHTTP) talking to it. It checks what WinHTTP sends for the core (the method, the
 * JSON body with Content-Type: application/json, If-None-Match) and what it hands back (the status, the
 * X-Exponential-Schema header, the ETag, the body of a 200, of a 304 and of a problem). Windows only; run by ctest
 * in the MSVC job, from the top of the source tree.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "exponential/exp_client.h"

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static SOCKET listener = INVALID_SOCKET;

static void send_all(SOCKET s, const char *data, int len)
{
    int n;

    while (len > 0 && (n = send(s, data, len, 0)) > 0) {
        data += n;
        len -= n;
    }
}

static int has_header(const char *request, const char *line)
{
    const char *p;
    size_t n = strlen(line), i;

    for (p = strstr(request, "\r\n"); p != NULL; p = strstr(p + 2, "\r\n")) {
        for (i = 0; i < n && p[2 + i] != '\0'; i++) {
            if (tolower((unsigned char) p[2 + i]) != tolower((unsigned char) line[i])) {
                break;
            }
        }
        if (i == n && p[2 + n] == '\r') {
            return 1;
        }
    }
    return 0;
}

static void reply(SOCKET s, int status, const char *reason, const char *type, const char *extra, const char *body)
{
    char head[512];

    sprintf(head, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nX-Exponential-Schema: %s\r\n%sContent-Length: %d\r\n"
            "Connection: close\r\n\r\n", status, reason, type, EXP_SCHEMA_HASH, extra, (int) strlen(body));
    send_all(s, head, (int) strlen(head));
    send_all(s, body, (int) strlen(body));
}

static void problem(SOCKET s, int status, const char *reason, const char *code)
{
    char body[300];

    sprintf(body, "{\"type\":\"about:blank\",\"title\":\"%s\",\"status\":%d,\"detail\":\"mock\",\"code\":\"%s\"}",
            reason, status, code);
    reply(s, status, reason, "application/problem+json", "", body);
}

/* One request per connection: the head, then Content-Length bytes of body. */
static DWORD WINAPI serve(LPVOID unused)
{
    static char request[16384];
    char method[16], path[1024];
    const char *head_end, *body, *cl;
    int got, n, want;
    SOCKET s;

    (void) unused;
    for (;;) {
        s = accept(listener, NULL, NULL);
        if (s == INVALID_SOCKET) {
            return 0;
        }
        got = 0;
        want = -1;
        while (got < (int) sizeof(request) - 1 && (n = recv(s, request + got, (int) sizeof(request) - 1 - got, 0)) > 0) {
            got += n;
            request[got] = '\0';
            head_end = strstr(request, "\r\n\r\n");
            if (head_end != NULL && want < 0) {
                cl = strstr(request, "Content-Length: ");
                want = (int) (head_end + 4 - request) + (cl != NULL && cl < head_end ? atoi(cl + 16) : 0);
            }
            if (want >= 0 && got >= want) {
                break;
            }
        }
        request[got] = '\0';
        head_end = strstr(request, "\r\n\r\n");
        body = head_end != NULL ? head_end + 4 : "";
        method[0] = '\0';
        path[0] = '\0';
        sscanf(request, "%15s %1000s HTTP/1.1", method, path);
        if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/version") == 0
            && has_header(request, "If-None-Match: \"v1\"")) {
            send_all(s, "HTTP/1.1 304 Not Modified\r\nETag: \"v1\"\r\nConnection: close\r\n\r\n", 60);
        } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/version") == 0
                   && has_header(request, "Accept: application/json")
                   && strstr(request, "If-None-Match") == NULL && strstr(request, "Content-Type") == NULL) {
            reply(s, 200, "OK", "application/json", "ETag: \"v1\"\r\n",
                  "{\"kernel\":\"6.0.15stable\",\"api\":1,\"siteaccess\":\"site\",\"classes\":95}");
        } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/content/v1/editorial/objects/90/drafts") == 0
                   && has_header(request, "Content-Type: application/json")
                   && has_header(request, "Content-Length: 37")
                   && strcmp(body, "{\"fromVersion\":3,\"language\":\"eng-GB\"}") == 0) {
            reply(s, 200, "OK", "application/json", "",
                  "{\"objectId\":90,\"version\":4,\"status\":\"draft\",\"mine\":true,\"languages\":[\"eng-GB\"]}");
        } else if (strcmp(method, "POST") == 0
                   && strcmp(path, "/api/content/v1/editorial/objects/90/versions/4/publish") == 0
                   && strstr(request, "Content-Type") == NULL && body[0] == '\0') {
            reply(s, 200, "OK", "application/json", "", "{\"objectId\":90,\"version\":4,\"status\":\"published\"}");
        } else if (strcmp(method, "DELETE") == 0 && strcmp(path, "/api/content/v1/editorial/objects/90/lock") == 0) {
            problem(s, 403, "Forbidden", "forbidden");
        } else {
            problem(s, 404, "Not Found", "not_found");
        }
        closesocket(s);
    }
}

int main(void)
{
    WSADATA wsa;
    struct sockaddr_in addr;
    int len = (int) sizeof(addr);
    char base[64], etag[64];
    HANDLE thread;
    ExpClient *c;
    ExpVersion *v;
    ExpEditorialVersion *draft;
    ExpEditorialScheduleResult *published;
    ExpDocument *doc;
    const ExpProblem *p;

    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        printf("FAIL no Winsock\n");
        return 1;
    }
    listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (listener == INVALID_SOCKET || bind(listener, (struct sockaddr *) &addr, sizeof(addr)) != 0
        || listen(listener, 8) != 0 || getsockname(listener, (struct sockaddr *) &addr, &len) != 0) {
        printf("FAIL the mock server could not listen\n");
        return 1;
    }
    thread = CreateThread(NULL, 0, serve, NULL, 0, NULL);
    sprintf(base, "http://127.0.0.1:%u", (unsigned) ntohs(addr.sin_port));
    printf("transport %s, mock server %s\n", exp_net_transport(), base);
    CHECK(strcmp(exp_net_transport(), "winhttp") == 0);
    CHECK(exp_net_set_ca_file("cacert.pem") == 0 && exp_net_set_ca_pem("x") == 0);

    c = exp_client_new(base);
    CHECK(c != NULL);
    if (c == NULL) {
        return 1;
    }
    exp_client_set_timeout(c, 10);

    /* a GET: the status, the served schema and the ETag */
    v = exp_get_version(c, NULL);
    CHECK(v != NULL);
    if (v != NULL) {
        CHECK(strcmp(v->kernel, "6.0.15stable") == 0 && v->classes == 95);
    } else {
        printf("  %s\n", exp_client_error(c));
    }
    CHECK(exp_client_status(c) == 200);
    CHECK(strcmp(exp_client_served_schema(c), EXP_SCHEMA_HASH) == 0);
    CHECK(strcmp(exp_client_etag(c), "\"v1\"") == 0);
    exp_free(v);

    /* If-None-Match: 304, not modified */
    strcpy(etag, exp_client_etag(c));
    v = exp_get_version(c, etag);
    CHECK(v == NULL);
    CHECK(exp_client_status(c) == 304 && exp_client_not_modified(c) && exp_client_problem(c) == NULL);
    exp_free(v);

    /* a POST with a JSON body */
    draft = exp_editorial_drafts_create(c, 90, "{\"fromVersion\":3,\"language\":\"eng-GB\"}");
    CHECK(draft != NULL);
    if (draft != NULL) {
        CHECK(draft->object_id == 90 && draft->version == 4 && strcmp(draft->status, "draft") == 0);
    } else {
        printf("  %s\n", exp_client_error(c));
    }
    exp_free(draft);

    /* a POST without one */
    published = exp_editorial_drafts_publish(c, 90, 4, NULL);
    CHECK(published != NULL);
    if (published == NULL) {
        printf("  %s\n", exp_client_error(c));
    }
    exp_free(published);

    /* any method: a DELETE answered by a 403 problem, decoded */
    doc = exp_client_request(c, "DELETE", "/editorial/objects/90/lock", NULL);
    CHECK(doc == NULL);
    CHECK(exp_client_status(c) == 403);
    p = exp_client_problem(c);
    CHECK(p != NULL && p->status == 403 && strcmp(p->code, "forbidden") == 0);

    /* a 404 problem */
    CHECK(exp_client_get(c, "/nothing") == NULL);
    CHECK(exp_client_status(c) == 404 && exp_client_problem(c) != NULL);
    exp_client_free(c);

    closesocket(listener);
    WaitForSingleObject(thread, 5000);
    CloseHandle(thread);
    WSACleanup();
    if (failures != 0) {
        printf("FAIL %d checks\n", failures);
        return 1;
    }
    printf("PASS WinHTTP against the mock server\n");
    return 0;
}
