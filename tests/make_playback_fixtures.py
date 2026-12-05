#!/usr/bin/env python3
"""Generate two Cinepak/PCM AVI clips for the netBook playback check."""

import argparse
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--seconds", type=int, default=12)
    options = parser.parse_args()
    if options.seconds <= 0:
        parser.error("--seconds must be positive")
    directory = options.directory
    directory.mkdir(parents=True, exist_ok=True)
    for fps in (12, 15):
        flash = "drawbox=x=0:y=0:w=96:h=72:color=white:t=fill:enable='lt(mod(t,2),0.25)'"
        tone = r"aevalsrc=0.25*sin(2*PI*440*t)*lt(mod(t\,2)\,0.25):s=8000"
        subprocess.run([
            "ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i",
            f"testsrc2=size=320x240:rate={fps}", "-f", "lavfi", "-i", tone,
            "-t", str(options.seconds), "-vf", flash, "-c:v", "cinepak", "-threads:v", "1",
            "-g", str(fps), "-min_strips", "1", "-max_strips", "1",
            "-c:a", "pcm_s16le", str(directory / f"Cinema-{fps}fps.avi"),
        ], check=True)


if __name__ == "__main__":
    main()
