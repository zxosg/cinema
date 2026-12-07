import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "benchmark"))
from encode_native import HEIGHT, WIDTH, encode_tiles, make_avi
from native_tile_budget import changed_tiles


class NativeTileTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temporary = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temporary.cleanup)
        cls.work = Path(temporary.name)
        cls.decoder = cls.work / "decode"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++98", "-O2",
            "-Wall", "-Wextra", "-Werror", "-pedantic", "-DCINEMA_NATIVE_PROBE",
            "-I", ROOT / "src", ROOT / "tests/native_tile_decode.cpp",
            ROOT / "src/avi.cpp", "-o", cls.decoder,
        ], check=True)

    def decode(self, packets):
        path = self.work / "native.avi"
        path.write_bytes(make_avi(packets, bytes(2 * (len(packets) * 8000 // 15)), 15))
        return subprocess.run([self.decoder, path], capture_output=True)

    def test_solid_literal_dictionary_mask_and_skip(self):
        def place(frame, x, y, tile):
            for row in range(4):
                start = (y + row) * WIDTH + x
                frame[start:start + 4] = tile[4 * row:4 * row + 4]

        first = bytearray([3]) * (WIDTH * HEIGHT)
        varied = bytes(range(16))
        place(first, 4, 0, varied)
        place(first, 8, 0, bytes(range(16, 32)))
        place(first, 316, 236, bytes([10, 11]) * 8)
        second = bytearray(first)
        place(second, 4, 0, bytes([17]) * 16)
        frames = bytes(first + second)
        dictionary = {varied: 0}
        key, delta = changed_tiles(frames, WIDTH, HEIGHT, 15)
        result = self.decode([encode_tiles(key, dictionary, True),
                              encode_tiles(delta, dictionary, False)])
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, frames)

    def test_invalid_key_and_packet_bounds(self):
        header = bytes([1]) + bytes(4096)
        for packet in (bytes([0, 0]), header + bytes([0]),
                       header + bytes([0xe0]), header + bytes([0x40, 1, 2])):
            with self.subTest(packet_end=packet[-3:]):
                result = self.decode([packet])
                self.assertEqual(result.returncode, 6)
                self.assertEqual(result.stdout, b"")
