#!/usr/bin/env python3
"""Convert a local video to Cinema's 320×240 Cinepak or experimental PNT1 AVI."""

import argparse
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def encode_pnt1(source, output, scratch, fps, filters, audio_input):
    root = Path(__file__).resolve().parents[1]
    rgb = Path(scratch) / "video.rgb"
    audio = Path(scratch) / "audio.wav"
    renderer = Path(scratch) / "palette-reference"
    ffmpeg = ["ffmpeg", "-nostdin", "-v", "error"]
    subprocess.run([
        *ffmpeg, "-i", str(source), "-map", "0:v:0", "-vf", filters,
        "-c:v", "rawvideo", "-threads:v", "1", "-pix_fmt", "rgb24", "-f", "rawvideo", rgb,
    ], check=True)
    frames = rgb.stat().st_size // (320 * 240 * 3)
    if not frames:
        raise SystemExit("input produced no video frames")
    samples = frames * 8000 // fps
    subprocess.run([
        *ffmpeg, *audio_input, "-map", "0:a:0", "-c:a", "pcm_s16le", "-ac", "1", "-ar", "8000",
        "-af", f"aresample=8000:async=1:first_pts=0,apad,atrim=end_sample={samples}", audio,
    ], check=True)
    subprocess.run([
        os.environ.get("CXX", "c++"), "-std=c++11", "-O2", "-I", root / "src",
        root / "benchmark/palette_reference.cpp", root / "src/palette_render.cpp", "-o", renderer,
    ], check=True)
    subprocess.run([
        sys.executable, root / "benchmark/encode_native.py", renderer, rgb, audio,
        output, "--fps", str(fps),
    ], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path, help="output AVI, for example Cinema.avi")
    parser.add_argument("--codec", choices=("cinepak", "pnt1"), default="cinepak")
    parser.add_argument("--fps", type=int, choices=(12, 15, 20, 25), default=12)
    options = parser.parse_args()
    if options.codec == "cinepak" and options.fps not in (12, 15):
        parser.error("Cinepak supports 12 or 15 fps in this converter")
    source = options.source.resolve()
    output = options.output.resolve()
    if not source.is_file():
        parser.error("source must be an existing local file")
    if output.suffix.lower() != ".avi" or source == output:
        parser.error("output must be a separate .avi file")
    if output.exists():
        parser.error("output already exists")

    # Use a second input for silent source clips, so the AVI always has PCM.
    result = subprocess.check_output([
        "ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries",
        "stream=index", "-of", "csv=p=0", str(source),
    ], text=True)
    audio_input = ["-i", str(source)] if result.strip() else [
        "-f", "lavfi", "-i", "anullsrc=r=8000:cl=mono",
    ]

    filters = (
        "setpts=PTS-STARTPTS,"
        f"fps={options.fps},"
        "scale=320:240:force_original_aspect_ratio=decrease:force_divisible_by=2,"
        "pad=320:240:(ow-iw)/2:(oh-ih)/2,setsar=1"
    )
    with tempfile.TemporaryDirectory(dir=output.parent) as scratch:
        video = Path(scratch) / "video.avi"
        temp = Path(scratch) / "cinema.avi"
        if options.codec == "pnt1":
            encode_pnt1(source, temp, scratch, options.fps, filters, audio_input)
            os.link(temp, output)
            return
        ffmpeg = ["ffmpeg", "-nostdin", "-v", "error"]
        subprocess.run([
            *ffmpeg, "-i", str(source), "-map", "0:v:0", "-vf", filters,
            "-c:v", "cinepak", "-threads:v", "1", "-g", str(options.fps),
            "-min_strips", "1", "-max_strips", "1", "-f", "avi", str(video),
        ], check=True)
        frames = int(subprocess.check_output([
            "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
            "stream=nb_frames", "-of", "csv=p=0", str(video),
        ], text=True).strip())
        if not frames:
            parser.error("input produced no video frames")
        samples = (frames * 8000 + options.fps - 1) // options.fps
        subprocess.run([
            *ffmpeg, "-i", str(video), *audio_input, "-map", "0:v:0", "-map", "1:a:0",
            "-c:v", "copy", "-c:a", "pcm_s16le", "-ac", "1", "-ar", "8000",
            "-af", f"aresample=8000:async=1:first_pts=0,apad,atrim=end_sample={samples}",
            "-f", "avi", str(temp),
        ], check=True)
        size = temp.stat().st_size
        with temp.open("rb") as stream:
            header = stream.read(12)
        if len(header) != 12 or header[:4] != b"RIFF" or header[8:] != b"AVI ":
            parser.error("FFmpeg did not produce an AVI file")
        riff_size = struct.unpack_from("<I", header, 4)[0]
        if size >= 2**31 or size != 8 + riff_size + (riff_size & 1):
            parser.error("output exceeds Cinema's single-RIFF AVI limit; shorten the source")
        # A hard link publishes the result atomically without replacing a file
        # that appeared while FFmpeg was writing.
        os.link(temp, output)


if __name__ == "__main__":
    main()
