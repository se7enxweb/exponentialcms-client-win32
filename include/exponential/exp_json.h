/*
 * exp_json.h - a small JSON parser for the Exponential C clients (shared with the Amiga and DOS clients).
 *
 * C89, no recursion beyond EXP_JSON_MAX_DEPTH, no floating point library calls beyond strtod. Every node and every
 * decoded string lives in one ExpArena, so a whole answer is released with one exp_arena_free().
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#ifndef EXPONENTIAL_EXP_JSON_H
#define EXPONENTIAL_EXP_JSON_H

#ifdef __cplusplus
extern "C" {
#endif

#define EXP_JSON_MAX_DEPTH 48

/* A region of memory that grows in blocks and is released at once. */
typedef struct ExpArena ExpArena;

ExpArena *exp_arena_new(void);
void *exp_arena_alloc(ExpArena *arena, unsigned long size);   /* zeroed, aligned to 8; NULL when out of memory */
char *exp_arena_strndup(ExpArena *arena, const char *text, unsigned long len);
void exp_arena_free(ExpArena *arena);

typedef enum {
    EXP_JSON_NULL = 0,
    EXP_JSON_FALSE,
    EXP_JSON_TRUE,
    EXP_JSON_NUMBER,
    EXP_JSON_STRING,
    EXP_JSON_ARRAY,
    EXP_JSON_OBJECT
} ExpJsonType;

typedef struct ExpJson ExpJson;
struct ExpJson {
    ExpJsonType type;
    const char *key;      /* the member name, when the node is a member of an object */
    const char *string;   /* a string as UTF-8; the literal text of a number */
    double number;
    long count;           /* members of an object, elements of an array */
    ExpJson *child;       /* the first member or element */
    ExpJson *next;        /* the next member or element of the parent */
};

/* Parses len bytes of text into nodes allocated in arena. NULL on a syntax error, with a message in error. */
ExpJson *exp_json_parse(ExpArena *arena, const char *text, unsigned long len, char *error, int error_size);

/* The member key of an object, or NULL. */
const ExpJson *exp_json_get(const ExpJson *object, const char *key);
/* The element index of an array, or NULL. */
const ExpJson *exp_json_at(const ExpJson *array, long index);

/* Typed readers: the fallback when the node is missing or of another type. */
const char *exp_json_string(const ExpJson *node, const char *fallback);
long exp_json_long(const ExpJson *node, long fallback);
double exp_json_double(const ExpJson *node, double fallback);
int exp_json_bool(const ExpJson *node, int fallback);

/* UTF-8 to ISO-8859-1 in place: characters outside Latin-1 become '?'. */
char *exp_utf8_to_latin1(char *text);

#ifdef __cplusplus
}
#endif

#endif
