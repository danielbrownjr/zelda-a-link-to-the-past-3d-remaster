# ROM-free desktop regression tests

On Linux, use SDL2 development headers, Python 3, GNU `objcopy` and a GNU-compatible linker. The graphics probes use SDL's offscreen video driver and Mesa software OpenGL 3.3. They create a window surface in memory and use SDL's dummy audio driver. The runner generates small synthetic inputs in a temporary directory.

```sh
make -j2 test-rom-free
make clean_obj
CFLAGS='-O0 -g -fno-omit-frame-pointer -fsanitize=address' \
  make -j2 LDFLAGS=-fsanitize=address tests/hyrule-test zelda3
ASAN_OPTIONS=halt_on_error=1:quarantine_size_mb=48 \
  python3 tests/run.py tests/hyrule-test ./zelda3 --suite terrain
```

For native UBSan verification, repeat the clean build with `-fsanitize=undefined` in both flag variables and run the Python command with `UBSAN_OPTIONS=halt_on_error=1` and `--suite native`. The terrain suite builds the 80 canonical overworld configurations in both worlds and separately tests a positioned model clipped at a capture boundary. It supplies synthetic scene buffers. The graphics suite draws a synthetic scene through the production renderer and checks viewport, framebuffer, and fallback behavior.
