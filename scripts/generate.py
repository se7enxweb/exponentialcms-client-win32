#!/usr/bin/env python3
"""Generates the C89 layer of the Exponential Win32 client from the kernel's contract.

    CONTRACT=core|extended python3 scripts/generate.py [schema] [header] [source]
    (default: schema/exponential-$CONTRACT.openapi.json with CONTRACT core, include/exponential/exp_api.h, src/exp_api.c)

It runs on the development host (Python 3, no packages); its output is plain C89 that MSVC, MinGW-w64 and every other
C compiler of the last thirty years can build, and it is committed, so building the client needs no Python. This is a
copy of the generator of exponentialcms-client-c (libexponentialcms), the canonical one, unchanged but for this
docstring; the C layer it writes is identical to that client's (see CORE.md there).

Every object schema of the contract becomes a struct Exp<Name> and a decoder; every operation (GET, POST, PUT, PATCH
and DELETE) a function exp_<operation_id>() that returns a decoded answer (release it with exp_free()). Its arguments,
in this order: the path parameters, the query parameters (required first), the request body as JSON text (const char
*body_json; NULL sends none) when the operation takes one, and the header parameters (If-None-Match: NULL sends none;
a 304 answer returns NULL and exp_client_not_modified() says so). A query parameter is const char * (NULL: absent),
long (EXP_UNSET: absent), int for a boolean (-1: absent), or a list as a pointer and a count (const char *const *, or
const long *), sent comma separated. The field types:

    string                    const char *        NULL when null or absent (UTF-8)
    integer                   long                EXP_UNSET when null or absent
    number                    double + has_<f>    has_<f> is 0 when null or absent
    boolean                   int                 1, 0, or -1 when null or absent
    object schema ($ref)      Exp<Name> *         also oneOf [$ref, null]; NULL when null or absent
    inline object             Exp<Owner><Field> * a struct of its own
    array of strings/ints     const char ** / long *, with <f>_count
    array of object schemas   Exp<Name> **, with <f>_count
    anything else             const ExpJson *     the parsed JSON (free objects, unions, lists of lists)

Every struct starts with raw, the JSON object it was read from. Never edit the output: change this script and run it.
"""
import json
import os
import re
import sys

# CONTRACT=core|extended picks the kernel document (scripts/sync-contract.sh); default core
CONTRACT = os.environ.get("CONTRACT", "core")
SCHEMA = sys.argv[1] if len(sys.argv) > 1 else f"schema/exponential-{CONTRACT}.openapi.json"
HEADER = sys.argv[2] if len(sys.argv) > 2 else "include/exponential/exp_api.h"
SOURCE = sys.argv[3] if len(sys.argv) > 3 else "src/exp_api.c"

doc = json.load(open(SCHEMA))
schemas = doc["components"]["schemas"]
parameters = doc["components"].get("parameters", {})
schema_hash = doc["info"].get("x-exponential-schema-hash", "")

# C89 and C++ keywords, and the names the generated structs use themselves
RESERVED = {"auto", "break", "case", "char", "const", "continue", "default", "do", "double", "else", "enum", "extern",
            "float", "for", "goto", "if", "int", "long", "register", "return", "short", "signed", "sizeof", "static",
            "struct", "switch", "typedef", "union", "unsigned", "void", "volatile", "while", "inline", "restrict",
            "bool", "class", "delete", "new", "private", "protected", "public", "template", "this", "throw", "try",
            "catch", "namespace", "operator", "friend", "virtual", "true", "false", "raw", "client"}

SPDX = ("SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x\n"
        " * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later")


def snake(name):
    s = re.sub(r"(?<=[a-z0-9])([A-Z])", r"_\1", name)
    s = re.sub(r"(?<=[A-Z])([A-Z][a-z])", r"_\1", s).replace("-", "_").lower()
    s = re.sub(r"[^a-z0-9_]", "_", s)
    if s[0].isdigit():
        s = "_" + s
    return s + "_" if s in RESERVED else s


def pascal(name):
    parts = re.split(r"[^A-Za-z0-9]+", name)
    return "".join(p[:1].upper() + p[1:] for p in parts if p)


def ref_name(ref):
    return ref.rsplit("/", 1)[-1]


def target(name):
    """The schema a name maps to: an allOf of one reference is that reference's struct."""
    s = schemas.get(name, {})
    if "properties" in s:
        return name
    for part in s.get("allOf", []):
        if "$ref" in part:
            return target(ref_name(part["$ref"]))
    return None


