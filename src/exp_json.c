/*
 * exp_json.c - arena and JSON parser of the Exponential C clients (C89; copied from exponentialcms-client-amiga).
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "exponential/exp_json.h"

/* ------------------------------------------------------------------ arena */

#define EXP_ARENA_BLOCK 16384UL

typedef struct ExpArenaBlock ExpArenaBlock;
struct ExpArenaBlock {
    ExpArenaBlock *next;
    unsigned long size;
    unsigned long used;
    double align;          /* the data that follows is aligned like a double */
};

struct ExpArena {
    ExpArenaBlock *blocks;
};

ExpArena *exp_arena_new(void)
{
    ExpArena *arena = (ExpArena *) malloc(sizeof(ExpArena));
    if (arena != NULL) {
        arena->blocks = NULL;
    }
    return arena;
}

void *exp_arena_alloc(ExpArena *arena, unsigned long size)
{
    ExpArenaBlock *block;
    unsigned long want;
    char *p;

    if (arena == NULL) {
        return NULL;
    }
    size = (size + 7UL) & ~7UL;
    if (size == 0) {
        size = 8;
    }
    block = arena->blocks;
    if (block == NULL || block->size - block->used < size) {
        want = size > EXP_ARENA_BLOCK ? size : EXP_ARENA_BLOCK;
        block = (ExpArenaBlock *) malloc(sizeof(ExpArenaBlock) + want);
        if (block == NULL) {
            return NULL;
        }
        block->size = want;
        block->used = 0;
        block->next = arena->blocks;
        arena->blocks = block;
    }
    p = (char *) (block + 1) + block->used;
    block->used += size;
    memset(p, 0, size);
    return p;
}

char *exp_arena_strndup(ExpArena *arena, const char *text, unsigned long len)
{
    char *copy = (char *) exp_arena_alloc(arena, len + 1);
    if (copy != NULL) {
        memcpy(copy, text, len);
        copy[len] = '\0';
    }
    return copy;
}

void exp_arena_free(ExpArena *arena)
{
    ExpArenaBlock *block, *next;

    if (arena == NULL) {
        return;
    }
    for (block = arena->blocks; block != NULL; block = next) {
        next = block->next;
        free(block);
    }
    free(arena);
}

/* ------------------------------------------------------------------ parser */

typedef struct {
    ExpArena *arena;
    const char *p;
    const char *end;
    char *error;
    int error_size;
    int failed;
} ExpParser;

static void fail(ExpParser *ps, const char *what)
{
    if (!ps->failed && ps->error != NULL && ps->error_size > 0) {
        char buf[96];
        sprintf(buf, "JSON: %.40s at byte %ld", what, (long) (ps->end - ps->p));
        strncpy(ps->error, buf, (size_t) ps->error_size - 1);
        ps->error[ps->error_size - 1] = '\0';
    }
    ps->failed = 1;
}

static void skip_space(ExpParser *ps)
{
    while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r')) {
        ps->p++;
    }
}

static int hex4(const char *p, unsigned long *out)
{
    int i;
    unsigned long v = 0;

    for (i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') {
            v |= (unsigned long) (c - '0');
        } else if (c >= 'a' && c <= 'f') {
            v |= (unsigned long) (c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            v |= (unsigned long) (c - 'A' + 10);
        } else {
            return 0;
        }
    }
    *out = v;
    return 1;
}

static char *put_utf8(char *o, unsigned long cp)
{
    if (cp < 0x80UL) {
        *o++ = (char) cp;
    } else if (cp < 0x800UL) {
        *o++ = (char) (0xC0 | (cp >> 6));
        *o++ = (char) (0x80 | (cp & 0x3F));
    } else if (cp < 0x10000UL) {
        *o++ = (char) (0xE0 | (cp >> 12));
        *o++ = (char) (0x80 | ((cp >> 6) & 0x3F));
        *o++ = (char) (0x80 | (cp & 0x3F));
    } else {
        *o++ = (char) (0xF0 | (cp >> 18));
        *o++ = (char) (0x80 | ((cp >> 12) & 0x3F));
        *o++ = (char) (0x80 | ((cp >> 6) & 0x3F));
        *o++ = (char) (0x80 | (cp & 0x3F));
    }
    return o;
}

