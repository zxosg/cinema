#!/usr/bin/env python3
"""Check audio-master video deadlines and late-frame decisions."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_avi import ROOT


class PlaybackClockTest(unittest.TestCase):
    def test_deadlines_and_late_frame_policy(self):
        with tempfile.TemporaryDirectory() as work:
            runner = Path(work) / "clock-check"
            subprocess.run([
                os.environ.get("CXX", "c++"), "-std=c++98", "-Wall", "-Wextra",
                "-Werror", "-pedantic", "-I", str(ROOT / "src"),
                str(ROOT / "src/playback_clock.cpp"), str(ROOT / "tests/playback_clock_check.cpp"),
                "-o", str(runner),
            ], check=True)
            subprocess.run([runner], check=True)


if __name__ == "__main__":
    unittest.main()
