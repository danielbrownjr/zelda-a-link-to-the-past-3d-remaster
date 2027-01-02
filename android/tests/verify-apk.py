"""Read-only inspection for verify-apk.sh. Requires Python 3.10+, SDK and NDK tools."""
import argparse
from hashlib import sha1, sha256
from io import BytesIO
import json
import os
from pathlib import Path
import re
import struct
import subprocess
from zipfile import BadZipFile, ZipFile, ZIP_STORED

ANDROID_HOME = Path(os.environ["ANDROID_HOME"])
SDK = ANDROID_HOME / "build-tools/36.0.0"
LLVM = ANDROID_HOME / "ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/bin"
PACKAGE = "com.danielbrownjr.pockethyrule"
PREFIX = "assets/chaquopy/"
LIBRARIES = {"lib/arm64-v8a/lib" + name + ".so" for name in """
    SDL2 pocket_hyrule chaquopy_java python3 python3.13 crypto_chaquopy crypto_python
    sqlite3_chaquopy sqlite3_python ssl_chaquopy ssl_python
""".split()}
LICENSES = {"assets/licenses/" + name + ".txt" for name in ("Opus-BSD", "SDL2-zlib", "engine-MIT", "chaquopy-MIT", "CPython")}
COMPILER = {name + ".pyc" for name in """
    prepare_game compile_resources compile_music extract_resources extract_music
    sprite_sheet_info sprite_sheets tables text_compression util
""".split()}
INPUTS = {"3x5_font.png": "other", "palette_usage.bin": "assets"}


def extensions(names):
    return {name + ".cpython-313-aarch64-linux-android.so" for name in names.split()}


BOOTSTRAP = {"bootstrap-native/arm64-v8a/" + name for name in
             extensions("_bz2 _ctypes _datetime _lzma _opcode _random _struct binascii math mmap zlib")
             | {"java/chaquopy.so"}}
STDLIB = extensions("""
    _asyncio _bisect _blake2 _codecs_cn _codecs_hk _codecs_iso2022 _codecs_jp
    _codecs_kr _codecs_tw _contextvars _csv _decimal _elementtree _hashlib _heapq
    _interpchannels _interpqueues _interpreters _json _lsprof _md5 _multibytecodec
    _pickle _posixsubprocess _queue _sha1 _sha2 _sha3 _socket _sqlite3 _ssl
    _statistics _xxtestfuzz _zoneinfo array cmath fcntl pyexpat resource select
    syslog termios unicodedata xxlimited xxlimited_35 xxsubtype
""")
WHEELS = {
    "PIL/_imaging.so", "PIL/_imagingmath.so", "PIL/_imagingmorph.so", "PIL/_imagingtk.so",
    "chaquopy/lib/libjpeg_chaquopy.so", "chaquopy/lib/libyaml-0.so", "yaml/_yaml.so",
}
# Compact allowlists for the pinned runtime's non-native entries. These hash the
# sorted, LF-joined member names (including directories), independent of ZIP timestamps.
RUNTIME_NAMES = {
    "bootstrap.imy": "078be2cf9a905d28afcdbc325ac30e930b128c39d97eaab748051ad94fe7342e",
    "stdlib-common.imy": "ed0ac94cb2782c707b84b710071f94779ec287d2c24e1549a2855655a186a7b9",
    "requirements-common.imy": "ae574c822e558c10fb189dd2833e1e2dd7a614e98b6b4313f72847acfc3c0d7d",
}
NATIVE_ARCHIVES = {"stdlib-arm64-v8a.imy": STDLIB, "requirements-common.imy": WHEELS}
ARCHIVES = set(RUNTIME_NAMES) | {"stdlib-arm64-v8a.imy", "requirements-arm64-v8a.imy", "app.imy"}
PACKAGED_ARCHIVES = {PREFIX + name for name in ARCHIVES}


def require(ok, message):
    if not ok:
        raise SystemExit("APK verification failed: " + message)


def exact(label, actual, expected):
    require(actual == expected,
            f"{label} missing {sorted(expected - actual)} unexpected {sorted(actual - expected)}")


def tool(*args, data=None):
    return subprocess.check_output(args, input=data).decode()


def dump(apk, kind, *args):
    return tool(SDK / "aapt2", "dump", kind, apk, *args)


