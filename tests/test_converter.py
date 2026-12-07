#!/usr/bin/env python3
"""Check that converted AVI clips get exactly the required PCM duration."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_avi import ROOT


class ConverterTest(unittest.TestCase):
    def test_video_with_and_without_audio(self):
        cases = [("cinepak", False, 15), ("cinepak", True, 12),
                 ("pnt1", False, 25), ("pnt1", True, 15)]
        for codec, with_audio, fps in cases:
            with self.subTest(codec=codec, with_audio=with_audio), tempfile.TemporaryDirectory() as scratch:
                source = Path(scratch) / "source.mkv"
                output = Path(scratch) / "cinema.avi"
                audio = [
                    "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=0.4",
                ] if with_audio else []
                subprocess.run([
                    "ffmpeg", "-nostdin", "-v", "error", "-f", "lavfi", "-i",
                    "testsrc2=size=480x270:rate=20:duration=1", *audio,
                    "-c:v", "mpeg4", str(source),
                ], check=True)
                subprocess.run([
                    sys.executable, str(ROOT / "tools/convert.py"),
                    "--codec", codec, "--fps", str(fps), str(source), str(output),
                ], check=True)
                streams = json.loads(subprocess.check_output([
                    "ffprobe", "-v", "error", "-show_streams", "-of", "json", str(output),
                ]))["streams"]
                video, sound = streams
                self.assertEqual((video["codec_tag_string"], video["width"], video["height"]),
                                 ("cvid" if codec == "cinepak" else "PNT1", 320, 240))
                self.assertEqual(video["r_frame_rate"], f"{fps}/1")
                self.assertEqual(int(video["nb_frames"]), fps)
                self.assertEqual((sound["codec_name"], sound["sample_rate"], sound["channels"]),
                                 ("pcm_s16le", "8000", 1))
                self.assertEqual(int(sound["nb_frames"]), 8000)
                pcm = subprocess.check_output([
                    "ffmpeg", "-nostdin", "-v", "error", "-i", str(output),
                    "-map", "0:a:0", "-f", "s16le", "-",
                ])
                self.assertEqual(len(pcm), 16000)
                self.assertEqual(any(pcm[:6400]), with_audio)
                self.assertFalse(any(pcm[-1600:]))


if __name__ == "__main__":
    unittest.main()
