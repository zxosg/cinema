#!/usr/bin/env python3
"""Build the portable parser and compare its AVI packet boundaries with ffprobe."""

import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def chunks(data, start, end):
    while start < end:
        size = u32(data, start + 4)
        yield start, data[start:start + 4], size
        start += 8 + size + (size & 1)


def chunk(tag, payload):
    return tag + struct.pack("<I", len(payload)) + payload + bytes(len(payload) & 1)


class AviTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.work = Path(temp.name)
        cls.inspector = cls.work / "avi-inspect"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++98", "-Wall", "-Wextra",
            "-Werror", "-pedantic", "-I", str(ROOT / "src"),
            str(ROOT / "src/avi.cpp"), str(ROOT / "tests/avi_inspect.cpp"),
            "-o", str(cls.inspector),
        ], check=True)

    def fixture(self, bits=16, audio_first=False):
        path = self.work / f"cinepak-{bits}-{audio_first}.avi"
        if not path.exists():
            maps = ["-map", "1:a", "-map", "0:v"] if audio_first else [
                "-map", "0:v", "-map", "1:a",
            ]
            subprocess.run([
                "ffmpeg", "-nostdin", "-v", "error", "-y",
                "-f", "lavfi", "-i", "testsrc=size=320x240:rate=15",
                "-f", "lavfi", "-i", "sine=frequency=400:sample_rate=8000",
                *maps, "-t", "1", "-c:v", "cinepak", "-threads:v", "1",
                "-c:a", "pcm_s16le" if bits == 16 else "pcm_u8", str(path),
            ], check=True)
        return path

    def inspect(self, data, status, *args):
        path = self.work / "input.avi"
        path.write_bytes(data)
        process = subprocess.run([self.inspector, path, *args], capture_output=True, text=True)
        self.assertEqual(process.returncode, status, process.stderr)
        return process.stdout.splitlines()

    def test_ffprobe_reference(self):
        for bits, audio_first in [(16, False), (8, True)]:
            with self.subTest(bits=bits, audio_first=audio_first):
                path = self.fixture(bits, audio_first)
                probe = json.loads(subprocess.check_output([
                    "ffprobe", "-v", "error", "-show_streams", "-show_packets",
                    "-of", "json", str(path),
                ]))
                video = next(s for s in probe["streams"] if s["codec_type"] == "video")
                audio = next(s for s in probe["streams"] if s["codec_type"] == "audio")
                rows = self.inspect(path.read_bytes(), 0)
                width, height, rate, scale, hz, sample_bits, align, frames = map(int, rows[0].split())
                self.assertEqual(frames, int(video["nb_frames"]))
                ref_rate, ref_scale = map(int, video["r_frame_rate"].split("/"))
                self.assertEqual((width, height), (video["width"], video["height"]))
                self.assertEqual(rate * ref_scale, ref_rate * scale)
                self.assertEqual((hz, sample_bits, align), (int(audio["sample_rate"]), bits, bits // 8))
                expected = [
                    f'{packet["codec_type"][0]} {packet["pos"]} {packet["size"]}'
                    for packet in probe["packets"]
                ]
                self.assertEqual(rows[1:], expected)

    def test_odd_padding_and_record_list(self):
        original = self.fixture().read_bytes()
        movi, _, size = next(
            c for c in chunks(original, 12, len(original))
            if c[1] == b"LIST" and original[c[0] + 8:c[0] + 12] == b"movi"
        )
        media = original[movi + 12:movi + 8 + size]
        record = chunk(b"LIST", b"rec " + chunk(b"JUNK", b"x") + media)
        rebuilt = chunk(b"RIFF", original[8:movi] + chunk(b"LIST", b"movi" + record))
        direct = self.inspect(original, 0)
        nested = self.inspect(rebuilt, 0)
        self.assertEqual(direct[0], nested[0])
        self.assertEqual(
            [row.split()[::2] for row in direct[1:]], [row.split()[::2] for row in nested[1:]]
        )

    def test_rejects_malformed_and_unsupported_files(self):
        original = self.fixture().read_bytes()
        self.inspect(original[:-1], 2)
        self.inspect(original, 4, "0")
        self.inspect(original + chunk(b"RIFF", b"AVIX"), 3)
        movi, _, _ = next(
            c for c in chunks(original, 12, len(original))
            if c[1] == b"LIST" and original[c[0] + 8:c[0] + 12] == b"movi"
        )
        self.inspect(original, 4, str(movi + 12))
        damaged = bytearray(original)
        struct.pack_into("<I", damaged, movi + 16, 0xffffffff)
        self.inspect(damaged, 2)

        record = chunk(b"LIST", b"rec ")
        for _ in range(8):
            record = chunk(b"LIST", b"rec " + record)
        self.inspect(chunk(b"RIFF", original[8:movi] + chunk(b"LIST", b"movi" + record)), 3)


if __name__ == "__main__":
    unittest.main()