/* Reads a string starting after the opening quote; the decoded text is never longer than the source. */
static const char *parse_string(ExpParser *ps)
{
    const char *s = ps->p;
    char *out, *o;
    unsigned long cp, lo;

    while (s < ps->end && *s != '"') {
        if (*s == '\\') {
            s++;
        }
        s++;
    }
    if (s >= ps->end) {
        fail(ps, "unterminated string");
        return NULL;
    }
    out = (char *) exp_arena_alloc(ps->arena, (unsigned long) (s - ps->p) + 1);
    if (out == NULL) {
        fail(ps, "out of memory");
        return NULL;
    }
    o = out;
    while (ps->p < s) {
        char c = *ps->p++;
        if (c != '\\') {
            *o++ = c;
            continue;
        }
        c = *ps->p++;
        switch (c) {
        case 'b': *o++ = '\b'; break;
        case 'f': *o++ = '\f'; break;
        case 'n': *o++ = '\n'; break;
        case 'r': *o++ = '\r'; break;
        case 't': *o++ = '\t'; break;
        case 'u':
            if (s - ps->p < 4 || !hex4(ps->p, &cp)) {
                fail(ps, "bad \\u escape");
                return NULL;
            }
            ps->p += 4;
            if (cp >= 0xD800UL && cp < 0xDC00UL && s - ps->p >= 6 && ps->p[0] == '\\' && ps->p[1] == 'u'
                && hex4(ps->p + 2, &lo) && lo >= 0xDC00UL && lo < 0xE000UL) {
                cp = 0x10000UL + ((cp - 0xD800UL) << 10) + (lo - 0xDC00UL);
                ps->p += 6;
            }
            o = put_utf8(o, cp);
            break;
        default:
            *o++ = c;   /* \" \\ \/ */
            break;
        }
    }
    *o = '\0';
    ps->p = s + 1;
    return out;
}

static ExpJson *parse_value(ExpParser *ps, int depth);

static ExpJson *parse_container(ExpParser *ps, ExpJson *node, int depth)
{
    char close = node->type == EXP_JSON_OBJECT ? '}' : ']';
    ExpJson *last = NULL, *item;
    const char *key = NULL;

    skip_space(ps);
    if (ps->p < ps->end && *ps->p == close) {
        ps->p++;
        return node;
    }
    for (;;) {
        skip_space(ps);
        if (node->type == EXP_JSON_OBJECT) {
            if (ps->p >= ps->end || *ps->p != '"') {
                fail(ps, "expected a member name");
                return NULL;
            }
            ps->p++;
            key = parse_string(ps);
            if (key == NULL) {
                return NULL;
            }
            skip_space(ps);
            if (ps->p >= ps->end || *ps->p != ':') {
                fail(ps, "expected ':'");
                return NULL;
            }
            ps->p++;
        }
        item = parse_value(ps, depth + 1);
        if (item == NULL) {
            return NULL;
        }
        item->key = key;
        if (last == NULL) {
            node->child = item;
        } else {
            last->next = item;
        }
        last = item;
        node->count++;
        skip_space(ps);
        if (ps->p < ps->end && *ps->p == ',') {
            ps->p++;
            continue;
        }
        if (ps->p < ps->end && *ps->p == close) {
            ps->p++;
            return node;
        }
        fail(ps, "expected ',' or the end of a container");
        return NULL;
    }
}

static int literal(ExpParser *ps, const char *word)
{
    unsigned long n = (unsigned long) strlen(word);
    if ((unsigned long) (ps->end - ps->p) >= n && memcmp(ps->p, word, n) == 0) {
        ps->p += n;
        return 1;
    }
    return 0;
}

static ExpJson *parse_value(ExpParser *ps, int depth)
{
    ExpJson *node;
    const char *start;
    char numbuf[64];
    unsigned long n;

    if (depth > EXP_JSON_MAX_DEPTH) {
        fail(ps, "nested too deeply");
        return NULL;
    }
    skip_space(ps);
    if (ps->p >= ps->end) {
        fail(ps, "unexpected end");
        return NULL;
    }
    node = (ExpJson *) exp_arena_alloc(ps->arena, sizeof(ExpJson));
    if (node == NULL) {
        fail(ps, "out of memory");
        return NULL;
    }
    switch (*ps->p) {
    case '{':
        ps->p++;
        node->type = EXP_JSON_OBJECT;
        return parse_container(ps, node, depth);
    case '[':
        ps->p++;
        node->type = EXP_JSON_ARRAY;
        return parse_container(ps, node, depth);
    case '"':
        ps->p++;
        node->type = EXP_JSON_STRING;
        node->string = parse_string(ps);
        return node->string != NULL ? node : NULL;
    case 't':
        if (literal(ps, "true")) {
            node->type = EXP_JSON_TRUE;
            return node;
        }
        break;
    case 'f':
        if (literal(ps, "false")) {
            node->type = EXP_JSON_FALSE;
            return node;
        }
        break;
    case 'n':
        if (literal(ps, "null")) {
            node->type = EXP_JSON_NULL;
            return node;
        }
        break;
    default:
        start = ps->p;
        while (ps->p < ps->end && (strchr("+-0123456789.eE", *ps->p) != NULL)) {
            ps->p++;
        }
        n = (unsigned long) (ps->p - start);
        if (n == 0 || n >= sizeof(numbuf)) {
            break;
        }
        memcpy(numbuf, start, n);
        numbuf[n] = '\0';
        node->type = EXP_JSON_NUMBER;
        node->string = exp_arena_strndup(ps->arena, start, n);
        node->number = strtod(numbuf, NULL);
        return node;
    }
    fail(ps, "unexpected character");
    return NULL;
}

