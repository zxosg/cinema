#!/usr/bin/env python3
"""Check exact indexed scaling, including the native packed pixel pairs."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_avi import ROOT


class IndexedScaleTest(unittest.TestCase):
    def test_scaling_rows(self):
        with tempfile.TemporaryDirectory() as work:
            runner = Path(work) / "scale-check"
            subprocess.run([
                os.environ.get("CXX", "c++"), "-std=c++98", "-Wall", "-Wextra",
                "-Werror", "-pedantic", "-I", str(ROOT / "src/epoc"),
                str(ROOT / "tests/indexed_scale_check.cpp"), "-o", str(runner),
            ], check=True)
            subprocess.run([runner], check=True)


if __name__ == "__main__":
    unittest.main()
