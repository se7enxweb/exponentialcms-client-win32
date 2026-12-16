#!/usr/bin/env bash
# Zips an installed build: scripts/package.sh <install dir> <name>  ->  build/dist/expclient-<version>-<name>.zip
# A legacy (Mbed TLS) build also gets cacert.pem and the Mbed TLS license; run scripts/fetch-deps.sh first.
set -euo pipefail
cd "$(dirname "$0")/.."
dir=${1:?usage: scripts/package.sh <install dir> <name>}
name=${2:?usage: scripts/package.sh <install dir> <name>}
version=$(cat VERSION)
case $name in
    *legacy*)
        cp build/cacert.pem "$dir/"
        mkdir -p "$dir/third-party"
        cp build/mbedtls/LICENSE "$dir/third-party/MbedTLS-LICENSE.txt"
        cp packaging/LEGACY-NOTICE.txt "$dir/third-party/NOTICE.txt"
        ;;
esac
mkdir -p build/dist
archive="$PWD/build/dist/expclient-$version-$name.zip"
rm -f "$archive"
stage="build/stage-$name/expclient-$version-$name"
rm -rf "build/stage-$name"
mkdir -p "$stage"
cp -r "$dir"/. "$stage/"
(cd "build/stage-$name" && cmake -E tar cf "$archive" --format=zip "expclient-$version-$name")
ls -l "$archive"
echo "PASS $archive"