ExpJson *exp_json_parse(ExpArena *arena, const char *text, unsigned long len, char *error, int error_size)
{
    ExpParser ps;
    ExpJson *root;

    ps.arena = arena;
    ps.p = text;
    ps.end = text + len;
    ps.error = error;
    ps.error_size = error_size;
    ps.failed = 0;
    if (error != NULL && error_size > 0) {
        error[0] = '\0';
    }
    /* a UTF-8 byte order mark */
    if (len >= 3 && (unsigned char) text[0] == 0xEF && (unsigned char) text[1] == 0xBB && (unsigned char) text[2] == 0xBF) {
        ps.p += 3;
    }
    root = parse_value(&ps, 0);
    if (root == NULL) {
        return NULL;
    }
    skip_space(&ps);
    if (ps.p != ps.end) {
        fail(&ps, "text after the value");
        return NULL;
    }
    return root;
}

/* ------------------------------------------------------------------ readers */

const ExpJson *exp_json_get(const ExpJson *object, const char *key)
{
    const ExpJson *m;

    if (object == NULL || object->type != EXP_JSON_OBJECT || key == NULL) {
        return NULL;
    }
    for (m = object->child; m != NULL; m = m->next) {
        if (m->key != NULL && strcmp(m->key, key) == 0) {
            return m;
        }
    }
    return NULL;
}

const ExpJson *exp_json_at(const ExpJson *array, long index)
{
    const ExpJson *e;

    if (array == NULL || array->type != EXP_JSON_ARRAY || index < 0) {
        return NULL;
    }
    for (e = array->child; e != NULL && index > 0; e = e->next) {
        index--;
    }
    return e;
}

const char *exp_json_string(const ExpJson *node, const char *fallback)
{
    return node != NULL && node->type == EXP_JSON_STRING ? node->string : fallback;
}

long exp_json_long(const ExpJson *node, long fallback)
{
    if (node == NULL || node->type != EXP_JSON_NUMBER) {
        return fallback;
    }
    return strtol(node->string, NULL, 10);
}

double exp_json_double(const ExpJson *node, double fallback)
{
    return node != NULL && node->type == EXP_JSON_NUMBER ? node->number : fallback;
}

int exp_json_bool(const ExpJson *node, int fallback)
{
    if (node == NULL) {
        return fallback;
    }
    if (node->type == EXP_JSON_TRUE) {
        return 1;
    }
    if (node->type == EXP_JSON_FALSE) {
        return 0;
    }
    return fallback;
}

char *exp_utf8_to_latin1(char *text)
{
    unsigned char *in = (unsigned char *) text, *out = (unsigned char *) text;
    unsigned long cp;
    int more;

    if (text == NULL) {
        return NULL;
    }
    while (*in != 0) {
        if (*in < 0x80) {
            *out++ = *in++;
            continue;
        }
        if ((*in & 0xE0) == 0xC0) {
            cp = *in & 0x1F;
            more = 1;
        } else if ((*in & 0xF0) == 0xE0) {
            cp = *in & 0x0F;
            more = 2;
        } else if ((*in & 0xF8) == 0xF0) {
            cp = *in & 0x07;
            more = 3;
        } else {
            in++;
            *out++ = '?';
            continue;
        }
        in++;
        while (more > 0 && (*in & 0xC0) == 0x80) {
            cp = (cp << 6) | (*in & 0x3F);
            in++;
            more--;
        }
        if (more == 0 && cp < 0x100UL) {
            *out++ = (unsigned char) cp;
        } else if (cp == 0x2018UL || cp == 0x2019UL) {
            *out++ = '\'';
        } else if (cp == 0x201CUL || cp == 0x201DUL) {
            *out++ = '"';
        } else if (cp == 0x2013UL || cp == 0x2014UL) {
            *out++ = '-';
        } else {
            *out++ = '?';
        }
    }
    *out = 0;
    return text;
}
