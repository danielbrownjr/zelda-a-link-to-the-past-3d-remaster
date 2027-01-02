# Pocket Hyrule Android bootstrap
> This document describes the alpha.1 baseline. Use [Standalone Android gameplay](android-standalone.md) for current setup, build and verification.

Pocket Hyrule runs the shared game engine and HD-2D renderer through SDL2 on Android. The first screen offers Play or Continue when private game data passes validation. First-run setup offers an asset status check and a Settings screen with an audio preference, a graphics check using synthetic color tiles, and the last native session log.

## Build a debug APK

Use a JDK 17 environment (verified with Eclipse Temurin 17.0.21+9), Gradle 8.13 via the checked-in wrapper, and AGP 8.13.2. Use the Android SDK Manager to provision these packages into a user-space SDK with the applicable licenses accepted.

```sh
sdkmanager --install 'platforms;android-36' 'build-tools;36.0.0' \
  'ndk;28.2.13676358' 'cmake;3.31.5'
cd android
./prepare-sdl.sh
./gradlew :app:assembleDebug
./verify-apk.sh --touch on app/build/outputs/apk/debug/app-debug.apk
```

The project pins compile SDK 36, target SDK 35, minimum SDK 26 and NDK r28c. CMake 3.31.5 invokes Ninja with the NDK toolchain. Its source groups mirror the desktop Makefile and produce `libpocket_hyrule.so` linked against the matching SDL 2.32.10 shared library. The setup script checks the official SDL source archive's SHA-256 before extracting it. Both SDL's Java bridge and its native library come from that archive. The debug APK contains MIT, zlib and Opus BSD license notices. Run `./gradlew -PpocketHyruleEmulator :app:assembleDebug` separately to build a disposable x86_64 emulator APK. Both flavors use the same Gradle debug output path.

The provisional Android application ID is `com.danielbrownjr.pockethyrule`, version `0.1.0-alpha.1`, code `1`. Keep the same ID and signing key for Android to accept an in-place update. The package uses an ordinary Android debug key. Store and application ID decisions for production belong to a later milestone. The manifest requires GLES 3.0, allows controllers without a touchscreen, and requests the Android vibration permission for SDL haptics.

## Launcher and private data

`LauncherActivity` owns launcher screen and focus state. Android focus drives D-pad and keyboard navigation. Logical controller confirm/back, Android Back, and touch use the same actions. `AppStorage` validates the app's private asset file through the engine parser. Play revalidates that file before starting. The Settings audio toggle takes effect on the next gameplay session.

The native session starts in `files/engine/` inside app-private storage. Existing engine-relative configuration, settings, SRAM and snapshots use the same formats and paths within this directory. The bounded `logs/last-session.txt` is the most recent native diagnostic record. The launcher stores its audio preference via private SharedPreferences. Future import can accept an Android Storage Access Framework URI, validate a bounded copy in private staging, and atomically publish a validated asset file. This milestone leaves import to HYRULE-02. The launcher can later choose an adventure record and pass the selected private profile to the engine process. Extra profile, seed and tracker screens can use the existing navigation and action components.

## Graphics and lifecycle

`EngineActivity` uses SDLActivity and owns a dedicated engine process. Android Back finishes the activity. SDL joins the native thread during teardown, then the dedicated process exits so a new session gets fresh engine globals. Ordinary focus, pause, resume and surface events keep the simulation and save state in the running session. The foreground loop gates simulation and presentation on the focused, drawable SDL window, suspends audio, and clears held input on focus loss. This contract covers in-process transitions. Process death ends the session and a later launch follows the existing save behavior.

The presenter checks the negotiated GLES version, floating-point color attachments, indexed draw-buffer functions, draw-buffer limits and texture size. The shared renderer checks shader compile/link and framebuffer completeness on setup and resize. Failure to initialize the presenter returns a diagnosis to the launcher. An HD-2D setup failure after presenter initialization can continue with 2D output. SDL's reset event can already have a replacement context current. In that case the presenter abandons old GL object names, adopts the replacement, and rebuilds resources. A failed rebuild leaves no renderer-owned context and a fresh initialization is possible. Resize uses the new drawable size and preserves simulation state.

Use the graphics check in Settings to exercise the actual GLES presenter, HD-2D terrain shaders and framebuffer passes without game data. Physical qualification still needs representative scenes, real surface and context loss, and controller, audio, latency and performance checks. Carry the B3 GLES reveal-window difference into Odin qualification. The accepted SDL/Mesa unload diagnostic remains visible in ordinary desktop sanitizer runs.

## Sources

- [Android Gradle Plugin 8.13 compatibility](https://developer.android.com/build/releases/agp-8-13-0-release-notes)
- [Android SDK Manager and SDK licenses](https://developer.android.com/tools/sdkmanager)
- [SDL Android activity and JNI integration](https://wiki.libsdl.org/SDL2/README-android)
- [SDL 2.32.10 release and archive digest](https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10)
- [Android native 16 KB page alignment](https://developer.android.com/guide/practices/page-sizes)
