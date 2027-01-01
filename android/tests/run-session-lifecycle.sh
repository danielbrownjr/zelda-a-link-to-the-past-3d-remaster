#!/bin/sh
# Linux, JDK 17, SDL2 development files, C17. Run from the project root.
set -eu
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
jdk=${JAVA_HOME:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}
cpp=android/app/src/main/cpp
cc -std=c17 -D__ANDROID__ -DSDL_MAIN_HANDLED -Wall -Wextra -Werror -I. -I"$cpp" -I"$jdk/include" -I"$jdk/include/linux" \
  $(sdl2-config --cflags) android/tests/test-session-lifecycle.c "$cpp/lifecycle.c" \
  $(sdl2-config --libs) -o "$work/session"
"$work/session"
# Linux host. Compile the actual Android SDL frame gate and presentation path.
# The test substitutes only graphics/device calls and the monotonic tick source.
cc -std=gnu17 -O1 -D__ANDROID__ -DSDL_MAIN_HANDLED -ffunction-sections -fdata-sections \
  -Wl,--gc-sections,--wrap=OpenGLRenderer_RecoverLostContext \
  -fsanitize=undefined -fno-sanitize-recover=all \
  -I. -I"$cpp" -I"$jdk/include" -I"$jdk/include/linux" $(sdl2-config --cflags) \
  android/tests/test-resume-policy.c "$cpp/lifecycle.c" $(sdl2-config --libs) -o "$work/policy"
"$work/policy"
