# Changelog

## 0.0.2

- Updated: The client is generated from the kernel's core contract `share/api/exponential-core.openapi.json`
  (schema `32822b8b68a6`, published by se7enxweb/exponential since `d867300022`, before `da5fb4df49c5`), the read API with the editorial, media and access feature sets. The scripts take
  `CONTRACT=core|extended` (default core).
- Added: The operations of the editorial, media and access feature sets: drafts, versions, diff, locks, locations,
  translations, approval, scheduling, preview tokens, uploads, image aliases and focal points, access checks.
- Updated: `GET /resolve` takes `urlAlias`; `path` is deprecated and still accepted.
- Updated: `Content` is one object schema instead of an `allOf`, every cacheable GET takes `If-None-Match`, and eztags
  fields carry `<field>_tags`.
- Updated: `exp_resolve_path` takes `url_alias` before the deprecated `path`; `expcat resolve` passes the address as
  both, so it reads the same content from kernels before the 6.0.15 contract and current ones.

## 0.0.1

- Added: The Win32 client of the content REST API `/api/content/v1`: a C library whose value types and operations
  (`exp_api.h`, `exp_api.c`) are generated from the kernel's core contract (OpenAPI 3.1, schema da5fb4df49c5) by
  `scripts/generate.py`, with the JSON parser and the HTTP/1.1 client of the Amiga client.
- Added: A WinHTTP transport for Windows 7 SP1 and later (TLS 1.2 requested explicitly, TLS 1.3 where the system has
  it, the system's proxy and root certificates), built with MSVC for x64, x86 and ARM64 and with MinGW-w64 for x86
  and x64.
- Added: A legacy build for Windows 2000, XP and Vista: Winsock and Mbed TLS 3.6 (TLS 1.2 and 1.3) with the Mozilla
  root certificates in `cacert.pem`, cross-compiled with MinGW-w64.
- Added: `expcat.exe`, a console example (version, content, location, children, search, resolve), and
  `ExpReader.exe`, a classic Win32 reader with a ListView of a location's children and the text of the selected item.
- Added: CI builds every variant on GitHub-hosted runners, runs the decoder test on Windows, checks the portable core
  as strict C89 and that the generated C layer is current; the Contract workflow regenerates it from the kernel's
  current contract. A release carries a zip archive per build.
