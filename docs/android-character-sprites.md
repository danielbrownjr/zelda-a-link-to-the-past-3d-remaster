# Import a character on Android

ART-02 is a separate ARM64 debug candidate based on alpha.5.5. It uses the same package name and signing policy. Code 12 replaces a matching code 11 installation in place. They cannot coexist under this package name. Android normally blocks a return to a lower version code. Keep the existing installation and its private data if the signer or code is wrong.

1. Finish saving and return to the launcher. In **Settings**, select **Import Character Sprite**. Choose one unpacked player `.zspr` document in Android Files. The launcher reports the installed name.
2. Start the adventure from the launcher. Load the intended save, then open **Settings → Ground, Link → Look of Link** in the game and change the value to that name. The menu displays uppercase letters.
3. To switch back, select **Original** for the same save. Other slots keep their choices. Selecting a look outside a populated save can change the native default for new files.

You can import before game setup. A sprite does not provide game data. Use 1–15 ASCII letters or digits for the name. A single space, dot, hyphen or underscore may separate words within that limit. The extension is case insensitive. Avoid reserved menu labels. A duplicate keeps the first installed name. If different artwork conflicts with a name or native ID, choose a different name before importing it. There are 31 custom slots. This build has no deletion or replacement action.

## Data flow

The launcher uses a temporary read grant for one content URI. The worker reads at most 32,922 bytes, including a one-byte overflow probe. It requires a canonical little-endian ZSPR v1 player header with zero reserved fields, an additive checksum and complement, and up to 4 KiB of terminated metadata (two UTF-16LE strings and an ASCII credit). Graphics and palette must follow in order, with no gaps or trailing bytes. The 896 4bpp tiles must include both ink and transparency. The final 124 bytes contain four 15-colour BGR555 banks and two glove colours. This deliberately excludes padded, alternate-layout and incomplete files that a more permissive desktop loader might read. Structural checks cannot decide whether a custom pose is drawn correctly.

Only the launcher writes `files/figuren`. All imports share one process-wide lock from the inventory check through publication. After syncing and verifying a temporary file, the launcher checks again that the destination is absent without following links, then moves the file atomically in the same directory. Existing files are protected by this single-writer design. If the move fails, the import stops without falling back to a copy. The temporary name has no sprite extension. A later new import removes any abandoned stage without modifying a committed inode. The engine reads the library once from the verified `files/adventures/<id>` working directory at session startup. It rejects linked directories and linked entries, checks bounds and checksum, and caches the decoded assets. No hot reload is required. Returning only to the in-game file menu does not rescan the directory.

The native selector stores the 31-bit filename hash in the adventure's `saves/hd2d_settings.txt` under `figure_1` through `figure_3`. The new-file preference is `figure_new`. Sorting the library does not change IDs. A missing ID resolves to Original and is retained for a future session. When restoring a snapshot with a missing selection, Android restores settled player colours from the baseline gear and form. Mixed transition palettes and the electric effect keep their normal refresh path. Imports do not modify the global LinkGraphics setting, SRAM, snapshots, game assets or profile directories.

## ROM-free checks

From the repository root on Linux, use JDK 17, Python 3, the [desktop test prerequisites](../tests/README.md) and the [Android qualification toolchain](../android/qualification/README.md). These checks use temporary test profiles and normal local build outputs.

```sh
sh android/tests/run-character-sprites.sh
make -j2 tests/hyrule-test
python3 android/tests/run-lab-persistence.py
cd android
./prepare-sdl.sh
./gradlew --no-daemon --max-workers=2 :app:testDebugUnitTest
```

Expect successful synthetic import, negative controls, profile and selector tests, and a passing launcher suite. To include a local fixture in the host and picker tests, set `HYRULE_TEST_ZSPR` to its absolute path and `HYRULE_TEST_ZSPR_SHA256` to its independently verified lowercase digest. Use a lowercase extension and a name distinct from Finch and Wren. Rerun Gradle tests when changing those environment variables. The optional fixture stays outside the application source sets.
