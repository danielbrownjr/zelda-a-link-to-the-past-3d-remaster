#!/usr/bin/env python3
"""Run real desktop GL / GLES presenters and optionally preserve full-sized readbacks."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
SCENES = ROOT / "tests/touch-presentation-scenes"


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def encode(ppm):
    # Lossless packaging only. Complete unmodified GL RGB rows, top to bottom.
    magic, dimensions, white, rgb = ppm.read_bytes().split(b"\n", 3)
    width, height = map(int, dimensions.split())
    if (magic, white, width, height, len(rgb)) != (b"P6", b"255", 1440, 675, 1440 * 675 * 3):
        raise ValueError(f"invalid capture {ppm.name}")
    row = width * 3
    scanlines = b"".join(b"\0" + rgb[i:i + row] for i in range(0, len(rgb), row))
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) +
            chunk(b"IDAT", zlib.compress(scanlines)) + chunk(b"IEND", b""))


def proof(work, output):
    images = {p.stem: encode(p) for p in work.glob("*.ppm")}
    if len(images) != 40:
        raise ValueError("incomplete set of presentation captures")
    for scene in ("classic-field", "hd-vault"):
        if images[scene + "-disabled"] != images[scene + "-invisible"]:
            raise ValueError(f"hidden rendering changed {scene}")
        for state in ("idle", "pressed", "stick", "reduced"):
            if len({images[f"{t}-{scene}-{state}"] for t in ("royal", "woodland", "moonlit", "clear")}) != 4:
                raise ValueError(f"missing distinct themes in {scene} {state}")
    output.mkdir()
    with (output / "SHA256SUMS").open("w", encoding="utf-8") as f:
        for name, png in sorted(images.items()):
            (output / (name + ".png")).write_bytes(png)
            f.write(f"{hashlib.sha256(png).hexdigest()}  {name}.png\n")
    shutil.copyfile(SCENES / "README.md", output / "README.md")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("binary", type=Path)
    cli.add_argument("--output", type=Path, help="new directory for 1440×675 GLES captures")
    args = cli.parse_args()
    binary = args.binary.resolve(strict=True)
    for api in ("gl", "gles"):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            env = os.environ.copy()
            for key in ("TIME", "FULL", "HD2D_DEV", "MESA_GL_VERSION_OVERRIDE", "MESA_GLES_VERSION_OVERRIDE"):
                env.pop(key, None)
            env.update(SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy", LP_NUM_THREADS="1",
                       LIBGL_ALWAYS_SOFTWARE="1", HOME=tmp,
                       POCKET_TOUCH_ASSETS=str(ROOT / "android/app/src/main/assets/touch"))
            full = api == "gles" and args.output is not None
            if api == "gles":
                env["MESA_GLES_VERSION_OVERRIDE"] = "3.0"
            shutil.copyfile(ROOT / "tests/passthrough.glsl", work / "copy.glsl")
            (work / "fixture.glslp").write_text("shaders = 2\nshader0 = copy.glsl\nshader1 = copy.glsl\n")
            subprocess.run([binary, api, SCENES / "field.png", SCENES / "vault.png", "3" if full else "1"],
                           cwd=work, env=env, check=True)
            if full:
                proof(work, args.output)


if __name__ == "__main__":
    main()
