#!/usr/bin/env python3
"""Linux host probe for the Android session entry point, using synthetic data only.

Install the desktop test prerequisites in tests/README.md and use a C compiler with
UBSan. From the repository root, run make -j2 tests/hyrule-test and then
python3 android/tests/run-native-startup.py. With --compiler also install Pillow
and PyYAML as in the Android build. The probe writes only to temporary storage.
"""
import argparse
import os
from pathlib import Path
import re
import shlex
import struct
import subprocess
import sys
import tempfile
import zlib


def reserialize(root, work, fixture):
    """Send the 165 synthetic records through the actual desktop/Android writer."""
    sys.path.insert(0, str(root / "assets"))
    import util
    util.ROM = None
    import compile_resources
    keys = re.findall(r"^#define (\w+)(?:\(idx\))? (?:\(\(.+?\)g_asset_ptrs\[|FindInAssetArray\()(\d+)",
                      (root / "src/assets.h").read_text(), re.MULTILINE)
    count, key_size = struct.unpack_from("<II", fixture, 80)
    assert len(keys) == count and key_size == 0
    offset = 88 + 4 * count
    for index, (key, number) in enumerate(keys):
        assert int(number) == index
        size, = struct.unpack_from("<I", fixture, 88 + index * 4)
        offset = (offset + 3) & ~3
        compile_resources.add_asset_uint8(key, fixture[offset:offset + size])
        offset += size
    assert offset == len(fixture)
    directory = work / "serialized/assets"
    directory.mkdir(parents=True)
    cwd = Path.cwd()
    try:
        os.chdir(directory)
        compile_resources.write_assets_to_file()
    finally:
        os.chdir(cwd)
    result = (directory.parent / "zelda3_assets.dat").read_bytes()
    assert result[:84] == fixture[:84] and len(result) > len(fixture)
    print("PASS shared writer serialized", count, "synthetic entries with canonical keys")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", action="store_true")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    harness = root / "tests/hyrule-test"
    if not harness.is_file():
        raise SystemExit("Build the native fixture generator with make -j2 tests/hyrule-test first.")
    if not __debug__:
        raise SystemExit("Run with Python assertions enabled.")
    with tempfile.TemporaryDirectory(prefix="hyrule-startup-") as directory:
        work = Path(directory)
        probe = work / "startup"
        sdl = shlex.split(subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True))
        subprocess.run([
            "cc", "-std=gnu17", "-Werror", "-D__ANDROID__", "-DSDL_MAIN_HANDLED", "-I.",
            "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
            "-fsanitize=undefined", "-fno-sanitize-recover=all",
            "android/tests/test-native-startup.c", "android/app/src/main/cpp/bootstrap.c",
            "android/app/src/main/cpp/graphics_report.c", "src/assets.c", "src/util.c", "src/zelda_rtl.c", *sdl, "-o", probe,
        ], cwd=root, check=True)

        # Supply the three-byte BPS fixture required by tests/test-app.cpp's native case.
        crc = zlib.crc32(b"abc")
        bps = b"BPS1\x83\x83\x80\x88" + struct.pack("<II", crc, crc)
        (work / "copy.bps").write_bytes(bps + struct.pack("<I", zlib.crc32(bps)))
        subprocess.run([harness, "native"], cwd=work, check=True)
        valid = (work / "synthetic-good-assets.dat").read_bytes()
        short = (work / "zelda3_assets.dat").read_bytes()
        assert short == valid[:-1]
        if args.compiler:
            valid = reserialize(root, work, valid)
            short = valid[:-1]
        files = work / "files"
        files.mkdir()
        engine = files / "engine"
        profile = files / "adventures/vanilla"

        def run(case):
            subprocess.run([probe, case], cwd=work, check=True)
            print("PASS Android host startup", case, flush=True)

        run("diagnostic")
        report = engine / "logs/graphics-check.txt"
        expected = ("FAIL · Indexed buffers unavailable\nGLES fixture\nVendor / Renderer\n"
                    "Float yes · Indexed no · Targets 4/2 · Texture 2048\n")
        assert report.read_text() == expected
        assert not report.with_suffix(".tmp").exists()
        run("no-profile")
        assert not profile.exists()
        assert (engine / "logs/last-session.txt").stat().st_size > 0
        saves = profile / "saves"
        saves.mkdir(parents=True)
        (saves / "sram.dat").write_bytes(b"\x2a" * 8192)
        (engine / "saves").mkdir()
        legacy = engine / "saves/sram.dat"
        legacy.write_bytes(b"\x77" * 8192)
        shared = engine / "zelda3_assets.dat"
        local = profile / "zelda3_assets.dat"
        run("missing")
        local.write_bytes(valid)
        run("ignore-profile-local-data")
        shared.write_bytes(b"?" + valid[1:])
        run("wrong-format")
        shared.write_bytes(short)
        run("truncated")
        assert not (saves / "sram.bak").exists()
        shared.write_bytes(valid)
        local.write_bytes(short)
        run("ready")
        assert (saves / "sram.dat").read_bytes() == b"\x3b" * 8192
        assert (saves / "sram.bak").read_bytes() == b"\x2a" * 8192
        assert legacy.read_bytes() == b"\x77" * 8192
        assert shared.read_bytes() == valid and local.read_bytes() == short
        assert not (profile / "logs").exists()
        assert report.read_text() == expected
        print("PASS synthetic diagnostic snapshot persists independently of game logs")
        print("PASS shared data selection and per-adventure SRAM read, write and backup")

        # A rejected QA request must never reach either gameplay or graphics,
        # even when vanilla is present, readable and would start successfully.
        def reject(*params):
            subprocess.run([probe, "reject", *params], cwd=work, check=True)
            assert (saves / "sram.dat").read_bytes() == b"\x3b" * 8192
            assert shared.read_bytes() == valid

        reject("--qa-field")
        reject("--qa-routes")
        reject("--qa-unknown")
        reject("--qa-field/../vanilla")
        reject("--mute", "--qa-routes", "--qa-field")
        reject("--graphics-check", "--qa-field")
        reject("--qa-field", "--graphics-check")
        path = profile.parent / "qa-field"
        path.symlink_to(profile)
        reject("--qa-field")
        path.unlink()
        path.mkdir()
        identity = path / "adventure.json"
        receipt = ('{"schemaVersion":1,"kind":"qa-01","id":"qa-field","sha256":"'
                   '8c0b24de7b0aca33f798eb179d54c530f46f274a06f0ac4682af916c8417f24d"}\n')
        identity.write_text(receipt)
        (path / "saves").symlink_to(saves)
        reject("--qa-field")
        (path / "saves").unlink()
        (path / "saves").mkdir()
        bank = path / "saves/sram.dat"
        bank.write_bytes(bytes(8191))
        reject("--qa-field")
        bank.write_bytes(bytes(8192))
        identity.write_text(receipt.replace("qa-field", "qa-routes"))
        reject("--qa-field")
        identity.write_text(receipt + " ")
        reject("--qa-field")
        identity.write_text(receipt)
        settings = path / "saves/hd2d_settings.txt"
        settings.symlink_to(saves / "sram.dat")
        reject("--qa-field")
        settings.unlink()
        os.link(saves / "sram.dat", settings)
        reject("--qa-field")
        print("PASS invalid session arguments, missing banks, mismatched receipts, short SRAM and links fail closed")


if __name__ == "__main__":
    main()
