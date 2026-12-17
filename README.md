# exponentialcms-client-win32

The Win32 client of the [Exponential](https://github.com/se7enxweb/exponential) content REST API
(`/api/content/v1`): a C library for Windows that reads an Exponential installation over HTTPS, with a console
example (`expcat.exe`) and a small classic Win32 reader (`ExpReader.exe`: a ListView of a location's children and the
text of the selected item). It builds with MSVC (CI: Visual Studio 2022) and MinGW-w64, for x86, x64 and ARM64.

It is generated from the kernel's headless contract: the OpenAPI 3.1 document every installation serves at
`/api/openapi.json` and the kernel keeps as `share/api/exponential-core.openapi.json` (copied to `schema/`, with
its source commit and schema hash in `schema/SOURCE.json`). `scripts/generate.py` writes the C layer,
`include/exponential/exp_api.h` and `src/exp_api.c`: a struct and a decoder per object schema, a function per
operation. The portable core (the JSON parser, the HTTP/1.1 client, the generator) is the one of the
[Amiga client](https://github.com/se7enxweb/exponentialcms-client-amiga), copied rather than shared (see
[The shared core](#the-shared-core)); the transports are written for Windows.

## Builds and TLS

| Build | Windows | Transport | TLS |
|---|---|---|---|
| `win-x64`, `win-x86`, `win-arm64` (MSVC) | 7 SP1 and later | WinHTTP | the system's (SChannel): TLS 1.2 everywhere, TLS 1.3 on Windows 11 and Server 2022 |
| `mingw-x64`, `mingw-x86` (MinGW-w64) | 7 SP1 and later | WinHTTP | the same |
| `legacy-x86` (MinGW-w64) | 2000, XP, Vista and later | Winsock + [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) 3.6 LTS | TLS 1.2 and 1.3, root certificates from `cacert.pem` |

WinHTTP uses the system's proxy settings and root certificates. On Windows 7 and Server 2008 R2 the client asks for
TLS 1.2 itself, so the registry change that makes 1.2 their default (KB3140245) is not needed; Service Pack 1 is.
TLS 1.3 is requested where the system has it and left out quietly where it does not.

**Windows XP, 2000 and Vista** have no WinHTTP or SChannel that speaks TLS 1.2, so the legacy build brings its own
TLS: Mbed TLS over Winsock, the same transport as the [DOS client](https://github.com/se7enxweb/exponentialcms-client-dos).
It reads the root certificates from `cacert.pem` beside the program (the Mozilla set as curl.se extracts it, in the
archive) or from the file the environment variable `EXP_CA_FILE` names, takes its random numbers from
`CryptGenRandom`, and resolves names with `gethostbyname` (IPv4 only). The PE headers say Windows 2000 (5.0). It is
built and checked on Linux; XP is the target it is made for, Windows 2000 is expected to work and has not been tried.

**WinInet** would be the other system HTTP stack. It is not used: it is meant for interactive programs (it may show
dialogs, shares the user's Internet Explorer cache and cookies, and is not supported in services), and on XP it has
the same old SChannel as WinHTTP. A WinInet transport would be another `exp__http_native()`, as in
`src/exp_net_winhttp.c`.

The legacy build was planned with wolfSSL. It uses Mbed TLS (Apache-2.0) because the DOS client links its TLS
library with Watt-32, whose license is not compatible with the GPL-3.0 of wolfSSL; one TLS library for both keeps
the two transports the same file.

## Install

Take the archive for your system from the [releases](https://github.com/se7enxweb/exponentialcms-client-win32/releases)
(`expclient-<version>-win-x64.zip`, `-win-x86`, `-win-arm64`, `-mingw-x64`, `-mingw-x86`, `-legacy-x86`) and
unpack it anywhere. It holds `expcat.exe`, `ExpReader.exe`, the library (`lib/expclient.lib` from MSVC,
`lib/libexpclient.a` from MinGW-w64), `include/exponential/` and the example sources. The programs are linked
statically: no Visual C++ or MinGW runtime DLLs are needed.

Version 0.0.2:

- [expclient-0.0.2-win-x64.zip](https://exponential.gateway.scarf.sh/exponentialcms-client-win32/v0.0.2/expclient-0.0.2-win-x64.zip)
- [expclient-0.0.2-win-x86.zip](https://exponential.gateway.scarf.sh/exponentialcms-client-win32/v0.0.2/expclient-0.0.2-win-x86.zip)
- [expclient-0.0.2-win-arm64.zip](https://exponential.gateway.scarf.sh/exponentialcms-client-win32/v0.0.2/expclient-0.0.2-win-arm64.zip)
- [expclient-0.0.2-mingw-x64.zip](https://exponential.gateway.scarf.sh/exponentialcms-client-win32/v0.0.2/expclient-0.0.2-mingw-x64.zip)
- [expclient-0.0.2-mingw-x86.zip](https://exponential.gateway.scarf.sh/exponentialcms-client-win32/v0.0.2/expclient-0.0.2-mingw-x86.zip)
- [expclient-0.0.2-legacy-x86.zip](https://exponential.gateway.scarf.sh/exponentialcms-client-win32/v0.0.2/expclient-0.0.2-legacy-x86.zip)

The links of every version are in its release notes. A download link has the form
`https://exponential.gateway.scarf.sh/exponentialcms-client-win32/v<version>/<file>`: it redirects to the file of
the GitHub release and counts the download in the project's download statistics.

## Getting started

```
expcat https://www.example.com version
expcat https://www.example.com children 2
expcat https://www.example.com location 89
expcat https://www.example.com search windows 10
expcat https://www.example.com resolve /About
ExpReader https://www.example.com 2
```

`set EXP_API_KEY=expk_...` sends an API key (without one, the requests run as the anonymous user and read what the
anonymous role may read); `set EXP_SITEACCESS=<name>` picks a siteaccess. `expcat` writes Unicode to the console and
UTF-8 to a file or a pipe.

`ExpReader` lists the children of the location; selecting an item shows its title and text, Enter or a double click
opens its children, Backspace or Up goes back. The network runs on a worker thread, so the window stays responsive.

### In your program

```c
#include <stdio.h>
#include "exponential/exp_client.h"

int main(void)
{
    ExpClient *client;
    ExpContentPage *page;
    long i;

    if (!exp_net_open()) { printf("%s\n", exp_net_error()); return 1; }
    client = exp_client_new("https://www.example.com");
    page = exp_list_children(client, 2, NULL, NULL, 10, EXP_UNSET, NULL, NULL, NULL, NULL, EXP_UNSET);
    if (page == NULL) {
        printf("%s\n", exp_client_error(client));
    } else {
        for (i = 0; i < page->items_count; i++) printf("%s\n", page->items[i]->name);
        exp_free(page);
    }
    exp_client_free(client);
    exp_net_close();
    return 0;
}
```

```
cl /Iinclude prog.c lib\expclient.lib winhttp.lib                   (MSVC, the WinHTTP archives)
x86_64-w64-mingw32-gcc -Iinclude prog.c -Llib -lexpclient -lwinhttp  (MinGW-w64)
i686-w64-mingw32-gcc -Iinclude prog.c -Llib -lexpclient -lexpmbedtls -lws2_32 -ladvapi32   (legacy)
```

- Every operation returns one block of memory (`exp_free()` releases the answer and everything it points to) or
  NULL; `exp_client_error()` says why (the network, TLS, the HTTP status with the problem's title, the JSON).
- Optional parameters: `NULL` for a string, `EXP_UNSET` for an integer. A null or absent field reads as `NULL`,
  `EXP_UNSET`, `-1` (booleans) or `has_<field> == 0` (numbers).
- Strings are UTF-8 as the server sends them; convert with `MultiByteToWideChar(CP_UTF8, ...)` for the W functions.
- A content's `fields` depend on its class and stay JSON (`const ExpJson *`): `exp_json_get()`,
  `exp_json_string()` and the other readers of `exp_json.h` walk them. A rich text field has `text` and `html`.
- `exp_client_served_schema()` is the server's `X-Exponential-Schema`; when it differs from `EXP_SCHEMA_HASH`, the
  site serves a newer contract and the client can be regenerated.
- One `ExpClient` is used by one thread at a time; separate clients may run in parallel.
- The operations: `exp_get_version`, `exp_get_content`, `exp_get_content_by_remote_id`, `exp_get_location`,
  `exp_list_children`, `exp_search`, `exp_resolve_path`, `exp_list_classes`, `exp_get_class`,
  `exp_get_open_api_document`, and `exp_client_get()` for any other path.

## Build

CMake 3.16 or later:

```bash
cmake -B build -A x64 && cmake --build build --config Release            # Visual Studio, WinHTTP
cmake -B build -A Win32 && cmake --build build --config Release          # 32-bit
cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake && cmake --build build   # MinGW-w64 from Linux
scripts/fetch-deps.sh                                                     # Mbed TLS and cacert.pem into build/
cmake -B build/legacy -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-i686.cmake \
      -DEXP_TRANSPORT=mbedtls -DEXP_MBEDTLS_DIR=$PWD/build/mbedtls && cmake --build build/legacy   # the legacy build
```

`EXP_TRANSPORT=plain` builds the socket transport without TLS (`http://` only). `cmake --install build --prefix
<dir>` collects the programs, the library and the headers; `scripts/package.sh <dir> <name>` zips them.

## How it is tested

On GitHub-hosted runners only; nothing runs on a server of ours. On Windows, MSVC builds x64, x86 and ARM64 and runs
the decoder test (x64 and x86); on Linux, MinGW-w64 cross-compiles the x86 and x64 WinHTTP builds and the legacy
build, the portable core is checked as strict C89 (`-std=c89 -pedantic-errors`), and the JSON parser and the
generated decoders read fixtures of the contract. Nothing talks to a live site in CI.

## The shared core

`src/exp_json.c`, `src/exp_client.c`, `src/exp_internal.h`, `include/exponential/exp_json.h` and
`scripts/generate.py` are copies of the Amiga client's (its tag v0.0.1), and `src/exp_api.c` and
`include/exponential/exp_api.h` are what the same generator writes, byte for byte. The copies differ in two places
only: `EXP_CLIENT_NAME` in the User-Agent, and `EXP_NATIVE_HTTP`, which lets a transport that speaks HTTP itself
(WinHTTP) do the whole exchange instead of a socket. A separate core repository was not made: the Amiga client is
released, and moving its files would have meant a new Amiga version for no change on the Amiga. When the core
changes, it changes in all three clients (Amiga, Win32, DOS); `src/exp_net_mbedtls.c`, `src/exp_seed.c` and
`config/exp_mbedtls_config.h` are shared the same way with the DOS client.

## The contract, and your own classes

The Contract workflow takes the kernel's current contract every day, validates it as OpenAPI 3.1, regenerates the C
layer and opens a pull request; CI fails when the committed C layer differs from what the contract generates.

This client covers the kernel's core contract: the operations and value types every installation has. A site's own
content classes are in its document (`https://www.example.com/api/openapi.json`); run `scripts/generate.py` with
that file to generate structs for them as well. Generating needs Python 3; building the client does not.

## More

- The headless guide: [doc/eng-us/headless](https://github.com/se7enxweb/exponential/tree/main/doc/eng-us/headless)
  in the kernel repository, and [eZpedia: Exponential headless](https://ezpedia.exponential.earth/en/exp/headless).

## Other clients

The same contract, generated for other platforms. The contract itself is described in the
[headless guides](https://github.com/se7enxweb/exponential/tree/main/doc/eng-us/headless) and on
[eZpedia](https://ezpedia.exponential.earth/en/exp/headless).

- **TypeScript**: typed client for browsers, Node.js and edge runtimes. `npm install @exponentialcms/client-typescript` from [npm](https://www.npmjs.com/package/@exponentialcms/client-typescript), source [exponentialcms-client-typescript](https://github.com/se7enxweb/exponentialcms-client-typescript).
- **Dart and Flutter**: client for Dart and Flutter apps on every Flutter platform. `dart pub add exponentialcms_client` from [pub.dev](https://pub.dev/packages/exponentialcms_client), source [exponentialcms-client-dart](https://github.com/se7enxweb/exponentialcms-client-dart).
- **PHP**: client for PHP applications. `composer require se7enxweb/exponentialcms-client-php` from [Packagist](https://packagist.org/packages/se7enxweb/exponentialcms-client-php), source [exponentialcms-client-php](https://github.com/se7enxweb/exponentialcms-client-php).
- **Python**: client for Python, also from PyQt and PyGObject applications. `pip install exponentialcms-client` from [PyPI](https://pypi.org/project/exponentialcms-client/), source [exponentialcms-client-python](https://github.com/se7enxweb/exponentialcms-client-python).
- **Swift and Objective-C**: Swift package for Linux and Apple platforms, with an Objective-C bridge and SwiftUI examples. `.package(url: "https://github.com/se7enxweb/exponentialcms-client-swift.git", from: "0.0.2")` from [Swift Package Index](https://swiftpackageindex.com/se7enxweb/exponentialcms-client-swift), source [exponentialcms-client-swift](https://github.com/se7enxweb/exponentialcms-client-swift).
- **.NET (C#)**: client for .NET 8 and .NET Standard 2.0 (.NET Framework 4.6.2+, Unity, MAUI). `dotnet add package ExponentialCMS.Client` from [NuGet](https://www.nuget.org/packages/ExponentialCMS.Client), source [exponentialcms-client-dotnet](https://github.com/se7enxweb/exponentialcms-client-dotnet).
- **PowerShell**: module on the .NET client for Windows PowerShell 5.1 and PowerShell 7. `Install-Module ExponentialCMS` from [PowerShell Gallery](https://www.powershellgallery.com/packages/ExponentialCMS), source [exponentialcms-powershell](https://github.com/se7enxweb/exponentialcms-powershell).
- **Rust**: async client on reqwest and Tokio, with an optional blocking feature ([docs.rs](https://docs.rs/exponentialcms-client/0.0.1/exponentialcms_client/)). `cargo add exponentialcms-client` from [crates.io](https://crates.io/crates/exponentialcms-client), source [exponentialcms-client-rust](https://github.com/se7enxweb/exponentialcms-client-rust).
- **Go**: client on the standard library's net/http. `go get github.com/se7enxweb/exponentialcms-client-go@v0.0.1` from [pkg.go.dev](https://pkg.go.dev/github.com/se7enxweb/exponentialcms-client-go), source [exponentialcms-client-go](https://github.com/se7enxweb/exponentialcms-client-go).
- **Zig**: native client on std.http.Client and std.json for Zig 0.17 and 0.16. `zig fetch --save git+https://github.com/se7enxweb/exponentialcms-client-zig#v0.0.1` from [GitHub releases](https://github.com/se7enxweb/exponentialcms-client-zig/releases), source [exponentialcms-client-zig](https://github.com/se7enxweb/exponentialcms-client-zig).
- **WebAssembly (WASI)**: WASI 0.2 component built from the Rust client on wasi-http, for wasmtime, jco (Node.js and browsers), Spin and wasmCloud. `wkg oci pull ghcr.io/se7enxweb/exponentialcms-client-wasm:0.0.1` from [GitHub Container Registry](https://github.com/se7enxweb/exponentialcms-client-wasm/pkgs/container/exponentialcms-client-wasm), source [exponentialcms-client-wasm](https://github.com/se7enxweb/exponentialcms-client-wasm).
- **Kotlin and Java**: client for Android (API 24+) and the JVM (11+). `implementation("earth.exponential:exponentialcms-client:0.0.1")` from [Maven Central](https://central.sonatype.com/artifact/earth.exponential/exponentialcms-client), source [exponentialcms-client-kotlin](https://github.com/se7enxweb/exponentialcms-client-kotlin).
- **Java**: pure Java client for Java 11+ on java.net.http and Jackson, synchronous and CompletableFuture, with a JPMS module. `implementation("earth.exponential:exponentialcms-client-java:0.0.1")` from [Maven Central](https://central.sonatype.com/artifact/earth.exponential/exponentialcms-client-java), source [exponentialcms-client-java](https://github.com/se7enxweb/exponentialcms-client-java).
- **Ruby**: client for Ruby 3.1+ on Faraday 2. `gem install exponentialcms-client` from [RubyGems](https://rubygems.org/gems/exponentialcms-client), source [exponentialcms-client-ruby](https://github.com/se7enxweb/exponentialcms-client-ruby).
- **Elixir and Erlang**: client on Req and Finch with Telemetry events, and the module exponentialcms for Erlang and rebar3. `{:exponentialcms_client, "~> 0.0.1"}` from [Hex](https://hex.pm/packages/exponentialcms_client), source [exponentialcms-client-elixir](https://github.com/se7enxweb/exponentialcms-client-elixir).
- **Lua**: client for Lua 5.1 to 5.4 and LuaJIT, on OpenResty (lua-resty-http), LuaSocket and Neovim. From [GitHub releases](https://github.com/se7enxweb/exponentialcms-client-lua/releases), source [exponentialcms-client-lua](https://github.com/se7enxweb/exponentialcms-client-lua).
- **Perl**: CPAN distribution for Perl 5.16 and later, on HTTP::Tiny, LWP or Mojo::UserAgent. From [GitHub releases](https://github.com/se7enxweb/exponentialcms-client-perl/releases), source [exponentialcms-client-perl](https://github.com/se7enxweb/exponentialcms-client-perl).
- **Tcl**: package for Tcl 8.6 and 9, on the http and tls packages. From [GitHub releases](https://github.com/se7enxweb/exponentialcms-client-tcl/releases), source [exponentialcms-client-tcl](https://github.com/se7enxweb/exponentialcms-client-tcl).
- **R**: R package on httr2, with content lists as data frames (tibbles when installed). From [GitHub releases](https://github.com/se7enxweb/exponentialcms-client-r/releases), source [exponentialcms-client-r](https://github.com/se7enxweb/exponentialcms-client-r).
- **Julia**: Julia package ExponentialCMS on HTTP.jl and JSON3, with typed results. From [GitHub releases](https://github.com/se7enxweb/exponentialcms-client-julia/releases), source [exponentialcms-client-julia](https://github.com/se7enxweb/exponentialcms-client-julia).
- **D**: DUB package on Phobos (std.net.curl, std.json) for DMD and LDC on Linux, macOS and Windows. From [GitHub releases](https://github.com/se7enxweb/exponentialcms-client-d/releases), source [exponentialcms-client-d](https://github.com/se7enxweb/exponentialcms-client-d).
- **C++/Qt**: library for KDE and other Qt 5 and Qt 6 applications, built with CMake. From [GitHub releases](https://exponential.gateway.scarf.sh/exponentialcms-client-qt/releases), source [exponentialcms-client-qt](https://github.com/se7enxweb/exponentialcms-client-qt).
- **Vala/GObject**: library for GNOME applications, built with Meson. From [GitHub releases](https://exponential.gateway.scarf.sh/exponentialcms-client-vala/releases), source [exponentialcms-client-vala](https://github.com/se7enxweb/exponentialcms-client-vala).
- **Haiku**: native C++ on the Network Kit, with a HaikuPorts recipe. From [GitHub releases](https://exponential.gateway.scarf.sh/exponentialcms-client-haiku/releases), source [exponentialcms-client-haiku](https://github.com/se7enxweb/exponentialcms-client-haiku).
- **Amiga**: C89 library for AmigaOS 3.x with HTTPS through AmiSSL, also AmigaOS 4.x and MorphOS, as LHA archives. From [GitHub releases](https://exponential.gateway.scarf.sh/exponentialcms-client-amiga/releases), source [exponentialcms-client-amiga](https://github.com/se7enxweb/exponentialcms-client-amiga).
- **C++/WinRT**: header-only client for Windows 10 1809+ desktop and packaged apps, with a vcpkg port. From [GitHub releases](https://exponential.gateway.scarf.sh/exponentialcms-client-cppwinrt/releases), source [exponentialcms-client-cppwinrt](https://github.com/se7enxweb/exponentialcms-client-cppwinrt).
- **C++**: standard C++17 library on libcurl and nlohmann/json for Linux, macOS and Windows, with a CMake package, pkg-config, a vcpkg port and a Conan recipe. From [GitHub releases](https://exponential.gateway.scarf.sh/exponentialcms-client-cpp/releases), source [exponentialcms-client-cpp](https://github.com/se7enxweb/exponentialcms-client-cpp).
- **C for Windows** (this repo): WinHTTP client from Windows 7 SP1 to 11, with a legacy build for Windows 2000 to Vista. From [GitHub releases](https://exponential.gateway.scarf.sh/exponentialcms-client-win32/releases), source [exponentialcms-client-win32](https://github.com/se7enxweb/exponentialcms-client-win32).
- **C for DOS**: client for 32-bit DOS with DJGPP and Watt-32, TLS through Mbed TLS. From [GitHub releases](https://exponential.gateway.scarf.sh/exponentialcms-client-dos/releases), source [exponentialcms-client-dos](https://github.com/se7enxweb/exponentialcms-client-dos).
- **C for POSIX and embedded systems**: libexponentialcms for Linux, the BSDs, macOS and illumos (libcurl or Mbed TLS) and for ESP-IDF, Zephyr and FreeRTOS with lwIP, with expcat and the curses reader expread; the canonical copy of the shared C core. From [GitHub releases](https://exponential.gateway.scarf.sh/exponentialcms-client-c/releases), source [exponentialcms-client-c](https://github.com/se7enxweb/exponentialcms-client-c).
- **COBOL**: batch programs on fixed-length records generated from the contract: GnuCOBOL 3.x on libexponentialcms (Linux, the BSDs, macOS, Windows) and a z/OS Enterprise COBOL set on the Client Web Enablement Toolkit (HWTHTTP, HWTJSON). From [GitHub releases](https://github.com/se7enxweb/exponentialcms-client-cobol/releases), source [exponentialcms-client-cobol](https://github.com/se7enxweb/exponentialcms-client-cobol).
- **Scala**: client for Scala 3 and 2.13 on sttp client 4 and circe, for any sttp backend (JDK HTTP client, Futures, cats-effect, ZIO). `libraryDependencies += "earth.exponential" %% "exponentialcms-client-scala" % "0.0.1"` from [Maven Central](https://central.sonatype.com/artifact/earth.exponential/exponentialcms-client-scala_3), source [exponentialcms-client-scala](https://github.com/se7enxweb/exponentialcms-client-scala).
- **Flutter example**: a reader app built on the Dart client, source [exponentialcms-example-flutter](https://github.com/se7enxweb/exponentialcms-example-flutter).
- **Swift server example**: a Vapor web server that renders a site and serves JSON for apps, built on the Swift client, source [exponential-swift-server](https://github.com/se7enxweb/exponential-swift-server).

### Tools

- **Command line and shells**: `exp`, the content tree as a file system, with an interactive shell and completion for bash, zsh and fish. `pipx install exponentialcms-cli` from [PyPI](https://pypi.org/project/exponentialcms-cli/), source [exponentialcms-cli](https://github.com/se7enxweb/exponentialcms-cli).
- **DuckDB extension**: table functions exp_children, exp_search, exp_content, exp_resolve and exp_classes, with filter pushdown, paging and secrets. From [GitHub releases](https://github.com/se7enxweb/exponentialcms-duckdb/releases), source [exponentialcms-duckdb](https://github.com/se7enxweb/exponentialcms-duckdb).
- **PostgreSQL foreign data wrapper**: foreign tables exp_locations, exp_content and exp_search, IMPORT FOREIGN SCHEMA per content class, qual and LIMIT pushdown. From [GitHub releases](https://github.com/se7enxweb/exponentialcms-pg-fdw/releases), source [exponentialcms-pg-fdw](https://github.com/se7enxweb/exponentialcms-pg-fdw).

<img referrerpolicy="no-referrer-when-downgrade" src="https://static.scarf.sh/a.png?x-pxid=869297bb-1dda-405a-a9e2-5536a4422dde" alt="" />

## Versions

The first version was 0.0.1; the current one is in `VERSION`. A version is a tag `v<version>` on `main`; a published version is never
changed or replaced.

## Licensing

MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later, at your choice. See [LICENSING.md](LICENSING.md). The legacy archive
also contains Mbed TLS (Apache-2.0, linked into the programs) and `cacert.pem` (MPL-2.0); their texts are in its
`third-party/` folder. Neither is part of this repository.
