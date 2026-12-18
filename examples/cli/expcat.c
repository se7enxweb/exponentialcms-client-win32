/*
 * expcat - read an Exponential installation from the command line (Windows console, DOS prompt).
 *
 *   expcat <url> version
 *   expcat <url> content <id>
 *   expcat <url> location <id>
 *   expcat <url> children <location id> [limit]
 *   expcat <url> search <text> [limit]
 *   expcat <url> resolve <path>
 *
 * <url> is the site ("https://www.example.com"). The environment variables EXP_API_KEY and EXP_SITEACCESS add an API
 * key and a siteaccess; EXP_CA_FILE names the root certificates of the Mbed TLS builds (legacy Windows, DOS).
 * Text goes to a Windows console as Unicode, to a DOS screen in code page 437, and to a file or pipe as UTF-8.
 * The same program as the Amiga client's expcat, with its own output.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "exponential/exp_client.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__DJGPP__)
#include <unistd.h>
#include "exponential/exp_cp437.h"
int _stklen = 1024 * 1024;   /* DJGPP: the stack the program runs on (Mbed TLS wants more than the default) */
#endif

/* A copy of a string for the output; four buffers in turn, so one say() can show several. */
static char *out(const char *text)
{
    static char buffers[4][2048];
    static int turn = 0;
    char *buffer;

    if (text == NULL) {
        return (char *) "";
    }
    buffer = buffers[turn];
    turn = (turn + 1) % 4;
    strncpy(buffer, text, sizeof(buffers[0]) - 1);
    buffer[sizeof(buffers[0]) - 1] = '\0';
#if defined(__DJGPP__)
    if (isatty(fileno(stdout))) {
        exp_utf8_to_cp437(buffer);
    }
#endif
    return buffer;
}

/* Writes one formatted piece of UTF-8 text (at most 8 KB) to stdout. */
static void say(const char *format, ...)
{
    static char text[8192 + 16];
    va_list args;
#if defined(_WIN32)
    static WCHAR wtext[8192 + 16];
    HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode, written;
    int n;
#endif

    va_start(args, format);
    vsprintf(text, format, args);
    va_end(args);
#if defined(_WIN32)
    /* a console gets UTF-16 (code pages differ, and UTF-8 output is broken in the console of Windows 7) */
    if (console != INVALID_HANDLE_VALUE && GetConsoleMode(console, &mode)) {
        n = MultiByteToWideChar(CP_UTF8, 0, text, -1, wtext, (int) (sizeof(wtext) / sizeof(wtext[0])));
        if (n > 1) {
            fflush(stdout);
            WriteConsoleW(console, wtext, (DWORD) (n - 1), &written, NULL);
            return;
        }
    }
#endif
    fputs(text, stdout);
}

static void print_content(const ExpContent *c)
{
    const ExpJson *f;
    const char *text;

    say("%s\n", out(c->name));
    say("  id %ld, class %s", c->id, out(c->class_identifier));
    if (c->location != NULL) {
        say(", location %ld (parent %ld)", c->location->id, c->location->parent_id);
    }
    say("\n  %s\n", out(c->url));
    if (c->fields == NULL) {
        return;
    }
    for (f = c->fields->child; f != NULL; f = f->next) {
        text = NULL;
        if (f->type == EXP_JSON_STRING) {
            text = f->string;
        } else if (f->type == EXP_JSON_OBJECT) {
            text = exp_json_string(exp_json_get(f, "text"), NULL);   /* a rich text field */
        }
        if (text != NULL && text[0] != '\0') {
            say("  %.100s: %s\n", f->key, out(text));
        }
    }
}

static void print_page(const ExpContentPage *page)
{
    long i;

    for (i = 0; i < page->items_count; i++) {
        const ExpContent *c = page->items[i];
        say("%6ld  %-20.20s %s\n", c->location != NULL ? c->location->id : c->main_location_id,
            out(c->class_identifier), out(c->name));
    }
    say("%ld of %ld\n", page->items_count, page->total);
}

static int usage(void)
{
    fprintf(stderr, "expcat %s (contract %s)\n"
            "usage: expcat <url> version | content <id> | location <id> | children <id> [limit]\n"
            "                    | search <text> [limit] | resolve <path>\n", EXP_CLIENT_VERSION, EXP_SCHEMA_HASH);
    return 2;
}

int main(int argc, char **argv)
{
    ExpClient *client;
    const char *command;
    int rc = 0;
    void *answer = NULL;

    if (argc < 3) {
        return usage();
    }
    if (!exp_net_open()) {
        fprintf(stderr, "expcat: %s\n", exp_net_error());
        return 1;
    }
    client = exp_client_new(argv[1]);
    if (client == NULL) {
        fprintf(stderr, "expcat: not an http:// or https:// address: %s\n", argv[1]);
        return 2;
    }
    if (getenv("EXP_API_KEY") != NULL) {
        exp_client_set_api_key(client, getenv("EXP_API_KEY"));
    }
    if (getenv("EXP_SITEACCESS") != NULL) {
        exp_client_set_siteaccess(client, getenv("EXP_SITEACCESS"));
    }
    command = argv[2];

    if (strcmp(command, "version") == 0) {
        ExpVersion *v = exp_get_version(client, NULL);
        if ((answer = v) != NULL) {
            say("kernel %s, API %ld, siteaccess %s, %ld classes\n", out(v->kernel), v->api, out(v->siteaccess), v->classes);
            say("contract %s (this client: %s)\n", out(v->schema_hash), EXP_SCHEMA_HASH);
        }
    } else if ((strcmp(command, "content") == 0 || strcmp(command, "location") == 0) && argc > 3) {
        ExpContent *c = command[0] == 'c' ? exp_get_content(client, atol(argv[3]), NULL, NULL, NULL)
                                          : exp_get_location(client, atol(argv[3]), NULL, NULL, NULL);
        if ((answer = c) != NULL) {
            print_content(c);
        }
    } else if (strcmp(command, "children") == 0 && argc > 3) {
        ExpContentPage *p = exp_list_children(client, atol(argv[3]), NULL, NULL, argc > 4 ? atol(argv[4]) : 25,
                                              EXP_UNSET, NULL, NULL, NULL, NULL, EXP_UNSET, NULL);
        if ((answer = p) != NULL) {
            print_page(p);
        }
    } else if (strcmp(command, "search") == 0 && argc > 3) {
        ExpContentPage *p = exp_search(client, argv[3], NULL, EXP_UNSET, NULL, NULL, argc > 4 ? atol(argv[4]) : 25,
                                       EXP_UNSET, NULL, NULL);
        if ((answer = p) != NULL) {
            print_page(p);
        }
    } else if (strcmp(command, "resolve") == 0 && argc > 3) {
        /* the alias as urlAlias and as path: a kernel before the 6.0.15 contract knows only path */
        ExpContent *c = exp_resolve_path(client, argv[3], argv[3], NULL, NULL, NULL);
        if ((answer = c) != NULL) {
            print_content(c);
        }
    } else {
        exp_client_free(client);
        return usage();
    }

    if (answer == NULL) {
        fprintf(stderr, "expcat: %s\n", exp_client_error(client));
        rc = 1;
    } else if (exp_client_served_schema(client)[0] != '\0'
               && strcmp(exp_client_served_schema(client), EXP_SCHEMA_HASH) != 0) {
        fprintf(stderr, "expcat: note: the site serves contract %s, this client was made from %s\n",
                exp_client_served_schema(client), EXP_SCHEMA_HASH);
    }
    exp_free(answer);
    exp_client_free(client);
    exp_net_close();
    return rc;
}
