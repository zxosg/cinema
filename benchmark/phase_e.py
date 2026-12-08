#!/usr/bin/env python3
"""Compare four AVI codecs with synchronized PCM and FFmpeg reference decoding."""

import argparse
import csv
import json
from pathlib import Path
import re
import statistics
import subprocess
import sys


CODECS = {
    "cinepak": ("cvid", ["-min_strips", "1", "-max_strips", "1"]),
    "msvideo1": ("MSVC", []),
    "rpza": ("azpr", []),
    "smc": ("smc ", []),
}
SMC_PALETTE = ("[0:v]split[frames][colours];[colours]palettegen[p];"
               "[frames][p]paletteuse=dither=none")


def ffmpeg(*args, verbose=False):
    result = subprocess.run(
        ["ffmpeg", "-nostdin", "-y", "-v", "info" if verbose else "error", "-filter_threads", "1",
         "-filter_complex_threads", "1", *map(str, args)],
        capture_output=True, text=True,
    )
    if result.returncode:
        raise RuntimeError(result.stderr.strip())
    return result


def raw_input(path, dimensions, fps):
    return ["-f", "rawvideo", "-pixel_format", "rgb24", "-video_size", dimensions,
            "-framerate", str(fps), "-i", path]


def encode(reference, target, codec, dimensions, fps, seconds):
    tag, settings = CODECS[codec]
    palette_filter = []
    video_map = ["-map", "0:v:0"]
    if codec == "smc":
        palette_filter = ["-filter_complex", SMC_PALETTE + "[out]"]
        video_map = ["-map", "[out]"]
    ffmpeg(*raw_input(reference, dimensions, fps),
           "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=8000",
           *palette_filter, *video_map, "-map", "1:a:0", "-t", seconds,
           "-c:v", codec, "-threads:v", 1, "-g", fps, *settings, "-vtag", tag,
           "-c:a", "pcm_s16le", target)


def probe(path):
    result = subprocess.check_output(["ffprobe", "-v", "error", "-show_streams", "-show_packets",
                                      "-of", "json", str(path)])
    return json.loads(result)


def verify_and_measure(path, reference, codec, dimensions, fps, seconds, loops):
    info = probe(path)
    video = next(stream for stream in info["streams"] if stream["codec_type"] == "video")
    audio = next(stream for stream in info["streams"] if stream["codec_type"] == "audio")
    if (video["codec_name"], video["codec_tag_string"]) != (codec, CODECS[codec][0]):
        raise ValueError(f"{path} has an unexpected AVI codec tag")
    if (audio["codec_name"], audio["sample_rate"], audio["channels"]) != ("pcm_s16le", "8000", 1):
        raise ValueError(f"{path} has an unexpected audio format")
    packets = [int(packet["size"]) for packet in info["packets"] if packet["codec_type"] == "video"]
    audio_bytes = sum(int(packet["size"]) for packet in info["packets"]
                      if packet["codec_type"] == "audio")
    if len(packets) != seconds * fps or audio_bytes != seconds * 16000:
        raise ValueError(f"{path} has unexpected video or audio duration")

    if codec == "smc":
        expected = ffmpeg(*raw_input(reference, dimensions, fps),
                          "-filter_complex", SMC_PALETTE + ",format=rgb24[out]", "-map", "[out]",
                          "-f", "hash", "-hash", "sha256", "-").stdout
        decoded = ffmpeg("-xerror", "-threads", 1, "-i", path, "-map", "0:v:0",
                         "-pix_fmt", "rgb24", "-f", "hash", "-hash", "sha256", "-").stdout
        if decoded != expected:
            raise ValueError(f"{path} did not preserve the quantized RGB frames")

    stats = ffmpeg("-xerror", "-threads", 1, "-i", path, *raw_input(reference, dimensions, fps),
                   "-filter_complex",
                   "[0:v]format=gbrp,split[d1][d2];[1:v]format=gbrp,split[r1][r2];"
                   "[d1][r1]psnr[p];[d2][r2]ssim[s]",
                   "-map", "[p]", "-map", "[s]", "-an", "-f", "null", "-", verbose=True).stderr
    psnr = float(re.search(r"average:([\d.]+|inf)", stats).group(1))
    ssim = float(re.search(r"All:([\d.]+)", stats).group(1))

    playlist = path.with_suffix(".ffconcat")
    playlist.write_text("ffconcat version 1.0\n" + f"file {path.name}\n" * loops)
    samples = []
    for _ in range(3):
        timing = ffmpeg("-benchmark", "-xerror", "-f", "concat", "-threads", 1,
                        "-i", playlist, "-map", "0:v:0", "-an", "-c:v", "wrapped_avframe",
                        "-progress", "pipe:1", "-nostats", "-f", "null", "-", verbose=True)
        measured = re.search(r"utime=([\d.]+)s stime=([\d.]+)s", timing.stderr)
        frames = int(re.findall(r"^frame=(\d+)", timing.stdout, re.M)[-1])
        if frames != len(packets) * loops:
            raise ValueError(f"{path} delivered {frames} frames in the timing run")
        samples.append(1000 * (float(measured.group(1)) + float(measured.group(2))) / frames)

    return {
        "codec": codec,
        "avi_video_tag": video["codec_tag_string"],
        "avg_video_kbps": round(8 * sum(packets) / seconds / 1000, 1),
        "peak_1s_video_kbps": round(8 * max(sum(packets[i:i + fps])
                                           for i in range(len(packets) - fps + 1)) / 1000, 1),
        "avi_mb_min": round(path.stat().st_size * 60 / seconds / 1e6, 2),
        "frames": len(packets),
        "rgb_psnr_db": round(psnr, 2),
        "rgb_ssim": round(ssim, 5),
        "host_decode_cpu_ms_frame": round(statistics.median(samples), 3),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--size", choices=("320x240", "480x360", "640x480"), default="320x240")
    parser.add_argument("--fps", nargs="+", type=int, choices=(12, 15, 20, 25), default=(12, 15))
    parser.add_argument("--seconds", type=int, default=3)
    parser.add_argument("--loops", type=int, default=24)
    args = parser.parse_args()
    if args.seconds < 1 or args.loops < 1:
        parser.error("--seconds and --loops must be positive")

    args.directory.mkdir(parents=True, exist_ok=True)
    reporter = None
    for fps in args.fps:
        for scene, generator in (("motion", "testsrc2"), ("graphics", "testsrc")):
            prefix = f"{scene}-{args.size}-{fps}fps"
            reference = args.directory / f"{prefix}.rgb"
            ffmpeg("-f", "lavfi", "-i", f"{generator}=size={args.size}:rate={fps}",
                   "-frames:v", args.seconds * fps, "-c:v", "rawvideo", "-threads:v", 1,
                   "-pix_fmt", "rgb24", "-f", "rawvideo", reference)
            for codec in CODECS:
                target = args.directory / f"{prefix}-{codec}.avi"
                encode(reference, target, codec, args.size, fps, args.seconds)
                row = {"scene": scene, "size": args.size, "fps": fps}
                row.update(verify_and_measure(target, reference, codec, args.size, fps,
                                              args.seconds, args.loops))
                if reporter is None:
                    reporter = csv.DictWriter(sys.stdout, fieldnames=row)
                    reporter.writeheader()
                reporter.writerow(row)
                sys.stdout.flush()


if __name__ == "__main__":
    main()
