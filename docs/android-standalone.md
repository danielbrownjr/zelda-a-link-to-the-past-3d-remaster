# Pocket Hyrule on Android

[Whirlpool preview and editable source](../android/branding/README.md) · [Original bootstrap](android-bootstrap.md)

## Install and set up

The private ARM64 debug build uses `com.danielbrownjr.pockethyrule`, version `0.1.0-alpha.7`, code 15, Android 8 or later and GLES 3.0 with the additional renderer capabilities below. Check the APK checksum and update over alpha.6 using the same signer. If Android reports an incompatible signature, stop and obtain a matching build. Uninstalling or clearing app storage removes private saves.

1. Open **Import game** and choose your own unmodified USA file in the Android picker. It must be an unpacked 1,048,576-byte file, optionally prefixed by a 512-byte copier header. The desktop compiler identifies this revision by SHA-1 `6d4f10a8b10e10dbe624cb23cf03b88bb8252973` after header removal. The filename alone cannot identify it. Other revisions, archives, randomizer output and prepared data files are unsupported.
2. Keep the app open during setup. The stages cover reading, preparation, validation and installation. **Cancel import** or Back requests cancellation before installation. An active compiler phase can take time to finish. Android file providers may also take time to stop reading.
3. Select **Play**. When a readable SRAM file of at least 8,192 bytes exists, **Continue** reopens the same adventure through the game's own file selection. This does not resume an exact frame or guarantee a populated save slot. Use in-game saving before returning to the launcher.
4. Use [Touch controls](../android/TOUCH_CONTROLS.md), a gamepad or keyboard. Fresh settings show Royal Relic at 82% with Gesture Quick Draw. Pad activity can hide the overlay after 300 ms. Tap a key to reveal it and act. Open Menu, use system Back or press both stick buttons to reach the session menu. Choose **Touch controls → Visible → Apply** to recover. **Resume** keeps the session running.

## Import and adventure boundaries