def types_of(p):
    t = p.get("type")
    return t if isinstance(t, list) else ([t] if t else [])


def comment(text):
    text = (text or "").strip().splitlines()[0] if text else ""
    return text.replace("*/", "* /")[:110]


# structs to emit, in order: (c name, properties, description); inline objects are added while walking
structs = []
struct_names = set()


def single_ref(p):
    """The schema a property refers to when it is a $ref or a oneOf/anyOf of one $ref and null."""
    if "$ref" in p:
        return target(ref_name(p["$ref"]))
    alts = p.get("oneOf") or p.get("anyOf")
    if alts:
        refs = [a for a in alts if "$ref" in a]
        rest = [a for a in alts if "$ref" not in a and types_of(a) != ["null"]]
        if len(refs) == 1 and not rest:
            return target(ref_name(refs[0]["$ref"]))
    return None


def field(owner, prop, p):
    """A list of (c declaration, decode statement) for one property; obj is the JSON object, s the struct."""
    name = snake(prop)
    key = json.dumps(prop)
    ref = single_ref(p)
    if ref:
        cname = "Exp" + ref
        return [(f"{cname} *{name};", f"s->{name} = ({cname} *) exp__dec_{snake(ref)}(a, exp__obj(o, {key}));")]
    t = [x for x in types_of(p) if x != "null"]
    if "oneOf" in p or "anyOf" in p or len(t) != 1:
        return [(f"const ExpJson *{name};", f"s->{name} = exp__node(o, {key});")]
    t = t[0]
    if t == "string":
        return [(f"const char *{name};", f"s->{name} = exp__str(o, {key});")]
    if t == "integer":
        return [(f"long {name};", f"s->{name} = exp__long(o, {key});")]
    if t == "number":
        return [(f"double {name};", f"s->{name} = exp__num(o, {key}, &s->has_{name});"),
                (f"unsigned char has_{name};", None)]
    if t == "boolean":
        return [(f"int {name};", f"s->{name} = exp__bool(o, {key});")]
    if t == "object" and "properties" in p:
        cname = owner + pascal(prop)
        add_struct(cname, p)
        return [(f"{cname} *{name};", f"s->{name} = ({cname} *) exp__dec_{snake(cname[3:])}(a, exp__obj(o, {key}));")]
    if t == "array":
        items = p.get("items", {})
        iref = single_ref(items)
        if iref:
            cname = "Exp" + iref
            return [(f"{cname} **{name};",
                     f"s->{name} = ({cname} **) exp__list(a, exp__arr(o, {key}), &s->{name}_count, exp__dec_{snake(iref)});"),
                    (f"long {name}_count;", None)]
        it = [x for x in types_of(items) if x != "null"]
        if it == ["string"]:
            return [(f"const char **{name};", f"s->{name} = exp__strings(a, exp__arr(o, {key}), &s->{name}_count);"),
                    (f"long {name}_count;", None)]
        if it == ["integer"]:
            return [(f"long *{name};", f"s->{name} = exp__longs(a, exp__arr(o, {key}), &s->{name}_count);"),
                    (f"long {name}_count;", None)]
    return [(f"const ExpJson *{name};", f"s->{name} = exp__node(o, {key});")]


def add_struct(cname, s):
    if cname in struct_names:
        return
    struct_names.add(cname)
    entry = {"name": cname, "description": s.get("description") or cname[3:], "fields": []}
    structs.append(entry)
    for prop, p in s["properties"].items():
        entry["fields"].append((prop, p.get("description"), field(cname, prop, p)))


for name, s in schemas.items():
    if "properties" in s:
        add_struct("Exp" + name, s)

aliases = [(name, target(name)) for name, s in schemas.items() if "properties" not in s and target(name)]


def param(p):
    if "$ref" in p:
        p = parameters[ref_name(p["$ref"])]
    return p


METHODS = ("get", "post", "put", "patch", "delete")


