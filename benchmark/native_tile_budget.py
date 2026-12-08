#!/usr/bin/env python3
"""Estimate display-ready 4x4 tile payloads for a 320x240 RGB24 clip."""

import argparse
from collections import Counter
import itertools
from pathlib import Path
import subprocess


def tiles(pixels, width, height):
    for y in range(0, height, 4):
        for x in range(0, width, 4):
            start = y * width + x
            yield b"".join(pixels[row:row + 4]
                           for row in range(start, start + 4 * width, width))


def changed_tiles(pixels, width, height, fps):
    frame_bytes = width * height
    previous = None
    for frame, offset in enumerate(range(0, len(pixels), frame_bytes)):
        current = list(tiles(memoryview(pixels)[offset:offset + frame_bytes], width, height))
        if previous is None or frame % fps == 0:
            yield current
        else:
            yield [block if block != old else None for block, old in zip(current, previous)]
        previous = current


def classify(block, dictionary, four_colours=False):
    if block is None:
        return "skip", 0
    colours = len(set(block))
    if colours == 1:
        return "solid", block[0]
    if block in dictionary:
        return "dictionary", 0
    if four_colours and colours in (3, 4):
        return "four-colour", 0
    return ("mask" if colours == 2 else "literal"), 0


def payload_size(blocks, dictionary):
    cost = {"skip": 0, "solid": 0, "dictionary": 1, "mask": 4, "literal": 16}
    size = 0
    for (mode, _), group in itertools.groupby(classify(block, dictionary) for block in blocks):
        length = sum(1 for _ in group)
        # One byte per command with either a 5-bit or 6-bit run length.
        run = 32 if dictionary else 64
        commands = (length + run - 1) // run
        size += commands * (2 if mode == "solid" else 1) + length * cost[mode]
    return size


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("renderer", type=Path, help="compiled palette_reference executable")
    parser.add_argument("source", type=Path, help="320x240 RGB24 source at the selected frame rate")
    parser.add_argument("--fps", type=int, default=15)
    args = parser.parse_args()
    if args.fps < 1:
        parser.error("--fps must be positive")

    print("scale,dictionary_entries,frames,video_kbps,peak_1s_video_kbps")
    for scale in (1, 2):
        with args.source.open("rb") as source:
            pixels = subprocess.check_output(
                [str(args.renderer.resolve()), "--indices", str(scale)], stdin=source)
        frames = list(changed_tiles(pixels, 320 * scale, 240 * scale, args.fps))
        if len(frames) < args.fps:
            parser.error("at least one second of input is required")
        counts = Counter(block for frame in frames for block in frame
                         if block is not None and len(set(block)) > 1)
        dictionary = {block for block, count in counts.most_common(256) if count > 1}
        for entries in (set(), dictionary):
            sizes = [payload_size(frame, entries) for frame in frames]
            sizes[0] += 16 * len(entries)
            average = 8 * sum(sizes) * args.fps / len(sizes) / 1000
            peak = 8 * max(sum(sizes[i:i + args.fps])
                           for i in range(len(sizes) - args.fps + 1)) / 1000
            print(f"{scale},{len(entries)},{len(sizes)},{average:.1f},{peak:.1f}")


if __name__ == "__main__":
    main()
