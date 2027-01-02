"""Check the packaged Python boundary with no game data. Run after mergeDebugPythonSources."""
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace

modules = Path(__file__).resolve().parents[1] / "app/build/python/sources/debug"
# A subsequent gate build packages this same staging tree. Keep the
# compiler probe from adding host __pycache__ entries to app.imy.
sys.dont_write_bytecode = True
sys.path.insert(0, str(modules))
import prepare_game
import util
from PIL import Image
import yaml

assert Image.open(modules / "3x5_font.png").width > 0
assert yaml.safe_load("stage: test")["stage"] == "test"
cwd = Path.cwd()
with TemporaryDirectory() as private:
    root = Path(private)
    for attempt in range(2):
        stage = root / str(attempt)
        stage.mkdir()
        (stage / "input.sfc").write_bytes(bytes(1024 * 1024))
        try:
            prepare_game.prepare(stage, SimpleNamespace(isInterrupted=lambda: False))
        except Exception as error:
            assert "not supported" in str(error), type(error)
        else:
            raise AssertionError("accepted synthetic input")
        assert Path.cwd() == cwd and sys.modules["util"] is util
        assert not (stage / "zelda3_assets.dat").exists()
        assert (stage / "assets/palette_usage.bin").read_bytes() == (modules / "palette_usage.bin").read_bytes()
    # Exercise both compiler module graphs without entering the extraction path.
    util.ROM = None
    import extract_resources
    import compile_resources
    assert callable(extract_resources.main) and callable(compile_resources.main)
print("PASS packaged compiler imports, revision rejection, retry and working directory restoration")
