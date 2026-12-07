#!/usr/bin/env python3
"""Compare streaming RGB24 output with FFmpeg and exercise manual edge cases."""

import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

from test_avi import ROOT


def segment(kind, payload):
    return bytes([kind]) + (4 + len(payload)).to_bytes(3, "big") + payload


def strip(width, bottom, chunks, kind=0x10):
    positions = struct.pack(">HHHH", 0, 0, bottom, width)
    return segment(kind, positions + b"".join(chunks))


def frame(width, height, strips, flags=0):
    return segment(flags, struct.pack(">HHH", width, height, len(strips)) + b"".join(strips))


def wire(packets):
    return b"".join(struct.pack(">I", len(packet)) + packet for packet in packets)


def quantize(rgb):
    palette = bytes((i ^ (i >> 4) ^ (i >> 8)) & 255 for i in range(4096))
    return bytes(
        palette[((red & 240) << 4) | (green & 240) | (blue >> 4)]
        for red, green, blue in zip(rgb[0::3], rgb[1::3], rgb[2::3])
    )


class CinepakTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.work = Path(temp.name)
        cls.decoder = cls.work / "cinepak-decode"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++98", "-Wall", "-Wextra",
            "-Werror", "-pedantic", "-I", str(ROOT / "src"),
            str(ROOT / "src/cinepak.cpp"), str(ROOT / "src/palette_render.cpp"), str(ROOT / "tests/cinepak_decode.cpp"),
            "-o", str(cls.decoder),
        ], check=True)

    def decode(self, width, height, packets, status=0, indexed=False):
        path = self.work / "packets.bin"
        path.write_bytes(wire(packets))
        command = [self.decoder, str(width), str(height), path]
        if indexed:
            command.append("indexed")
        process = subprocess.run(command, capture_output=True)
        self.assertEqual(process.returncode, status, process.stderr)
        return process.stdout

    def test_damage_survives_skipped_presentations(self):
        checker = self.work / "cinepak-damage-check"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++98", "-Wall", "-Wextra",
            "-Werror", "-pedantic", "-I", str(ROOT / "src"),
            str(ROOT / "src/cinepak.cpp"), str(ROOT / "src/palette_render.cpp"), str(ROOT / "tests/cinepak_damage_check.cpp"),
            "-o", str(checker),
        ], check=True)
        subprocess.run([checker], check=True)

    def test_ffmpeg_reference(self):
        for rate, strips in [(12, 1), (15, 4)]:
            with self.subTest(rate=rate, strips=strips):
                path = self.work / f"cinepak-{rate}-{strips}.avi"
                subprocess.run([
                    "ffmpeg", "-nostdin", "-v", "error", "-y",
                    "-f", "lavfi", "-i", f"testsrc=size=320x240:rate={rate}",
                    "-f", "lavfi", "-i", "sine=frequency=400:sample_rate=8000",
                    "-t", "1.1", "-c:v", "cinepak", "-threads:v", "1", "-g", "8",
                    "-min_strips", str(strips), "-max_strips", str(strips),
                    "-c:a", "pcm_s16le", str(path),
                ], check=True)
                probe = json.loads(subprocess.check_output([
                    "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_packets",
                    "-show_entries", "packet=pos,size,flags", "-of", "json", str(path),
                ]))
                container = path.read_bytes()
                packets = [
                    container[int(entry["pos"]):int(entry["pos"]) + int(entry["size"])]
                    for entry in probe["packets"]
                ]
                self.assertTrue(any("K" not in entry["flags"] for entry in probe["packets"]))
                self.assertTrue(all(int.from_bytes(pkt[8:10], "big") == strips for pkt in packets))
                expected = subprocess.check_output([
                    "ffmpeg", "-nostdin", "-v", "error", "-i", str(path), "-map", "0:v",
                    "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "rgb24", "-",
                ])
                actual = self.decode(320, 240, packets)
                self.assertTrue(expected)
                self.assertEqual(len(actual), len(expected))
                if actual != expected:
                    difference = next(i for i, (a, b) in enumerate(zip(actual, expected)) if a != b)
                    self.fail(f"RGB24 mismatch at byte {difference}: {actual[difference]} != {expected[difference]}")

                indexed = self.decode(320, 240, packets, indexed=True)
                self.assertEqual(indexed, quantize(expected))

    def test_selective_gray_skip_and_inheritance(self):
        v1 = segment(0x26, bytes([10, 20, 30, 40]))
        key = frame(8, 8, [
            strip(8, 4, [v1, segment(0x32, b"\0\0")]),
            strip(8, 4, [segment(0x32, b"\0\0")]),
        ])
        update = segment(0x27, bytes.fromhex("80000000") + bytes([50, 60, 70, 80]))
        # First block unchanged. Second block uses the new V1 vector.
        mixed = segment(0x31, bytes.fromhex("40000000") + b"\0")
        skip_both = segment(0x31, bytes(4))
        delta = frame(8, 8, [
            strip(8, 4, [update, mixed], kind=0x11),
            strip(8, 4, [skip_both], kind=0x11),
        ], flags=1)

        def rows(left, right):
            return b"".join(
                bytes([value]) * 3
                for i in (0, 0, 2, 2)
                for value in (left[i], left[i], left[i + 1], left[i + 1],
                              right[i], right[i], right[i + 1], right[i + 1])
            )

        original = [10, 20, 30, 40]
        new = [50, 60, 70, 80]
        unchanged = rows(original, original)
        updated = rows(original, new) + unchanged
        expected = unchanged * 2 + updated * 2
        self.assertEqual(self.decode(8, 8, [key, delta, b""]), expected)
        self.assertEqual(self.decode(8, 8, [key, delta, b""], indexed=True), quantize(expected))

    def test_rejects_bad_sizes_and_uninitialized_blocks(self):
        good_book = segment(0x22, bytes([10, 20, 30, 40, 0, 0]))
        good_vectors = segment(0x32, b"\0")
        good = frame(4, 4, [strip(4, 4, [good_book, good_vectors])])
        for length in range(1, len(good)):
            with self.subTest(length=length):
                self.decode(4, 4, [good[:length]], status=1)
        self.decode(4, 4, [frame(4, 4, [strip(4, 4, [good_vectors])])], status=1)
        self.decode(4, 4, [frame(4, 4, [
            strip(4, 4, [good_book, segment(0x31, bytes(4))]),
        ])], status=1)
        self.decode(4, 4, [good, frame(4, 4, [
            strip(4, 4, [segment(0x23, bytes.fromhex("80000000") + bytes(5)), good_vectors]),
        ])], status=1)
        bad_strip = bytearray(good)
        bad_strip[11:14] = b"\xff\xff\xff"
        self.decode(4, 4, [bad_strip], status=1)
        self.decode(4, 4, [good, frame(4, 4, [strip(8, 4, [good_vectors])])], status=2)


if __name__ == "__main__":
    unittest.main()