def signature(apk, version_code, version_name):
    badging = dump(apk, "badging")
    require(badging.startswith(f"package: name='{PACKAGE}' versionCode='{version_code}' "
                               f"versionName='{version_name}'"), "package or version")
    require("application-debuggable" in badging.splitlines(), "expected a debuggable APK")
    output = tool(SDK / "apksigner", "verify", "--verbose", "--print-certs", apk)
    digest = re.search(r"^Signer #1 certificate SHA-256 digest: ([0-9a-f]{64})$", output, re.M)
    require("Verified using v2 scheme (APK Signature Scheme v2): true" in output and
            "Number of signers: 1" in output.splitlines() and digest and
            re.search(r"^Signer #1 certificate DN: .*CN=Android Debug(,|$)", output, re.M),
            "expected a single verified Android Debug signer")
    return badging, digest[1]


def manifest(apk, badging):
    lines = {line.strip() for line in badging.splitlines()}
    for expected in ("minSdkVersion:'26'", "targetSdkVersion:'35'", "native-code: 'arm64-v8a'",
                     "uses-gl-es: '0x30000'", "application-label:'Pocket Hyrule'"):
        require(expected in lines, expected)
    require(f"launchable-activity: name='{PACKAGE}.LauncherActivity'" in badging, "launcher activity")
    require(dump(apk, "permissions").splitlines() == [
        f"package: {PACKAGE}", "uses-permission: name='android.permission.VIBRATE'"],
        "only VIBRATE may be requested")
    xml = dump(apk, "xmltree", "--file", "AndroidManifest.xml")
    require(re.search(r":glEsVersion\(\w+\)=0x00030000\s+A: [^\n]+:required\(\w+\)=true", xml),
            "GLES 3.0 must be required")
    require(f'"{PACKAGE}.EngineActivity"' in xml and '=":engine"' in xml, "SDL activity process")
    print(badging.rstrip())
    return xml


def resources(apk, archive, xml, gameplay):
    table = dump(apk, "resources")
    # This Boolean drives the launcher and session editor, independent of JNI.
    values = re.findall(r"^ +resource 0x[0-9a-f]+ bool/touch_gameplay\s+\(\) (true|false)$", table, re.M)
    require(values == [str(gameplay).lower()], "touch gate resource mismatch")
    print("PASS gameplay touch gate", "on" if gameplay else "off")

    application = xml.partition("E: application ")[2].partition("E: ")[0]
    for field, name in (("icon", "ic_launcher"), ("roundIcon", "ic_launcher_round")):
        icon = re.search(rf"resource (0x\w+) mipmap/{name}\s*\n((?: +\(.*\n)+)", table)
        require(icon and re.search(rf":{field}\(\w+\)=@{icon[1]}\b", application), f"manifest {field}")
        files = set(re.findall(r"\(file\) (res/\S+)", icon[2]))
        for density, pixels in zip(("mdpi", "hdpi", "xhdpi", "xxhdpi", "xxxhdpi"), (48, 72, 96, 144, 192)):
            path = next((p for p in files if re.fullmatch(
                rf"res/mipmap-{density}(?:-v4)?/{name}\.png", p)), None)
            require(path, f"{name} {density} legacy icon")
            png = archive.read(path)
            require(len(png) >= 24 and png.startswith(b"\x89PNG\r\n\x1a\n") and
                    struct.unpack(">II", png[16:24]) == (pixels, pixels), f"{path} size")
        for version in (26, 33):
            path = f"res/mipmap-anydpi-v{version}/{name}.xml"
            require(path in files, path)
            tree = dump(apk, "xmltree", "--file", path)
            layers = {"adaptive-icon", "background", "foreground"}
            if version == 33:
                layers.add("monochrome")
            require(layers <= set(re.findall(r"E: ([\w-]+)", tree)), f"adaptive layers in {path}")
        print(f"PASS {field} @mipmap/{name}, 5 legacy densities, adaptive v26, monochrome v33")


