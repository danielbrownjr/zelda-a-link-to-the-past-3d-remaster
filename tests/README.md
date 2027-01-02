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

## Android virtual input foundation

Ordinary builds leave the controller off. Android uses SDL's original surface
and listener. Only the synthetic host checks opt into the test layout with
`POCKET_TOUCH_TEST_LAYOUT=1`. No setting, game file or launch argument enables
it. There is no on-screen controller or touch item wheel in this change.

From the repository root on Linux with a C17 compiler, SDL2 development
files (2.0.18 or newer), JDK 17, ASan and UBSan, run
`sh android/tests/run-touch.sh`. Set `JAVA_HOME` or put `javac` on PATH.
The script builds temporary binaries, exercises 1,000 seeded streams, checks
the default and opt-in gates, and removes its temporary directory on exit.
It requires no ROM, display or controller. Both passes should finish with
no failed assertion or sanitizer diagnostic.

With the desktop build prerequisites, GNU make and GNU ld, run
`make test-quick-routing test-touch-routing`. The targets build host
objects and isolated probes using Android mappings and the real SDL event
filter. The first keeps touch off. The second injects surface-local contacts
and checks physical coexistence, cancellation and the final simulation mask.
The probes substitute the simulation call. The full recorder and renderer
checks still run through `make test-rom-free`.

On Linux, `make test-physical-trace` requires the same dependencies plus
`sha256sum`. It compiles the Android event path at both gameplay gate values
in a temporary directory. Each output must match the accepted Alpha.6
digest for 4,096 control masks and 8,192 seeded two-pad events. The fixture
uses synthetic events and samples the final logical input without hardware.

With the Android build prerequisites, run `sh android/prepare-sdl.sh` from
the repository root, then `./gradlew :app:testDebugUnitTest` from `android/`
for the JVM tests. The bridge tests
use synthetic MotionEvents and a recording transport. API 33 cases exercise canceled final
and secondary lifts, and the API 30 cases preserve ordinary release. Surface
delivery, device input latency and physical lifecycle behavior remain
unverified by these host checks.

## Native touch presentation

Use the Linux prerequisites above, JDK 17 (set `JAVA_HOME` if needed), and Mesa with offscreen desktop GL and GLES 3.0 plus indexed draw buffers. The atlas check uses Pillow 11.0.0. See the [editable source and color contract](../android/touch-art/README.md) for an optional full rerasterization check.

```sh
python3 android/touch-art/prepare.py --verify
make -j2 test-touch-overlay
make test-touch-presentation
make test-touch-presentation TOUCH_OUTPUT="$PWD/../touch-captures"
```

The final command is optional. It requires a new output directory and writes [40 lossless implementation captures](touch-presentation-scenes/README.md). Both probes compile disposable test objects. No game assets, user saves, devices or APKs are needed. The Alpha.7 Android renderer includes the final pass with gameplay touch enabled. Only the bounded test build admits synthetic controls. The preview wheel has no gameplay bindings.

The first probe sends actual events through the native queue and checks owner state, geometry, premultiplied edges, state restoration, resource failure and context replacement. It uses an 800 × 375 drawable. Each profile measures 10,000 calls per state after 40 warmup calls. The counters cover application allocation calls linked through GNU ld and GL texture and draw entry points. The timings report rendering thread CPU time, excluding asynchronous GPU work, swap and display pacing. The assertions require zero allocations or uploads, one draw per visible batch including the optional wheel, and none when hidden or disabled. Use `TOUCH_SAMPLES=100` only for a short diagnostic run.

The second probe brackets the final pass with readbacks at the preview boundary and immediately before swap. It checks the production presenters, clean slot thumbnail, stock notices and physical wheel, diagnostic exclusion, shader failure, viewport and replacement context. Input geometry is in the shared 800 × 375 test plane. The settings tests below exercise real layout geometry. Touch item selection and physical device performance remain separate qualification work.

## Android touch settings and recovery

Use the same Linux, JDK 17 and offscreen Mesa setup as the native touch tests.
For Gradle, prepare the pinned SDK and SDL tree as described by the Android build.
Run from the repository root in a development checkout.

```sh
sh android/tests/run-touch-config.sh
make -j2 test-touch-session
(cd android && ./gradlew --no-daemon :app:testDebugUnitTest)
```

The Java host probe creates temporary settings directories and starts two
independent JVMs. Expect one stale writer and one committed revision.
It checks six landscape sizes, densities 1 through 4, both rotations,
mirrored grips, both presets and integer scales from 75 to 150 percent.
Invalid layouts must fail with a reason. The GLES probe builds disposable
objects with gameplay admission off and on. It exercises real contact transport,
the configuration boundary, shared targets, feedback, pad visibility and
rendering under a synthetic controller registry. The off case must preserve
all 4,096 physical masks in each saved mode. After warmup the configured
visible case must submit one batch without application allocations or uploads.

The Android unit tests use Robolectric, including native graphics at API 30.
To inspect the launcher and dialog, set `TOUCH_RECOVERY_CAPTURES` to an
empty writable absolute directory before a fresh Gradle test run. This
writes synthetic PNGs there. Omit the variable for ordinary tests. These
checks cannot qualify hardware haptics, TalkBack or on-device frame times.
See [the settings contract](../android/TOUCH_CONTROLS.md).
