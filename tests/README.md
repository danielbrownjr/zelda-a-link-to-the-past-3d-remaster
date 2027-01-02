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

The native suite also covers SRAM files of 0, 100, 8,192, 8,193 and 32,768 bytes, an injected write failure, the launcher's preparation protocol, and odd-address emulated RAM fields. The graphics suite distinguishes failure to create a context from rejection of a successfully created context below OpenGL 3.3.

`make test-terrain` also runs `tests/terrain-heights.out` against the production
room builder and height queries. It constructs 39 synthetic scenes with three
map origins, checks both floor layers at fractional cell positions, and asserts
known walking heights across capture boundaries and all four doorway directions.
Column layouts check an endpoint at either capture edge, a valid floor on the
opposite side, visible and hidden floors, floor attributes, stair neighbors and
a lower standing position. The lower floor has a known height of -24 pixels.
The tests retain the bounds correction and exercise only the corrected source.

For a focused run, build and execute `tests/terrain-heights.out`. For coverage,
use a separate clean copy of the corrected source and matching GCC/gcov versions.

```sh
CFLAGS='-O0 -g --coverage' make -j2 LDFLAGS=--coverage tests/terrain-heights.out
./tests/terrain-heights.out
gcov -b -c -o hd2d hd2d/terrain.cpp
```

The gcov file records execution and branch counts for `Terrain::FeetAt`.
Use separate clean copies with the sanitizer flags above to avoid stale objects
or coverage profiles. For both sanitizers, run `make test-terrain`,
`python3 tests/run.py tests/hyrule-test ./zelda3 --suite terrain`,
`tests/hyrule-test room` from a temporary profile, `make test-room-updates` and
`make test-perf-render`. The Python terrain selector omits the room test, and
the native selector omits both terrain and room tests.

## Graphics profiles and resource lifetime

The desktop GL path requests a core 3.3 context. The GLES path requests ES 3.0 and checks the negotiated profile. It requires floating-point color attachments through `GL_EXT_color_buffer_float` and indexed draw-buffer state through core ES 3.2 or `GL_EXT_draw_buffers_indexed` or `GL_OES_draw_buffers_indexed`. These capabilities keep the lighting and depth-data attachments separate. Run the GLES probes on Mesa with `MESA_GLES_VERSION_OVERRIDE=3.0` to exercise the extension path.

The SDL window is owned by the caller. The OpenGL presenter owns its context, input texture, custom shader pipeline, presentation buffer and vertex array. The shared renderer owns its programs, render targets, textures, meshes, queries and the ahead-of-view worker. The renderer stops that worker before releasing its cache. Deletion uses the owning current context. If that context cannot be made current, the renderer abandons its names and releases its CPU state.

`OpenGLRenderer_RecreateContext()` replaces the context on the existing window. The next draw reconstructs graphics caches from the scene and asset data. Display options survive, and simulation, transitions, SRAM and snapshot state stay with the game.

Presentation initialization failure returns an error. A failed frame-staging allocation or input upload drops the affected frame and can retry on the next one. Shared renderer setup failure releases partial graphics resources and selects the 2D path. Context recreation can retry shared renderer setup. A custom shader target failure returns to the built-in presenter.

The graphics probes perform real rendering and context recreation with software OpenGL and GLES, inject one resource failure at a time, and compare synthetic RGB frames. Flat presentation requires byte-exact RGB agreement. For lit terrain and the specialized floor view, the mean absolute channel difference may be at most 3 out of 255, with at most 2% of channels differing by more than 12. The fixtures also check visibility and flat frame orientation.

## File replacement behavior

SRAM loads the first 8,192 bytes of a sufficiently long file and writes exactly 8,192 bytes. An exactly sized prior save goes to `saves/sram.bak`. An unusual file is preserved in a distinct `saves/sram-recovery.*` directory, including any extra bytes. An I/O error while preserving the prior file stops the update and reports the failure.

The native and Python atomic writers reject destination symlinks and other non-regular files. The SRAM reader also rejects a symlink at the final path component. Parent directories follow ordinary path resolution. On POSIX, replacements keep the existing file's read, write and execute bits. New files use the normal creation mode under the process umask. On Windows, existing files use the system replacement API to carry forward the DACL, and final-component reparse points are rejected. The permission and symlink regressions run on Linux.

### Renderer performance fixture

On Linux, `make test-perf-render` exercises room-pattern selection and a real
flying-tile activation using synthetic room data. The harness checks the
tilemap write and the resulting room mesh. It does not open a ROM or save.

Build `tests/perf-render` and run the graphics probes from a temporary
working directory. For example, use
`SDL_VIDEODRIVER=offscreen LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=2 /path/to/tests/perf-render gl outdoor 12`.
Replace `gl` with `gles` to select OpenGL ES. Workloads are `flat`,
`outdoor`, `room`, `tile`, `recreate`, `plan`, and `tile-capture`.
The last two isolate CPU work and do not require an OpenGL context. The
output identifies warm-up and measured samples separately and includes
mesh, frame or emulated RAM digests where applicable. Graphics wall time
includes software rendering and swap return. It is independent of the
Android device's presentation rate.

### Selective indoor redraws

From the repository root on Linux, run the following with the same SDL and Mesa
dependencies as the renderer fixture. Use a new output directory.

    make -j2 test-room-updates test-perf-render
    python3 tests/compare-floor.py tests/perf-render --runs 3 --output /path/to/new-results

The first target checks successive changes against freshly built meshes, spare
and painted data, fires, skull pots and sampled heights. It exercises adjacency,
the 64-cell bound, metadata, pattern and art changes, painted pits and pot patches.
The comparison script adds a production actor, an ordinary floor (0xe0 to 0xe1)
and a pattern-sensitive control (0x100 to 0x101). The forced rebuild, same-colour
control, context replacement and uploads are checked independently. A skipped
mesh stage has null duration. Diagnostic readback occurs only in this test.
To compare with alpha.5.3, compile its unmodified engine with just the current
tests/perf-render.cpp and supply that binary with --baseline. Timing results
apply to the executing host and selected build flags.

## Runtime recovery and room transfers

From the repository root with the desktop build prerequisites and software
GL and GLES drivers, run `make test-room-updates test-perf-render`, then
`python3 tests/compare-recovery.py tests/perf-render`. The CPU test compares
structural changes with fresh meshes. The rendering test uses synthetic tile
art, falling bridge and pot logic, verifies transfer sizes and compares the
result with forced reconstruction and the other graphics profile. See
`python3 tests/compare-recovery.py --help` for a matched historical run.
Build the same harness against both production trees. The measured times
are host observations and the workload has no commercial room data.

Both bridge cases fully reconstruct the CPU mesh on every collapse. Partial
vertex uploads require a single room without an open doorway and a previous
mesh no larger than 32 MiB. The rebuilt mesh must have the same length and
the changed span must cover at most half of it. The original reduction from
four full uploads to one full and three partial applies to the doorway-free
`bridge` fixture. The `bridge-door` control opens one northern doorway and
stays below the cap. It requires four full uploads on GL and GLES even though
the final three changes occupy small spans. In a recording,
`floor_refused_22` alone says only that floor reuse was refused. Look for
`room_patch` on that rebuild before attributing any partial upload.

On Linux with the SDL2 development files and sanitizers, run
`sh android/tests/run-session-lifecycle.sh` to exercise interruption, context
ownership, deadline and swap policy. This drives Android lifecycle code with
controlled SDL calls. Actual surface timing still needs device verification.
