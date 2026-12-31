#!/bin/sh
# Inspect the delivered ARM64 debug candidate with the pinned Android SDK tools.
set -eu
if [ "$#" -ne 1 ]; then
    echo "Usage: ANDROID_HOME=/path/to/sdk $0 pocket-hyrule.apk" >&2
    exit 2
fi
: "${ANDROID_HOME:?Set ANDROID_HOME to the pinned Android SDK}"
: "${JAVA_HOME:?Set JAVA_HOME to the JDK 17 installation}"
export PATH="$JAVA_HOME/bin:$PATH"
apk=$(realpath "$1")
sdk="$ANDROID_HOME/build-tools/36.0.0"
ndk="$ANDROID_HOME/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/bin"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

"$sdk/aapt2" dump badging "$apk" | tee "$tmp/badging"
grep -F "name='com.danielbrownjr.pockethyrule' versionCode='1' versionName='0.1.0-alpha.1'" "$tmp/badging"
grep -Fx "minSdkVersion:'26'" "$tmp/badging"
grep -Fx "targetSdkVersion:'35'" "$tmp/badging"
grep -Fx "native-code: 'arm64-v8a'" "$tmp/badging"
grep -F "launchable-activity: name='com.danielbrownjr.pockethyrule.LauncherActivity'" "$tmp/badging"
"$sdk/aapt2" dump permissions "$apk"
"$sdk/apksigner" verify --verbose --print-certs "$apk" | tee "$tmp/signature"
grep -E "^Signer #1 certificate DN: .*CN=Android Debug(,|$)" "$tmp/signature"
"$sdk/zipalign" -c -P 16 4 "$apk"
python3 - "$apk" "$tmp" <<'PYZIP'
from pathlib import Path
import sys
from zipfile import ZipFile

apk, work = sys.argv[1], Path(sys.argv[2])
with ZipFile(apk) as archive:
    names = archive.namelist()
    if len(names) != len(set(names)) or archive.testzip() is not None:
        raise SystemExit("APK ZIP integrity check failed")
    (work / "entries").write_text("".join(f"{name}\n" for name in sorted(names)))
    for name in ("libSDL2.so", "libpocket_hyrule.so"):
        (work / name).write_bytes(archive.read("lib/arm64-v8a/" + name))
PYZIP
sed -n '/^assets\/[^/]\|^lib\//p' "$tmp/entries"
sed -n '/^assets\/[^/]/p' "$tmp/entries" > "$tmp/assets"
cat > "$tmp/expected-assets" <<'ASSETS'
assets/licenses/Opus-BSD.txt
assets/licenses/SDL2-zlib.txt
assets/licenses/engine-MIT.txt
ASSETS
diff -u "$tmp/expected-assets" "$tmp/assets"
sed -n '/^lib\/.*\.so$/p' "$tmp/entries" > "$tmp/libs"
printf '%s\n' 'lib/arm64-v8a/libSDL2.so' 'lib/arm64-v8a/libpocket_hyrule.so' > "$tmp/expected-libs"
diff -u "$tmp/expected-libs" "$tmp/libs"
while IFS= read -r entry; do
    printf '\n%s\n' "$entry"
    "$ndk/llvm-readelf" -h -n -d -l "$tmp/${entry##*/}" > "$tmp/elf"
    grep -E 'Class:|Machine:|NT_VERSION|Android|NEEDED| LOAD ' "$tmp/elf"
    grep -Eq 'Class:[[:space:]]+ELF64' "$tmp/elf"
    grep -Eq 'Machine:[[:space:]]+AArch64' "$tmp/elf"
    grep -F 'Android' "$tmp/elf"
    awk '/^[[:space:]]*LOAD[[:space:]]/ { if ($NF != "0x4000") exit 1; count++ }
         END { if (!count) exit 1 }' "$tmp/elf"
done < "$tmp/libs"
"$ndk/llvm-nm" --dynamic --defined-only "$tmp/libpocket_hyrule.so" | awk '
    $3 == "SDL_main" { entry = 1 }
    $3 == "Java_com_danielbrownjr_pockethyrule_AppStorage_validateAssets" { validator = 1 }
    END { if (!entry || !validator) exit 1 }
'
printf '\nAPK bytes: '
wc -c < "$apk"
sha256sum "$apk"
