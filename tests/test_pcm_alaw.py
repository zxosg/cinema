#!/usr/bin/env python3
"""Check bounds and decode every encoded PCM input value with FFmpeg."""

import os
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_avi import ROOT


class PcmAlawTest(unittest.TestCase):
    def test_bounds_and_ffmpeg_roundtrip(self):
        with tempfile.TemporaryDirectory() as work:
            runner = Path(work) / "check"
            subprocess.run([
                os.environ.get("CXX", "c++"), "-std=c++98", "-Wall", "-Wextra",
                "-Werror", "-pedantic", "-I", str(ROOT / "src"),
                str(ROOT / "src/pcm_alaw.cpp"), str(ROOT / "tests/pcm_alaw_check.cpp"),
                "-o", str(runner),
            ], check=True)
            codes = subprocess.check_output([runner])
        self.assertEqual(len(codes), 65536 + 256)
        reference = subprocess.run([
            "ffmpeg", "-nostdin", "-v", "error", "-f", "alaw", "-ar", "8000",
            "-ac", "1", "-i", "-", "-f", "s16le", "-",
        ], input=codes, stdout=subprocess.PIPE, check=True).stdout
        self.assertEqual(len(reference), 2 * len(codes))
        for index, (code, (decoded,)) in enumerate(zip(codes, struct.iter_unpack("<h", reference))):
            if index < 65536:
                original = index if index < 32768 else index - 65536
            else:
                original = (index - 65536 - 128) * 256
                self.assertEqual(code, codes[original & 65535])
            segment = ((code ^ 0x55) >> 4) & 7
            half_step = 8 if segment < 2 else 1 << (segment + 2)
            if abs(decoded - original) > half_step:
                self.fail(f"A-law quantization error: {original} -> {code:#04x} -> {decoded}")


if __name__ == "__main__":
    unittest.main()
