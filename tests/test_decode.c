/*
 * test_decode.c - the JSON parser and the generated decoders against fixtures of the contract (no network).
 * Built and run on the CI host only: make TARGET=host test
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exp_internal.h"

void exp__fill_content_page(ExpArena *a, ExpContentPage *s, const ExpJson *o);
void exp__fill_version(ExpArena *a, ExpVersion *s, const ExpJson *o);

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static char *slurp(const char *path, unsigned long *len)
{
    FILE *f = fopen(path, "rb");
    char *data;
    long n;

    if (f == NULL) {
        printf("FAIL cannot read %s\n", path);
        exit(1);
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = (char *) malloc((size_t) n + 1);
    if (data == NULL || fread(data, 1, (size_t) n, f) != (size_t) n) {
        exit(1);
    }
    data[n] = '\0';
    fclose(f);
    *len = (unsigned long) n;
    return data;
}

static void test_page(void)
{
    unsigned long len;
    char *text = slurp("tests/fixtures/children.json", &len);
    ExpArena *a = exp_arena_new();
    char error[100];
    const ExpJson *root = exp_json_parse(a, text, len, error, sizeof(error));
    ExpContentPage page;
    ExpContent *first, *second;
    const ExpJson *body;
    char latin[64];

    CHECK(root != NULL);
    memset(&page, 0, sizeof(page));
    exp__fill_content_page(a, &page, root);
    CHECK(page.items_count == 2);
    CHECK(page.total == 3);
    CHECK(page.limit == 2);
    CHECK(strcmp(page.next_cursor, "ZXhwOjA=") == 0);
    CHECK(page.links != NULL && page.links->prev == NULL);
    first = page.items[0];
    second = page.items[1];
    CHECK(first->id == 87);
    CHECK(strcmp(first->name, "Fit & Healthy") == 0);
    CHECK(first->languages_count == 2 && strcmp(first->languages[1], "ger-DE") == 0);
    CHECK(first->location != NULL && first->location->id == 89 && first->location->parent_id == 2);
    CHECK(first->location->hidden == 0);
    CHECK(strcmp(exp_json_string(exp_json_get(first->fields, "title"), ""), "Fit & Healthy") == 0);
    CHECK(second->location == NULL);
    CHECK(second->owner_id == EXP_UNSET);
    CHECK(second->published == NULL);
    /* UTF-8 from \u escapes, a surrogate pair, and the Latin-1 the Amiga shows */
    CHECK(strcmp(second->name, "Gr\xC3\xBC\xC3\x9F" "e aus K\xC3\xB6ln \xF0\x9F\x98\x80") == 0);
    strcpy(latin, second->name);
    exp_utf8_to_latin1(latin);
    CHECK(strcmp(latin, "Gr\xFC\xDF" "e aus K\xF6ln ?") == 0);
    body = exp_json_get(second->fields, "body");
    CHECK(strcmp(exp_json_string(exp_json_get(body, "text"), ""), "Hello \"Amiga\"\nSecond line") == 0);
    CHECK(exp_json_double(exp_json_get(exp_json_get(second->fields, "rating"), "average"), 0) == 4.5);
    exp_arena_free(a);
    free(text);
}

static void test_version(void)
{
    unsigned long len;
    char *text = slurp("tests/fixtures/version.json", &len);
    ExpArena *a = exp_arena_new();
    const ExpJson *root = exp_json_parse(a, text, len, NULL, 0);
    ExpVersion v;

    CHECK(root != NULL);
    memset(&v, 0, sizeof(v));
    exp__fill_version(a, &v, root);
    CHECK(v.api == 1);
    CHECK(v.api_versions_count == 1 && v.api_versions[0] == 1);
    CHECK(v.openapi != NULL && strcmp(v.openapi->hash, "89e87004e090") == 0);
    CHECK(v.graphql != NULL && v.graphql->enabled == 1);
    CHECK(strcmp(v.kernel, "6.0.15stable") == 0);
    CHECK(v.classes == 95);
    exp_arena_free(a);
    free(text);
}

static void test_errors(void)
{
    ExpArena *a = exp_arena_new();
    char error[100];
    static const char *bad[] = { "{", "[1,]", "{\"a\" 1}", "\"open", "tru", "{} x", "[1 2]" };
    unsigned i;
    ExpUrl url;
    ExpClient *c;

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(exp_json_parse(a, bad[i], (unsigned long) strlen(bad[i]), error, sizeof(error)) == NULL);
        CHECK(error[0] != '\0');
    }
    CHECK(exp_json_parse(a, " [ ] ", 5, error, sizeof(error)) != NULL);
    exp_arena_free(a);

    exp__url_init(&url);
    exp__url_add(&url, "/search");
    exp__url_q_str(&url, "q", "caf\xC3\xA9 & tea");
    exp__url_q_long(&url, "limit", 10);
    exp__url_q_long(&url, "offset", EXP_UNSET);
    exp__url_q_str(&url, "class", NULL);
    CHECK(strcmp(url.s, "/search?q=caf%C3%A9%20%26%20tea&limit=10") == 0);
    exp__url_free(&url);

    c = exp_client_new("https://www.example.com:8443/");
    CHECK(c != NULL);
    exp_client_free(c);
    CHECK(exp_client_new("ftp://www.example.com") == NULL);
}

int main(void)
{
    test_page();
    test_version();
    test_errors();
    if (failures != 0) {
        printf("FAIL %d checks\n", failures);
        return 1;
    }
    printf("PASS the parser and the generated decoders read the fixtures\n");
    return 0;
}
