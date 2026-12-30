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

The native suite also covers SRAM files of 0, 100, 8,192, 8,193 and 32,768 bytes, an injected write failure, and the launcher's preparation protocol with synthetic asset files. The graphics suite distinguishes failure to create a context from rejection of a successfully created context below OpenGL 3.3.

## File replacement behavior

SRAM loads the first 8,192 bytes of a sufficiently long file and writes exactly 8,192 bytes. An exactly sized prior save goes to `saves/sram.bak`. An unusual file is preserved in a distinct `saves/sram-recovery.*` directory, including any extra bytes. An I/O error while preserving the prior file stops the update and reports the failure.

The native and Python atomic writers reject destination symlinks and other non-regular files. The SRAM reader also rejects a symlink at the final path component. Parent directories follow ordinary path resolution. On POSIX, replacements keep the existing file's read, write and execute bits. New files use the normal creation mode under the process umask. On Windows, existing files use the system replacement API to carry forward the DACL, and final-component reparse points are rejected. The permission and symlink regressions run on Linux.
