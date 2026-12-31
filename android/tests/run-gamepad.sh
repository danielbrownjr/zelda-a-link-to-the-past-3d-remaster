#!/bin/sh
# Run android/tests/run-gamepad.sh with a host C17 compiler, UBSan and sdl2-config.
# Exercises both configuration paths in temporary host processes without a controller.
set -eu
cd -- "$(dirname -- "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
: > "$work/default.ini"
cat > "$work/explicit.ini" <<'EOF'
[GamepadMap]
Controls = DpadRight, DpadLeft, DpadDown, DpadUp, Start, Back, X, Y, A, B, Rb, Lb
Settings = L3+R3
Reset = R2+L2
EOF
printf '[GamepadMap]\nControls = X\n' > "$work/partial.ini"

sdl_flags=$(sdl2-config --cflags --libs)
for platform in desktop android; do
    set --
    if [ "$platform" = android ]; then
        set -- -D__ANDROID__
    fi
    # sdl2-config emits separate compiler and linker flags.
    # shellcheck disable=SC2086
    "${CC:-cc}" -std=gnu17 -Werror -DSDL_MAIN_HANDLED -I. "$@" \
        -fsanitize=undefined -fno-sanitize-recover=all \
        tests/test-gamepad.c src/config.c src/util.c $sdl_flags -o "$work/$platform"
    "$work/$platform" "$platform" "$work/default.ini"
    "$work/$platform" explicit "$work/explicit.ini"
    "$work/$platform" partial "$work/partial.ini"
done