def inspect_elf(name, data, gameplay):
    elf = tool(LLVM / "llvm-readelf", "-h", "-l", "-n", "-d", "-", data=data)
    loads = [line.split() for line in elf.splitlines() if line.strip().startswith("LOAD ")]
    require(re.search(r"Class:\s+ELF64", elf) and re.search(r"Machine:\s+AArch64", elf)
            and re.search(r"Type:\s+DYN", elf) and "NT_ANDROID_TYPE_IDENT" in elf and loads,
            f"expected Android AArch64 shared object {name}")
    for load in loads:
        alignment = int(load[-1], 16)
        require(alignment >= 16384 and alignment & (alignment - 1) == 0 and
                (int(load[1], 16) - int(load[2], 16)) % alignment == 0,
                f"LOAD alignment in {name}")
    needed = set(re.findall(r"Shared library: \[(.*?)\]", elf))
    if name.endswith("/libpocket_hyrule.so"):
        symbols = tool(LLVM / "llvm-nm", "--dynamic", "--defined-only", "-", data=data)
        required = {"SDL_main", "ZeldaRunFrame", "Hd2d_Draw",
                    "QuickDraw_Step", "QuickDraw_Button", "Hud_EquipQuick",
                    "Java_com_danielbrownjr_pockethyrule_EngineActivity_interruptQuickDraw",
                    "Java_com_danielbrownjr_pockethyrule_AppStorage_validateAssets",
                    "Java_com_danielbrownjr_pockethyrule_EngineActivity_requestGameSettings",
                    "Java_com_danielbrownjr_pockethyrule_TouchRuntime_permitted",
                    "Java_com_danielbrownjr_pockethyrule_NativeDiagnostics_enable",
                    "Java_com_danielbrownjr_pockethyrule_NativeDiagnostics_sessionMillis",
                    "Java_com_danielbrownjr_pockethyrule_NativeDiagnostics_poll"}
        require(required <= set(symbols.split()) and "libSDL2.so" in needed, "native engine contract")
        print("PASS engine exports", *sorted(required))
        nav = {"Java_com_danielbrownjr_pockethyrule_SettingsNavigation_" + method
               for method in ("submit", "interrupt")}
        exported = nav.intersection(symbols.split())
        exact("touch gate JNI exports", exported, nav if gameplay else set())
        print("PASS touch gate JNI exports", sorted(exported))
    if name.startswith("lib/"):
        print(name, "NEEDED", *sorted(needed))
    return needed


def inventory(archive, label, needed, gameplay):
    names = set(archive.namelist())
    require(len(names) == len(archive.infolist()) and archive.testzip() is None, f"{label} ZIP integrity")
    for name in sorted(names):
        require(not name.startswith("/") and ".." not in name.split("/") and "\\" not in name,
                f"invalid member path in {label}")
        require(not re.search(r"\.(sfc|smc|dat|srm|sav|rom|bps|ips|zip|7z|rar)$|zelda3_assets", name, re.I),
                f"unexpected game data or archive in {label}")
        with archive.open(name) as member:
            magic = member.read(4)
            require((magic == b"\x7fELF") == name.endswith(".so"), f"unexpected native file {name}")
            require(magic not in (b"PK\x03\x04", b"PK\x05\x06") or
                    (label == "APK" and name in PACKAGED_ARCHIVES),
                    f"unapproved nested ZIP in {label}")
            if name.endswith(".pyc"):
                require(magic == b"\xf3\r\r\n", f"expected Python 3.13 bytecode {name}")
            if name.endswith(".so"):
                needed.update(inspect_elf(name, magic + member.read(), gameplay))
    return names


