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
            "-Wall", "-Wextra", "-Werror", "-pedantic", "-DCINEMA_NATIVE_PROBE", "-DCINEMA_PNT4_PROBE",
            "-I", ROOT / "src", ROOT / "tests/native_tile_decode.cpp",
            ROOT / "src/avi.cpp", "-o", cls.decoder,
        ], check=True)

    def decode(self, packets, *args, four_colours=False):
        path = self.work / "native.avi"
        patterns = bytes(1280) if four_colours else b""
        path.write_bytes(make_avi(packets, bytes(2 * (len(packets) * 8000 // 15)),
                                  15, patterns, four_colours))
        return subprocess.run([self.decoder, path, *args], capture_output=True)

    def test_four_colour_tiles_and_key_comparison(self):
        frame = bytes([5, 6, 90, 255]) * (WIDTH * HEIGHT // 4)
        second = bytearray(frame)
        for row in range(4):
            second[row * WIDTH:row * WIDTH + 4] = bytes([90, 6, 5, 5])
        frames = frame + second + second
        packets = [encode_tiles(blocks, {}, True, four_colours=True)
                   for blocks in changed_tiles(frames, WIDTH, HEIGHT, 1)]
        result = self.decode(packets, "--continuous", four_colours=True)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, frames)
        self.assertEqual(result.stderr.splitlines(), [b"1 0 0", b"0 0 4", b"0 0 4"])
        self.assertEqual(self.decode(packets).returncode, 6)
        self.assertEqual(self.decode([packets[0][:-1]], four_colours=True).returncode, 6)

    def test_packet_compression_bounds_and_raw_fallback(self):
        frame = bytes([5, 6, 90, 255]) * (WIDTH * HEIGHT // 4)
        key, delta = changed_tiles(frame + frame, WIDTH, HEIGHT, 15)
        original = encode_tiles(key, {}, True, four_colours=True)
        repeated = encode_tiles(delta, {}, False, four_colours=True)
        # Skip runs use repeated 0x1f bytes. Expand via a single overlapping match.
        self.assertEqual(repeated[1:], bytes([31]) * 150)
        wrapped_key = b"\1\0\0\0" + original
        wrapped_delta = bytes([0, 150, 0, 0, 0x1f, 31, 1, 0, 125, 0x50, 31, 31, 31, 31, 31])
        path = self.work / "wrapped.avi"

        def decode(packet):
            path.write_bytes(make_avi([wrapped_key, packet], bytes(2 * (2 * 8000 // 15)),
                                      15, bytes(1280), True, packet_compression=True))
            return subprocess.run([self.decoder, path], capture_output=True)

        result = decode(wrapped_delta)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, frame + frame)
        for invalid in (
            wrapped_delta[:-1],
            wrapped_delta[:6] + b"\0" + wrapped_delta[7:],
            wrapped_delta[:1] + b"\xff\xff\xff" + wrapped_delta[4:],
        ):
            self.assertEqual(decode(invalid).returncode, 9)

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

    def test_continuous_keyframes_accumulate_only_changed_spans(self):
        first = bytearray([3]) * (WIDTH * HEIGHT)
        second = bytearray(first)
        fourth = bytearray(second)
        for row in range(4):
            start = row * WIDTH
            second[start + 4:start + 8] = bytes([7, 9, 7, 9])
            fourth[start + 4:start + 8] = bytes([7, 9, 7, 9])
            fourth[start + 12:start + 16] = bytes(range(4 * row, 4 * row + 4))
        third = bytearray(second)
        frames = bytes(first + second + third + fourth)
        dictionary = {bytes(range(16)): 0}
        packets = [encode_tiles(tiles, dictionary, True)
                   for tiles in changed_tiles(frames, WIDTH, HEIGHT, 1)]
        result = self.decode(packets, "--continuous")
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, frames)
        self.assertEqual(result.stderr.splitlines(),
                         [b"1 0 0", b"0 4 8", b"0 4 8", b"0 4 16"])

    def test_tile_hold_uses_last_emitted_reference_and_refreshes_keys(self):
        renderer = self.work / "palette-reference"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++11", "-O2",
            "-I", ROOT / "src", ROOT / "benchmark/palette_reference.cpp",
            ROOT / "src/palette_render.cpp", "-o", renderer,
        ], check=True)
        frame_size = WIDTH * HEIGHT
        values = [92, 100] + [110] * 10 + [112]
        rgb = b"".join(bytes([value]) * (3 * frame_size) for value in values)

        def render(args, source):
            output = subprocess.check_output([renderer, "--indices", "1", *args], input=source)
            return [output[i:i + frame_size] for i in range(0, len(output), frame_size)]

        ordinary = render([], rgb)
        held = render(["12", "8"], rgb)
        self.assertNotEqual(ordinary[0], ordinary[1])
        self.assertEqual(held[1], ordinary[0])
        self.assertEqual(held[2], ordinary[2])
        self.assertNotEqual(ordinary[11], ordinary[12])
        self.assertEqual(held[12], ordinary[12])

        black = bytes(3 * frame_size)
        bright_dot = bytes([30, 30, 30]) + black[3:]
        ordinary_dot = render([], black + bright_dot)
        self.assertNotEqual(*ordinary_dot)
        self.assertEqual(render(["12", "8"], black + bright_dot), ordinary_dot)
