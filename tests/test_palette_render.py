import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class PaletteRenderTest(unittest.TestCase):
    def test_bayer_reconstruction_and_skips(self):
        root = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / "palette-render"
            subprocess.run([
                os.environ.get("CXX", "c++"), "-std=c++98", "-O2",
                "-Wall", "-Wextra", "-Werror", "-pedantic", "-I", str(root / "src"),
                str(root / "tests/palette_render_check.cpp"), str(root / "src/cinepak.cpp"),
                str(root / "src/palette_render.cpp"), "-o", str(exe),
            ], check=True)
            subprocess.run([exe], check=True)