def payload(archive, gameplay):
    needed = set()
    names = inventory(archive, "APK", needed, gameplay)
    require(not any(n.lower().endswith(".zspr") for n in names), "unexpected bundled sprite")
    assets = ARCHIVES | BOOTSTRAP | {"cacert.pem"}
    expected = {PREFIX + name for name in assets | {"build.json"}} | LICENSES | LIBRARIES
    # Match the four reviewed, encoded atlas pages byte for byte. Keep the outer
    # allowlist exact and reject extra themes or untracked asset directories.
    pages = {"assets/touch/" + theme + ".png" for theme in ("royal", "woodland", "moonlit", "clear")}
    expected |= pages
    exact("APK assets and libraries", {n for n in names if n.startswith(("assets/", "lib/"))
                                       or n.endswith(".so")}, expected)
    for page in sorted(pages):
        source = Path(__file__).resolve().parents[1] / "app/src/main" / page
        require(archive.read(page) == source.read_bytes(), f"unexpected atlas bytes for {page}")
    print("PASS four packaged touch atlases identical to source")
    for name in names - expected:
        require(name in {"AndroidManifest.xml", "resources.arsc",
                         "META-INF/com/android/build/gradle/app-metadata.properties"} or
                re.fullmatch(r"classes\d*\.dex|res/(drawable|mipmap)[^/]*/[^/]+\.(xml|png|webp|jpg)", name),
                f"unexpected APK entry {name}")
    require(all(archive.getinfo(name).compress_type == ZIP_STORED for name in LIBRARIES),
            "expected directly loadable, uncompressed Android libraries")
    build = json.loads(archive.read(PREFIX + "build.json"))
    require(build["python_version"] == "3.13", "Chaquopy interpreter")
    exact("Chaquopy manifest", set(build["assets"]), assets)
    for name, digest in build["assets"].items():
        require(sha1(archive.read(PREFIX + name)).hexdigest() == digest, f"Chaquopy manifest {name}")

    libraries = {n for n in names if n.endswith(".so")}
    for name in sorted(ARCHIVES):
        with ZipFile(BytesIO(archive.read(PREFIX + name))) as nested:
            entries = inventory(nested, name, needed, gameplay)
            native = {n for n in entries if n.endswith(".so")}
            exact(name + " libraries", native, NATIVE_ARCHIVES.get(name, set()))
            libraries.update(native)
            if name == "app.imy":
                exact(name, entries, COMPILER | set(INPUTS))
                for path, folder in INPUTS.items():
                    source = Path(__file__).resolve().parents[2] / folder / path
                    require(nested.read(path) == source.read_bytes(), f"compiler input {path}")
                print("PASS compiler inventory", *sorted(entries))
            elif name in RUNTIME_NAMES:
                listing = "\n".join(sorted(entries - native)).encode()
                require(sha256(listing).hexdigest() == RUNTIME_NAMES[name], f"{name} runtime inventory")
            else:
                exact(name, entries, native)
            print(f"PASS {name} ZIP and allowlist, {len(entries)} entries, {len(native)} native")
    system = {"libandroid.so", "libc.so", "libdl.so", "libGLESv1_CM.so", "libGLESv2.so",
              "liblog.so", "libm.so", "libOpenSLES.so", "libz.so"}
    missing = needed - system - {Path(n).name for n in libraries}
    require(not missing, f"unresolved native dependencies {sorted(missing)}")
    print(f"PASS {len(libraries)} Android AArch64 ELF libraries, all LOAD alignments >= 16 KiB")
    print("PASS APK integrity, no ROM or generated game data entries")


def main(apk, reference, gameplay):
    badging, signer = signature(apk, 15, "0.1.0-alpha.7")
    print("PASS v2 Android Debug signature, certificate SHA-256", signer)
    if reference:
        reference_sha = sha256(reference.read_bytes()).hexdigest()
        require(reference_sha == "43100ee4cde0b30f322a6d80c7ae8d20465897d7d25f08456149c9e05a1eb033",
                "expected the reference alpha.6 APK")
        require(signature(reference, 14, "0.1.0-alpha.6")[1] == signer ==
                "8ac3abd6d440bc72e1e959de48bcf90669ab6f957625cd6fa8c5b39ab57f6201",
                "alpha.6 signer mismatch")
        print("PASS signer matches reference alpha.6 APK, APK SHA-256", reference_sha)
    else:
        print("No reference APK supplied. Local signing continuity unchecked.")
    xml = manifest(apk, badging)
    tool(SDK / "zipalign", "-c", "-P", "16", "4", apk)
    print("PASS 16 KiB APK ZIP alignment")
    with ZipFile(apk) as archive:
        payload(archive, gameplay)
        resources(apk, archive, xml, gameplay)
        dex = [archive.read(n) for n in archive.namelist() if re.fullmatch(r"classes\d*\.dex", n)]
        for cls in ("TouchEditor", "TouchRuntime", "SettingsNavigation",
                    "EngineActivity", "LauncherActivity", "NativeDiagnostics", "GameDiagnostics",
                    "RecordingTimestamp", "GameMenu", "ThumbButtons", "DiagnosticStore", "GameImport", "AdventureStore",
                    "LabBank", "LabGesture", "CharacterSprites"):
            name = f"L{PACKAGE.replace('.', '/')}/{cls};".encode()
            require(any(name in data for data in dex), f"missing {cls}")
        revision = os.environ.get("QUALIFICATION_COMMIT")
        if revision:
            require(re.fullmatch("[0-9a-f]{40}", revision) and
                    any(revision.encode() in data for data in dex), "diagnostic build identity")
            print("PASS embedded build identity", revision)
        print("PASS launcher, import, adventure, session menu and diagnostic classes")
    print("APK bytes", apk.stat().st_size)
    print("APK SHA-256", sha256(apk.read_bytes()).hexdigest())


if __name__ == "__main__":
    try:
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--touch", choices=("on", "off"), required=True)
        parser.add_argument("apk", type=Path)
        parser.add_argument("reference", type=Path, nargs="?")
        args = parser.parse_args()
        main(args.apk.resolve(strict=True), args.reference and args.reference.resolve(strict=True),
             args.touch == "on")
    except (OSError, BadZipFile, ValueError, KeyError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"APK verification failed: {error}") from None
