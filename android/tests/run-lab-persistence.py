#!/usr/bin/env python3
"""ROM-free Linux integration test, using SDL offscreen Mesa and UBSan.

From the repository root, build make -j2 tests/hyrule-test and run
python3 android/tests/run-lab-persistence.py. Optional --profiles exercises
the production Java import first and needs JDK 17 on PATH. Point it only
at the unpacked QA-01 profiles directory. All sessions use disposable copies.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[2]
BANKS = {
    "qa-field": "8c0b24de7b0aca33f798eb179d54c530f46f274a06f0ac4682af916c8417f24d",
    "qa-routes": "7171c065ea2991ad5b857b3ce831ba2444c3234066a6ea7db97b085903307b46",
}
NAMES = ["vanilla", *BANKS]


def synthetic(rupees):
    bank = bytearray(8192)
    struct.pack_into("<HH", bank, 0x360, rupees, rupees)
    struct.pack_into("<H", bank, 0x3e5, 0x55aa)
    checksum = (0x5a5a - sum(struct.unpack_from("<639H", bank))) & 0xffff
    struct.pack_into("<H", bank, 0x4fe, checksum)
    bank[0xf00:0x1400] = bank[:0x500]
    bank[-2] = 2
    return bank


def java(work, action):
    subprocess.run(["java", "-cp", work, "com.danielbrownjr.pockethyrule.LabPersistence", action],
                   cwd=work, check=True)


def prepare_kit(work, profiles):
    source = ROOT / "android/app/src/main/java/com/danielbrownjr/pockethyrule"
    subprocess.run(["javac", "--release", "17", "-d", work, source / "AdventureStore.java",
                    source / "LabBank.java", ROOT / "android/tests/LabPersistence.java"], check=True)
    (work / ".lab-test").touch(exist_ok=False)
    with (profiles / "SHA256SUMS").open("rb") as sums:
        assert hashlib.sha256(sums.read(1024)).hexdigest() == \
            "bc723161bd9f4937e77f55b93d432bd0de9a20e48ff7d423e526b3b7c8431ed0"
    for name, digest in BANKS.items():
        path = profiles / name.removeprefix("qa-") / "saves/sram.dat"
        with path.open("rb") as f:
            data = f.read(8193)
        assert len(data) == 8192 and hashlib.sha256(data).hexdigest() == digest
        (work / ("input-" + name)).write_bytes(data)


def seed(files, assets, profiles):
    engine = files / "engine"
    engine.mkdir(parents=True)
    (engine / "zelda3_assets.dat").write_bytes(assets)
    for tag, name in enumerate(NAMES):
        adventure = files / "adventures" / name
        saves = adventure / "saves"
        if not profiles or name == "vanilla":
            saves.mkdir(parents=True)
            metadata = {"schemaVersion": 1, "kind": "vanilla", "id": "vanilla", "name": "Vanilla"}
            if name in BANKS:
                metadata = dict(schemaVersion=1, kind="qa-01", id=name, sha256=BANKS[name])
            (adventure / "adventure.json").write_text(json.dumps(metadata, separators=(",", ":")) + "\n")
            (saves / "sram.dat").write_bytes(synthetic(111 + tag))
        (adventure / "zelda3.user.ini").write_text(f"[Sound]\nMSUVolume={10 + tag}\n")
        (saves / "hd2d_settings.txt").write_text(f"volume {20 + tag}\n")
        (saves / "sram.bak").write_bytes(synthetic(211 + tag))
        (saves / "save0.sav").write_text("distinct snapshot sentinel " + name)
        (saves / "save0.ppm").write_bytes(b"P6 1 1 255\n" + bytes([tag, tag, tag]))
        if profiles and name == "vanilla":
            before = contents(files)
            java(files.parent, "install")
            installed = contents(files)
            assert all(installed[p] == data for p, data in before.items())
            assert set(installed) - before.keys() == {
                f"adventures/{bank}/{part}" for bank in BANKS for part in ("adventure.json", "saves/sram.dat")
            }


def contents(files):
    # Compare actual bytes and inventory, excluding only the shared session log.
    return {p.relative_to(files).as_posix(): p.read_bytes() for p in files.rglob("*")
            if p.is_file() and p != files / "engine/logs/last-session.txt"}


def check_write(before, after, expected):
    saves = f"adventures/{expected}/saves/"
    assert before.keys() == after.keys()
    changes = {p for p in before if before[p] != after[p]}
    required = {saves + p for p in ("sram.dat", "sram.bak", "save0.sav", "save0.ppm", "hd2d_settings.txt")}
    assert changes == required, f"wrong adventure writes: {sorted(changes)}"
    assert after[saves + "sram.bak"] == before[saves + "sram.dat"]
    bank = after[saves + "sram.dat"]
    assert bank[0x500:0xf00] == before[saves + "sram.dat"][0x500:0xf00]
    assert bank[0x1400:] == before[saves + "sram.dat"][0x1400:]
    assert bank[:0x500] == bank[0xf00:0x1400]
    assert sum(struct.unpack_from("<640H", bank)) & 0xffff == 0x5a5a


def check_figures(files, launch):
    # Synthetic v1 player with three empty metadata fields and one inked row.
    sprite = bytearray(34 + 0x7000 + 124)
    struct.pack_into("<4sB4xIHIHH", sprite, 0, b"ZSPR", 1, 34, 0x7000, 34 + 0x7000, 124, 1)
    sprite[34] = 0x3c
    checksum = (sum(sprite) + 510) & 65535
    struct.pack_into("<HH", sprite, 5, checksum, checksum ^ 65535)
    library = files / "figuren"
    library.mkdir()
    (library / "Finch.zspr").write_bytes(sprite)
    (library / ".incoming").write_bytes(sprite)
    (library / "Alias.zspr").symlink_to("Finch.zspr")
    sprite[34] ^= 1
    (library / "Broken.zspr").write_bytes(sprite)
    before = contents(files)
    for name in NAMES:
        launch(name, "looks")
        assert contents(files) == before
    # A symlink to a real library and a profile-local shadow must both fail.
    library.rename(files / "other")
    library.symlink_to("other", target_is_directory=True)
    local = files / "adventures/vanilla/figuren"
    local.mkdir()
    (local / "Shadow.zspr").write_bytes((files / "other/Finch.zspr").read_bytes())
    before = contents(files)
    launch("vanilla", "missing")
    assert contents(files) == before
    print("PASS shared library, distinct slots, no writes, bad checksum, links, missing sprite and snapshot colours")


def run(work, profiles):
    env = os.environ | {"HOME": str(work), "SDL_VIDEODRIVER": "offscreen",
                        "SDL_AUDIODRIVER": "dummy", "LIBGL_ALWAYS_SOFTWARE": "1"}
    env.pop("HD2D_DEV", None)
    files = work / "files"
    if profiles:
        prepare_kit(work, profiles)
    subprocess.run(["make", "-s", "-f", "android/tests/lab-persistence.mk",
                    f"OUT={work}", "lab-persistence"], cwd=ROOT, env=env, check=True)
    # Reuse the same synthetic asset producer as run-native-startup.py.
    crc = zlib.crc32(b"abc")
    patch = b"BPS1\x83\x83\x80\x88" + struct.pack("<II", crc, crc)
    (work / "copy.bps").write_bytes(patch + struct.pack("<I", zlib.crc32(patch)))
    subprocess.run([ROOT / "tests/hyrule-test", "native"], cwd=work, env=env, check=True)
    assets = (work / "synthetic-good-assets.dat").read_bytes()

    def launch(name, action):
        args = [work / "probe", str(NAMES.index(name)), action]
        if name == "qa-field":
            args.append("--mute")
        if name in BANKS:
            args.append("--" + name)
        subprocess.run(args, cwd=work, env=env, check=True)

    # Mutate the selected profile at the launch boundary. Real writes to
    # Routes must fail the same Field assertions used by the positive cases.
    seed(files, assets, profiles)
    original = contents(files)
    launch("qa-routes", "save")
    changed = contents(files)
    check_write(original, changed, "qa-routes")
    try:
        check_write(original, changed, "qa-field")
    except AssertionError as error:
        assert "wrong adventure writes" in str(error)
        print("PASS wrong-profile negative control detected actual misdirected writes", flush=True)
    else:
        raise AssertionError("wrong-profile mutation escaped detection")
    files.rename(work / "negative-control")

    seed(files, assets, profiles)
    original = previous = contents(files)
    launch("vanilla", "read")
    assert contents(files) == previous
    for name in BANKS:
        launch(name, "save")
        current = contents(files)
        check_write(previous, current, name)
        launch("vanilla", "read")
        assert contents(files) == current
        previous = current
        print("PASS", name, "isolated SRAM, backup, state, GL preview, settings, reset, replay and vanilla return")
    for name in BANKS:
        launch(name, "read")
        assert contents(files) == previous
    if profiles:
        java(work, "recheck")
        print("PASS production Java imports and post-gameplay launchability")
    launch("vanilla", "read")
    assert contents(files) == previous
    assert all(previous[p] == data for p, data in original.items()
               if p.startswith(("adventures/vanilla/", "engine/")))
    print("PASS cwd ownership, duplicate launch rejection, fresh-process reloads, byte-identical vanilla and assets",
          "QA-01 banks" if profiles else "synthetic banks")
    check_figures(files, launch)


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Python assertions must be enabled.")
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--profiles", type=Path, help="optional unmodified QA-01 kit profiles")
    args = cli.parse_args()
    with tempfile.TemporaryDirectory(prefix="royal-persistence-") as directory:
        run(Path(directory), args.profiles)
