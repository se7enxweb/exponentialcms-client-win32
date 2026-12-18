/*
 * stub_net.c - a transport that never connects, so the decoder test links on a POSIX host without a network.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <string.h>

#include "exp_internal.h"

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
    return "stub";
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
    (void) host;
    (void) port;
    (void) tls;
    (void) verify;
    (void) timeout;
    strncpy(error, "the test transport does not connect", (size_t) error_size - 1);
    error[error_size - 1] = '\0';
    return NULL;
}

long exp__conn_write(ExpConn *conn, const char *data, long len)
{
    (void) conn;
    (void) data;
    (void) len;
    return -1;
}

long exp__conn_read(ExpConn *conn, char *buffer, long size)
{
    (void) conn;
    (void) buffer;
    (void) size;
    return -1;
}

void exp__conn_close(ExpConn *conn)
{
    (void) conn;
}

char *exp__http_native(const ExpHttpRequest *request, unsigned long *body_len, int *status,
                       char *served_schema, int schema_size, char *error, int error_size)
{
    (void) request;
    (void) body_len;
    (void) served_schema;
    (void) schema_size;
    *status = 0;
    strncpy(error, "the test transport does not connect", (size_t) error_size - 1);
    error[error_size - 1] = '\0';
    return NULL;
}
