#!/bin/sh
set -eu
cd "$(dirname "$0")"
version=2.32.10
name=SDL2-$version
digest=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
mkdir -p .deps
if [ -f ".deps/$name/CMakeLists.txt" ] && [ -f ".deps/$name/.pocket-hyrule-source-sha256" ] &&
   [ "$(cat ".deps/$name/.pocket-hyrule-source-sha256")" = "$digest" ]; then
    exit 0
fi
stage=$(mktemp -d .deps/sdl.XXXXXXXX)
trap 'rm -rf -- "$stage"' EXIT
curl --fail --location --silent --show-error "https://www.libsdl.org/release/$name.tar.gz" -o "$stage/sdl.tar.gz"
printf '%s  %s\n' "$digest" "$stage/sdl.tar.gz" | sha256sum -c -
tar -xzf "$stage/sdl.tar.gz" -C "$stage"
printf '%s\n' "$digest" > "$stage/$name/.pocket-hyrule-source-sha256"
mv -T "$stage/$name" ".deps/$name"
