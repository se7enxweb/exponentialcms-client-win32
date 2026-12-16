#!/usr/bin/env bash
# Fetches what the legacy (Mbed TLS) build needs into build/, each checked against its SHA-256:
#   build/mbedtls/     Mbed TLS 3.6.8 LTS (Apache-2.0), built by cmake/mbedtls.cmake
#   build/cacert.pem   the Mozilla root certificates as curl.se extracts them (MPL-2.0), shipped beside the programs
# Used by CI and the release workflow: scripts/fetch-deps.sh
set -euo pipefail
cd "$(dirname "$0")/.."
MBEDTLS_VERSION=3.6.8
MBEDTLS_SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
CACERT_DATE=2026-12-03
CACERT_SHA256=e356a5219f234da64b8589947e3a6f1ed9fc0906358c8d354d804bf3c0ff2f12
mkdir -p build
if [ ! -f build/mbedtls/include/mbedtls/ssl.h ]; then
    curl -fsSL -o build/mbedtls.tar.bz2 \
        "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$MBEDTLS_VERSION/mbedtls-$MBEDTLS_VERSION.tar.bz2"
    echo "$MBEDTLS_SHA256  build/mbedtls.tar.bz2" | sha256sum -c -
    mkdir -p build/mbedtls
    tar xjf build/mbedtls.tar.bz2 -C build/mbedtls --strip-components=1
fi
if [ ! -f build/cacert.pem ]; then
    curl -fsSL -o build/cacert.pem "https://curl.se/ca/cacert-$CACERT_DATE.pem"
    echo "$CACERT_SHA256  build/cacert.pem" | sha256sum -c -
fi
echo "PASS Mbed TLS $MBEDTLS_VERSION and the root certificates of $CACERT_DATE are in build/"
