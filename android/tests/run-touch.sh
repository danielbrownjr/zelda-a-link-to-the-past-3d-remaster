#!/bin/sh
# Linux, C17, SDL2 development headers and JDK 17. Run from the project root.
# Builds only in a fresh temporary directory, with and without ASan + UBSan.
set -eu
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
jdk=${JAVA_HOME:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}
cpp=android/app/src/main/cpp
for variant in normal sanitized; do
  set -- -std=c17 -Wall -Wextra -Werror -I. -I"$cpp"
  if [ "$variant" = normal ]; then
    set -- "$@" -O2
  else
    set -- "$@" -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
  fi
  echo "Touch routing ($variant)"
  cc "$@" -pedantic "$cpp/touch_input.c" android/tests/test-touch-input.c -lm -o "$work/input"
  "$work/input"
  for gate in default synthetic; do
    if [ "$gate" = synthetic ]; then set -- "$@" -DPOCKET_TOUCH_TEST_LAYOUT=1; fi
    cc "$@" -D__ANDROID__ -DSDL_MAIN_HANDLED -I"$jdk/include" -I"$jdk/include/linux" \
      $(sdl2-config --cflags) "$cpp/touch_input.c" android/tests/test-touch-bridge.c \
      $(sdl2-config --libs) -lm -o "$work/bridge"
    "$work/bridge"
  done
done
