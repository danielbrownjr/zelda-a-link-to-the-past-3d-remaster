#!/bin/sh
# Linux, JDK 17, SDL2 development files, C17. Run from the project root.
set -eu
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
jdk=${JAVA_HOME:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}
cpp=android/app/src/main/cpp
cc -std=c17 -Wall -Wextra -Werror -I. -I"$cpp" -I"$jdk/include" -I"$jdk/include/linux" \
  $(sdl2-config --cflags) android/tests/test-session-lifecycle.c "$cpp/lifecycle.c" \
  $(sdl2-config --libs) -o "$work/session"
"$work/session"