def query_arg(p):
    """(c type, variable, generated statement) for one query parameter."""
    sch = p.get("schema", {})
    t = [x for x in types_of(sch) if x != "null"]
    vname, key = snake(p["name"]), json.dumps(p["name"])
    if t == ["array"]:
        it = [x for x in types_of(sch.get("items", {})) if x != "null"]
        if it == ["integer"]:
            return [("const long *", vname), ("long ", vname + "_count")], \
                f"exp__url_q_longs(&url, {key}, {vname}, {vname}_count);"
        return [("const char *const *", vname), ("long ", vname + "_count")], \
            f"exp__url_q_strs(&url, {key}, {vname}, {vname}_count);"
    if t == ["integer"]:
        return [("long ", vname)], f"exp__url_q_long(&url, {key}, {vname});"
    if t == ["boolean"]:
        return [("int ", vname)], f"exp__url_q_bool(&url, {key}, {vname});"
    return [("const char *", vname)], f"exp__url_q_str(&url, {key}, {vname});"


operations = []
for path, ops in doc["paths"].items():
    shared = ops.get("parameters", [])
    for method, o in ops.items():
        if method not in METHODS:
            continue
        params = [param(x) for x in shared + o.get("parameters", [])]
        args, code = [], ["    exp__url_init(&url);"]
        pending = ""
        for piece in re.split(r"(\{[^}]+\})", path):
            if not piece:
                continue
            if piece.startswith("{"):
                pname = piece[1:-1]
                p = next(x for x in params if x["name"] == pname and x["in"] == "path")
                if pending:
                    code.append(f"    exp__url_add(&url, {json.dumps(pending)});")
                    pending = ""
                if "integer" in types_of(p.get("schema", {})):
                    args.append(("long ", snake(pname)))
                    code.append(f"    exp__url_seg_long(&url, {snake(pname)});")
                else:
                    args.append(("const char *", snake(pname)))
                    code.append(f"    exp__url_seg_str(&url, {snake(pname)});")
            else:
                pending += piece
        if pending:
            code.append(f"    exp__url_add(&url, {json.dumps(pending)});")
        queries = [p for p in params if p["in"] == "query"]
        for p in [p for p in queries if p.get("required")] + [p for p in queries if not p.get("required")]:
            decls, stmt = query_arg(p)
            args += decls
            code.append("    " + stmt)
        body = "NULL"
        if "requestBody" in o:
            args.append(("const char *", "body_json"))
            body = "body_json"
            if o["requestBody"].get("required"):
                code.append("    if (body_json == NULL) {")
                code.append("        url.failed = 1;")
                code.append("    }")
        inm = "NULL"
        for p in params:
            if p["in"] == "header" and p["name"].lower() == "if-none-match":
                args.append(("const char *", "if_none_match"))
                inm = "if_none_match"
        ok = o.get("responses", {}).get("200", {})
        if "$ref" in ok:
            ok = doc["components"]["responses"][ref_name(ok["$ref"])]
        resp = ok.get("content", {}).get("application/json", {}).get("schema", {})
        cls = target(ref_name(resp["$ref"])) if "$ref" in resp else None
        operations.append({"name": "exp_" + snake(o["operationId"]), "path": path, "args": args, "code": code,
                           "method": method.upper(), "body": body, "inm": inm,
                           "cls": cls, "rname": f"Exp{ref_name(resp['$ref'])}" if cls else "ExpDocument",
                           "summary": comment(o.get("summary") or o["operationId"]), "id": o["operationId"]})


def signature(op):
    parts = ["ExpClient *client"]
    for ctype, vname in op["args"]:
        parts.append(f"{ctype}{vname}")
    return f"{op['rname']} *{op['name']}({', '.join(parts)})"


H = ["/*",
     " * exp_api.h - the value types and operations of the Exponential content REST API (/api/content/v1).",
     " *",
     f" * Generated by scripts/generate.py from {SCHEMA} (OpenAPI {doc['openapi']},",
     f" * schema {schema_hash}); do not edit. Include exponential/exp_client.h, which includes this file.",
     " *",
     " * " + SPDX,
     " */",
     "#ifndef EXPONENTIAL_EXP_API_H", "#define EXPONENTIAL_EXP_API_H", "",
     "#ifdef __cplusplus", 'extern "C" {', "#endif", "",
     "/* The schema hash of the contract this client was generated from (compare exp_client_served_schema()). */",
     f'#define EXP_SCHEMA_HASH "{schema_hash}"', ""]
for st in structs:
    H.append(f"typedef struct {st['name']} {st['name']};")
for alias, tgt in aliases:
    H.append(f"typedef struct Exp{tgt} Exp{alias};   /* {comment(schemas[alias].get('description'))} */")
