"""In-process adapter for the same two phases as assets/restool.py -e."""

from contextlib import redirect_stderr, redirect_stdout
import gc
import os
from pathlib import Path
import shutil
import sys
from types import SimpleNamespace


# These modules hold global state, including an input buffer and cached records.
# Every retry must see fresh modules, even after a failed first attempt.
_MODULES = ("util", "tables", "sprite_sheet_info", "sprite_sheets", "text_compression",
            "extract_music", "compile_music", "extract_resources", "compile_resources")


def prepare(directory, worker):
    root = Path(directory).resolve()
    source = Path(__file__).resolve().parent
    assets = root / "assets"
    (assets / "sprites").mkdir(parents=True)
    (root / "other").mkdir()
    shutil.copyfile(source / "palette_usage.bin", assets / "palette_usage.bin")
    shutil.copyfile(source / "3x5_font.png", root / "other" / "3x5_font.png")
    # GameImport serializes jobs in the launcher process. SDL has its own process.
    previous = Path.cwd()
    saved = {key: sys.modules.pop(key) for key in _MODULES if key in sys.modules}
    try:
        os.chdir(assets)
        # Desktop tools can print details of the input. Keep them out of logcat.
        with open(os.devnull, "w") as sink, redirect_stdout(sink), redirect_stderr(sink):
            _run(root / "input.sfc", worker)
    finally:
        os.chdir(previous)
        for key in _MODULES:
            sys.modules.pop(key, None)
        sys.modules.update(saved)
        gc.collect()


def _run(source, worker):
    import util
    util.load_rom(str(source))  # Repeat the desktop revision check on the staged bytes.
    if worker.isInterrupted():
        return
    import extract_resources
    extract_resources.main()
    if worker.isInterrupted():
        return
    import compile_resources
    compile_resources.main(SimpleNamespace(sprites_from_png=False, languages=None,
                                           print_assets_header=False))