The launcher takes a single read grant from [Android's Storage Access Framework](https://developer.android.com/training/data-storage/shared/documents-files). It stores no URI or persistable grant. Processing is local. A selected cloud document provider may need a connection to supply its file. The app requests vibration only.

One worker bounds and validates the stream, then stages the normalized input under private `files/engine/.game-import/`. The Android adapter calls the same Python extraction and compilation functions as the desktop tool, including its own revision check. An embedded CPython runtime runs in the launcher process. No shell, external interpreter, runtime package download, desktop helper or game data ships as a setup prerequisite. The game uses the shared C/C++ engine and SDL/GLES. Python is only started on a recognized import.

The native parser checks the generated asset table before the file is synced and atomically moved to `files/engine/zelda3_assets.dat`. Structural validation cannot prove the correctness of every payload. A rejected file, interrupted compiler or failed publication leaves the previous installation intact. A completed atomic move is the commit point. Failed cleanup and process interruption can leave private staging until the next launch. Cleanup covers this dedicated staging location only. Reimport replaces game data without replacing saves.

The first successful profile setup copies the original `files/engine/saves/` tree and `zelda3*.ini` configuration into a new staged adventure, writes `adventure.json` and publishes the directory as `files/adventures/vanilla/`. Original files remain in place. Subsequent launches use the existing profile without copying again. An incomplete migration is retried on the next check. Unexpected links or unreadable files block migration. The launcher retains its private audio preference. Adding independent adventures later requires choosing another private profile directory and metadata record before startup.

During gameplay the working directory is the vanilla profile. Relative `saves/sram.dat`, backups, snapshots, clock and HD-2D preferences keep their established formats. Logs and shared assets stay under `files/engine/`. The launcher serializes setup and checks, guards repeated starts, and runs one SDL activity in the dedicated engine process. Backgrounding suspends simulation and audio. Ordinary surface replacement retains the in-process session. Forced process termination loses unsaved progress.

## Graphics check and Odin acceptance

**Settings → Run graphics check** exercises a synthetic scene. Read the on-screen result and use B, Android Back or the exit label to return. The most recent snapshot remains in Settings independently of the last native session. A pass requires an HD-2D frame without a reported frame draw error. It does not check displayed pixel accuracy, real scenes, sustained performance or involuntary context loss. Closing before a frame yields **NOT RUN**. Inspect a failure for the negotiated profile, renderer, vendor and limits where available. The renderer requires GLES 3.0+, float color attachments, indexed state, at least two draw buffers and color attachments, and textures at least 2,048 pixels wide. Check GPU support before retrying a capability failure.

Record device, OS, app version, each outcome, and the last diagnostic text. Keep game data and identifying paths out of reports.

- [ ] Verify the signature and update in place. Check the Whirlpool gate and water silhouette at launcher size, in round and themed modes when available. Check retained audio preference and any prior save.
- [ ] Check D-pad wrap, confirm/back and single-tap actions. Cancel the picker and try an invalid input. Confirm the app recovers and existing data remains available.
- [ ] Run the graphics check, verify the reported device and capabilities, swipe to reveal system navigation, background and resume. Confirm immersive bars return and the check redraws. Verify B returns to Settings and the result persists.
- [ ] Import the supported file, observe every phase and launch the game. Check immersive layout, audio, controller directions, action buttons, Start and Select. Test mute on the next launch.
- [ ] Enter and exit a building. Check transition continuity, camera easing, terrain fades and occlusion around the player. Compare the known GLES reveal-window difference separately. Check suspend/resume with a direction held, controller reconnection, and a surface recreation if available.
- [ ] Save via the game menu. Open the exit confirmation, resume once, then return to the launcher. Restart the app, select Continue and verify the expected save slot and progress. Cancel a reimport and confirm the earlier data and save are intact.

## Build and verification

Use the [bootstrap toolchain](android-bootstrap.md) and a Python 3.13 executable on PATH. Keep ANDROID_HOME, JAVA_HOME, GRADLE_USER_HOME and ANDROID_USER_HOME pointed at the intended private toolchain, cache and Android debug identity. The default Gradle debug signing task can create a new key in an empty Android user home. Compare with the accepted APK before attempting an upgrade.

The build adds [Chaquopy 17.2.0](https://chaquo.com/chaquopy/doc/current/android.html) (MIT), CPython 3.13.16 (PSF), Pillow 11.0.0 (MIT-CMU), PyYAML 6.0.3 (MIT), chaquopy-libjpeg 1.5.3 and chaquopy-libyaml 0.2.5. The packaged wheel metadata includes dependency notices. Only the image codecs used by the compiler are needed. The optional TrueType binding and its 4 KiB-aligned FreeType library are excluded. The Python sources and two static helper inputs are allowlisted in Gradle.

On Linux with JDK 17, the SDK and desktop prerequisites installed, run from the repository root. Use an isolated host Python environment with Pillow 11.0.0 and PyYAML 6.0.3 for the compiler probes. The commands write normal build outputs and use temporary synthetic fixtures only.

```sh
sh android/tests/run-game-import.sh
sh android/tests/run-adventure-store.sh
make -j2 test-rom-free
python3 android/tests/run-native-startup.py --compiler
cc -std=c17 -I. -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all tests/test-stick.c -o /path/to/test-stick
/path/to/test-stick
cd android
./prepare-sdl.sh
./gradlew --no-daemon :app:testDebugUnitTest :app:assembleDebug
python3 tests/test-compiler.py
./verify-apk.sh --touch on app/build/outputs/apk/debug/app-debug.apk /path/to/accepted-alpha.6.apk
```

The verifier checks package metadata, signature, permissions, icon configurations, archive inventories, ARM64 libraries and 16 KiB alignment. Omit the reference APK for a fresh CI checkout with an ephemeral debug key. The launcher tests use Robolectric API 30 under JDK 17. The host native probe substitutes session callbacks and uses synthetic data with the production writer, loader, SRAM operations and diagnostic formatter. The emulator-only Gradle property `-PpocketHyruleEmulator` switches the output to x86_64 at the same APK location. Preserve the ARM64 output before using it.