H.append("")
for st in structs:
    H.append(f"/* {comment(st['description'])} */")
    H.append(f"struct {st['name']} {{")
    H.append("    const ExpJson *raw;")
    for prop, desc, decls in st["fields"]:
        first = True
        for decl, _ in decls:
            note = f"   /* {comment(desc)} */" if first and desc else ""
            H.append(f"    {decl}{note}")
            first = False
    H.append("};")
    H.append("")
H.append("/* The operations: NULL on a failure (exp_client_error() says why); release an answer with exp_free().")
H.append(" * Pass NULL for an optional string, EXP_UNSET for an optional integer, -1 for an optional boolean, NULL and 0")
H.append(" * for an optional list. body_json is the request body as JSON text; if_none_match an ETag from exp_client_etag(). */")
for op in operations:
    H.append(f"/* {op['summary']} {op['method']} {op['path']} ({op['id']}) */")
    H.append(signature(op) + ";")
H += ["", "#ifdef __cplusplus", "}", "#endif", "", "#endif", ""]

C = ["/*",
     " * exp_api.c - decoders and operations of the Exponential content REST API.",
     " *",
     f" * Generated by scripts/generate.py from {SCHEMA} (schema {schema_hash}); do not edit.",
     " *",
     " * " + SPDX,
     " */",
     "#include <stddef.h>", "",
     '#include "exp_internal.h"', ""]
for st in structs:
    C.append(f"void *exp__dec_{snake(st['name'][3:])}(ExpArena *a, const ExpJson *o);")
    C.append(f"void exp__fill_{snake(st['name'][3:])}(ExpArena *a, {st['name']} *s, const ExpJson *o);")
C.append("")
for st in structs:
    C.append(f"void exp__fill_{snake(st['name'][3:])}(ExpArena *a, {st['name']} *s, const ExpJson *o)")
    C.append("{")
    C.append("    (void) a;")
    C.append("    s->raw = o;")
    for prop, desc, decls in st["fields"]:
        for _, stmt in decls:
            if stmt:
                C.append("    " + stmt)
    C.append("}")
    C.append("")
    C.append(f"void *exp__dec_{snake(st['name'][3:])}(ExpArena *a, const ExpJson *o)")
    C.append("{")
    C.append(f"    {st['name']} *s;")
    C.append("")
    C.append("    if (o == NULL || o->type != EXP_JSON_OBJECT) {")
    C.append("        return NULL;")
    C.append("    }")
    C.append(f"    s = ({st['name']} *) exp_arena_alloc(a, sizeof({st['name']}));")
    C.append("    if (s != NULL) {")
    C.append(f"        exp__fill_{snake(st['name'][3:])}(a, s, o);")
    C.append("    }")
    C.append("    return s;")
    C.append("}")
    C.append("")
for op in operations:
    C.append(signature(op))
    C.append("{")
    C.append("    ExpUrl url;")
    C.append("    ExpArena *arena;")
    C.append("    const ExpJson *root;")
    C.append(f"    {op['rname']} *answer;")
    C.append("")
    C += op["code"]
    C.append(f"    root = exp__call(client, {json.dumps(op['method'])}, &url, {op['body']}, {op['inm']}, &arena);")
    C.append("    exp__url_free(&url);")
    C.append("    if (root == NULL) {")
    C.append("        return NULL;")
    C.append("    }")
    if op["cls"]:
        C.append("    if (root->type != EXP_JSON_OBJECT) {")
        C.append("        exp_arena_free(arena);")
        C.append('        exp__set_error(client, "the answer is not a JSON object");')
        C.append("        return NULL;")
        C.append("    }")
    C.append(f"    answer = ({op['rname']} *) exp__answer(arena, sizeof({op['rname']}));")
    C.append("    if (answer == NULL) {")
    C.append("        exp_arena_free(arena);")
    C.append('        exp__set_error(client, "out of memory");')
    C.append("        return NULL;")
    C.append("    }")
    if op["cls"]:
        C.append(f"    exp__fill_{snake(op['cls'])}(arena, answer, root);")
    else:
        C.append("    answer->raw = root;")
    C.append("    return answer;")
    C.append("}")
    C.append("")

open(HEADER, "w").write("\n".join(H))
open(SOURCE, "w").write("\n".join(C))
print(f"wrote {HEADER} and {SOURCE}: {len(structs)} structs, {len(operations)} operations, schema {schema_hash}")
