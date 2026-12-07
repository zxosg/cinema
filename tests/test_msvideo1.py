import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest


def chunk(tag, payload):
    return tag + struct.pack("<I", len(payload)) + payload + (b"\0" if len(payload) & 1 else b"")


def words(*values):
    return struct.pack("<" + "H" * len(values), *values)


def stream_header(kind, handler, scale, rate, length, sample_size, width=0, height=0):
    return struct.pack("<4s4sIHHIIIIIIIIhhhh", kind, handler, 0, 0, 0, 0,
                       scale, rate, 0, length, 2048, 0, sample_size,
                       0, 0, width, height)


def fixture(tag, bits, packets, palette=b""):
    frames = sum(kind == b"00dc" for kind, _ in packets)
    main = struct.pack("<14I", 83333, 100000, 0, 0, frames, 0, 2, 2048, 8, 8, 0, 0, 0, 0)
    bitmap = struct.pack("<IiiHH4sIiiII", 40, 8, 8, 1, bits, tag, 0, 0, 0, 0, 0)
    video = chunk(b"strh", stream_header(b"vids", tag, 1, 12, frames, 0, 8, 8))
    audio = chunk(b"strh", stream_header(b"auds", bytes(4), 2, 16000, 800, 2))
    pcm = struct.pack("<HHIIHH", 1, 1, 8000, 16000, 2, 16)
    headers = chunk(b"avih", main)
    headers += chunk(b"LIST", b"strl" + video + chunk(b"strf", bitmap + palette))
    headers += chunk(b"LIST", b"strl" + audio + chunk(b"strf", pcm))
    media = b"".join(chunk(kind, frame) for kind, frame in packets)
    media += chunk(b"01wb", bytes(1600))
    return chunk(b"RIFF", b"AVI " + chunk(b"LIST", b"hdrl" + headers) + chunk(b"LIST", b"movi" + media))


class MsVideo1Test(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temporary = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temporary.cleanup)
        cls.work = Path(temporary.name)
        cls.executable = cls.work / "decode"
        root = Path(__file__).resolve().parents[1]
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++98", "-O2",
            "-Wall", "-Wextra", "-Werror", "-pedantic", "-I", str(root / "src"),
            str(root / "tests/msvideo1_decode.cpp"),
            *(str(root / "src" / name) for name in ("avi.cpp", "msvideo1.cpp", "palette_render.cpp")),
            "-o", str(cls.executable),
        ], check=True)

    def compare(self, path, frame_count, width=8, height=8):
        decoded = subprocess.check_output([self.executable, path])
        expected = subprocess.check_output([
            "ffmpeg", "-nostdin", "-v", "error", "-i", path, "-map", "0:v",
            "-pix_fmt", "rgb24", "-f", "rawvideo", "-",
        ])
        self.assertEqual(len(decoded), frame_count * width * height * 3)
        self.assertEqual(decoded, expected)

    def test_indexed_blocks_palette_change_and_skip(self):
        palette = b"".join(bytes((i, (3 * i) % 256, (7 * i) % 256, 0)) for i in range(256))
        picture = bytes((7, 0x80, 0x55, 0x55, 3, 5, 0xaa, 0x9a,
                         1, 2, 3, 4, 5, 6, 7, 8, 8, 0x80, 0, 0))
        update = bytes((7, 1, 0, 0, 20, 200, 80, 0))
        path = self.work / "indexed.avi"
        path.write_bytes(fixture(b"MSVC", 8, [(b"00dc", picture), (b"00pc", update),
                                              (b"00dc", bytes((4, 0x84)))], palette))
        # Header inspection must work without reading the full palette.
        subprocess.run([self.executable, path, "header-only"], check=True)
        self.compare(path, 2)

    def test_rgb555_blocks_and_skip(self):
        picture = words(0xfc00, 0x5555, 0x03e0, 0x001f, 0x2aae,
                        0x83ff, 0x7fff, 0, 0x0123, 0x6123, 0x4367, 0x68af, 0x514f,
                        0x83e0, 0)
        path = self.work / "rgb555.avi"
        path.write_bytes(fixture(b"CRAM", 16, [(b"00dc", picture),
                                               (b"00dc", words(0x8403, 0x9234, 0))]))
        self.compare(path, 2)

    def test_ffmpeg_encoded_motion(self):
        path = self.work / "motion.avi"
        subprocess.run([
            "ffmpeg", "-nostdin", "-v", "error", "-y",
            "-f", "lavfi", "-i", "testsrc2=size=320x240:rate=12",
            "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=8000",
            "-t", "1", "-c:v", "msvideo1", "-threads:v", "1", "-c:a", "pcm_s16le", path,
        ], check=True)
        self.compare(path, 12, 320, 240)

    def test_truncated_block_is_rejected(self):
        path = self.work / "truncated.avi"
        path.write_bytes(fixture(b"CRAM", 16, [(b"00dc", words(0x5555, 0xffff))]))
        result = subprocess.run([self.executable, path], capture_output=True)
        self.assertEqual(result.returncode, 5)
        self.assertEqual(result.stdout, b"")
