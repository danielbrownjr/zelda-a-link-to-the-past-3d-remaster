# Royal Laboratory · alpha.5.2

The ordinary launcher still opens vanilla. Only the two original QA-01 SRAM banks can be imported into the lab. The hidden controls keep developer actions out of the normal menu. All storage and identity checks apply independently of those controls.

## On a handheld

1. Finish game setup normally. Unpack the private QA-01 ZIP with its directory structure intact. Keep the two files named **sram.dat** in their respective folders.
2. On the launcher's home page tap the Whirlpool seven times with no gap longer than one second. Alternatively hold L2, R2 and Start together on one controller for three seconds. Both trigger buttons and analog trigger axes are supported.
3. Select **Import QA save bank** and choose the file under **profiles → field → saves** in Android Files. Repeat under **profiles → routes → saves**. Do not use **Reimport game data**. The order of the two bank imports does not matter.
4. **Launch Field Tests** starts an independent adventure with QAALL (all 23 choices), QALAST (last bomb) and QATWO (two-bomb control). **Launch Graphical Routes** offers QALAMP (after the uncle) and QAFOG (before the pedestal), with one empty slot. These are starting points for investigation. Exact scene matches remain unverified.
5. Check **QA MODE** at the bottom left before saving. Use the normal game file selector. [Quick Draw](quick-draw.md) and [recording controls](../android/qualification/README.md) are unchanged. The badge stays separate from the bottom-right recording clock.
6. Use Android Back or L3 + R3 and **Return to launcher**. From the lab menu choose **Return to vanilla** or press Back. The next ordinary Play or Continue opens the original vanilla adventure. Saving in the lab changes only that bank. There is no reset, replacement or merge command.

If a picker is cancelled, no selection is made. Retry a damaged or unsupported file with the original unpacked bank. An existing destination is preserved, including an incomplete or unrecognized directory. If it is unavailable, stop and retain the error and last native session log. Never substitute an in-game slot, snapshot, ROM reimport or app data reset for QA import.

## Storage contract

- The launcher's private worker reads one content URI up to 8,193 bytes. Exactly 8,192 are required. Each 0x500-byte primary record must match its recovery copy at +0xF00. Used slots are consecutive with marker 0x55AA at 0x3E5 and little-endian word sum 0x5A5A modulo 65,536. Remaining records must be zero. The SHA-256 allowlist in LabBank covers the entire unmodified bank, including the trailer. No display name, path, external metadata or persisted URI grant is used.
- One synchronized writer stages a fresh save and a versioned origin receipt in files/adventures/.qa-01-incoming. It rereads the save and commits by a same-parent atomic directory move. A cancelled job cannot publish after cancellation wins the commit lock. Orphan staging is invisible and retried on the next valid import. The only destinations are qa-field and qa-routes. Reimport never replaces a destination. Native startup checks the exact import receipt and file size. The initial hash cannot be required of mutable game saves.
- The launcher sets an explicit internal identity for each launch. EngineActivity freezes the SDL arguments and rejects a missing, incompatible or restored lab request. The dedicated engine process permits one native entry. It opens the selected directory without following links, checks the lab tree, and changes the working directory before starting the shared engine. A rejected selection does not retry in vanilla. SDL joins its native thread before process exit on normal return. No global last-used QA preference exists.
- The [adventure layout](android-v15.md) is relative to the selected directory. SRAM, backup, recovery, snapshots, replay, PPM previews, INI files and saves/hd2d_settings.txt belong to that adventure. The two lab adventures start with default settings. No personal remaps are copied. The launcher mute preference is read app-wide. The validated engine archive is shared read-only during gameplay. Last-session and graphics logs, optional diagnostic recording retention and explicit export remain app-wide. Export important recordings before making more.

## Reproduce on a Linux host

Use the existing [test prerequisites](../tests/README.md), JDK 17, SDL2, Mesa offscreen GL and UBSan. From the repository root run the following commands. All profile writes use private temporary fixtures.

    make -j2 tests/hyrule-test
    sh android/tests/run-lab-bank.sh
    python3 android/tests/run-native-startup.py
    python3 android/tests/run-lab-persistence.py

With the privately supplied QA-01 kit, set ROYAL_LAB_PROFILES to its absolute **profiles** directory. No personal data or ROM is needed. Use the pinned [Android build environment](android-bootstrap.md).

    export ROYAL_LAB_PROFILES=/absolute/path/to/unpacked-kit/profiles
    sh android/tests/run-lab-bank.sh "$ROYAL_LAB_PROFILES"
    python3 android/tests/run-lab-persistence.py --profiles "$ROYAL_LAB_PROFILES"
    (cd android && ./gradlew :app:testDebugUnitTest --rerun)

The Java host checks reject malformed inputs and optionally install the exact private banks. The persistence test exercises production native startup, configuration, the shared synthetic asset archive, save/backup, snapshot/load, settings, replay, reset and GL preview capture. It substitutes the platform storage root and game loop, and records an input without running a real scene. A deliberately wrong destination must fail the same byte comparison. Launcher tests use Robolectric and a test document provider. Hosted CI uses synthetic stores and carries no private bank files. Device input, provider behavior and gameplay still require human qualification.
