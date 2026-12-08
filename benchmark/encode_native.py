#!/usr/bin/env python3
"""Encode the experimental PNT1 AVI profile from a 320x240 RGB24 clip."""

import argparse
from collections import Counter
import itertools
from pathlib import Path
import struct
import subprocess
import tempfile

from native_tile_budget import changed_tiles, classify

WIDTH = 320
HEIGHT = 240
SAMPLE_RATE = 8000
FOURCC = b"PNT1"
MODES = {"skip": 0, "solid": 1, "literal": 2, "mask": 3, "dictionary": 4, "four-colour": 5}


def encode_tiles(blocks, dictionary, key, four_colours=False):
    packet = bytearray((int(key),))
    if key:
        packet.extend(b"".join(dictionary).ljust(4096, b"\0"))
    for (mode, value), group in itertools.groupby(
        blocks, lambda tile: classify(tile, dictionary, four_colours)
    ):
        while run := list(itertools.islice(group, 32)):
            packet.append((MODES[mode] << 5) | (len(run) - 1))
            if mode == "solid":
                packet.append(value)
            elif mode == "literal":
                packet.extend(b"".join(run))
            elif mode == "mask":
                for tile in run:
                    first, second = sorted(set(tile))
                    mask = sum((pixel == second) << i for i, pixel in enumerate(tile))
                    packet.extend(struct.pack("<BBH", first, second, mask))
            elif mode == "dictionary":
                packet.extend(dictionary[tile] for tile in run)
            elif mode == "four-colour":
                for tile in run:
                    colours = sorted(set(tile))
                    selectors = {colour: i for i, colour in enumerate(colours)}
                    packet.extend(bytes(colours).ljust(4, bytes(colours[:1])))
                    packed = sum(selectors[pixel] << (2 * i) for i, pixel in enumerate(tile))
                    packet.extend(struct.pack("<I", packed))
    return bytes(packet)


def chunk(tag, payload):
    return tag + struct.pack("<I", len(payload)) + payload + (b"\0" if len(payload) & 1 else b"")


def stream_header(kind, handler, scale, rate, length, buffer, sample_size, width=0, height=0):
    return struct.pack("<4s4sIHHIIIIIIIIhhhh", kind, handler, 0, 0, 0, 0,
                       scale, rate, 0, length, buffer, 0xFFFFFFFF, sample_size,
                       0, 0, width, height)


def make_avi(packets, pcm, fps, patterns=b"", four_colours=False, *, packet_compression=False):
    frame_count = len(packets)
    sample_count = frame_count * SAMPLE_RATE // fps
    if len(pcm) != 2 * sample_count:
        raise ValueError(f"expected {sample_count} PCM samples, got {len(pcm) // 2}")

    largest = max(map(len, packets))
    audio_buffer = 2 * ((SAMPLE_RATE + fps - 1) // fps)
    main = struct.pack("<14I", round(1_000_000 / fps), 0, 0, 0x110, frame_count, 0,
                       2, max(largest, audio_buffer), WIDTH, HEIGHT, 0, 0, 0, 0)
    if patterns and len(patterns) != 256 * 5:
        raise ValueError("invalid display pattern table")
    if four_colours and not patterns:
        raise ValueError("four-colour tiles require display patterns")
    if packet_compression and not four_colours:
        raise ValueError("packet compression requires four-colour tiles")
    fourcc = b"PNT4" if packet_compression else b"PNT3" if four_colours else b"PNT2" if patterns else FOURCC
    video = stream_header(b"vids", fourcc, 1, fps, frame_count, largest, 0, WIDTH, HEIGHT)
    audio = stream_header(b"auds", bytes(4), 2, SAMPLE_RATE * 2, sample_count, audio_buffer, 2)
    bitmap = struct.pack("<IiiHH4sIiiII", 40, WIDTH, HEIGHT, 1, 8, fourcc, largest, 0, 0, 0, 0)
    wave = struct.pack("<HHIIHH", 1, 1, SAMPLE_RATE, SAMPLE_RATE * 2, 2, 16)
    headers = chunk(b"avih", main)
    headers += chunk(b"LIST", b"strl" + chunk(b"strh", video) + chunk(b"strf", bitmap + patterns))
    headers += chunk(b"LIST", b"strl" + chunk(b"strh", audio) + chunk(b"strf", wave))

    media = bytearray(b"movi")
    index = bytearray()
    for i, frame in enumerate(packets):
        start = 2 * (i * SAMPLE_RATE // fps)
        end = 2 * ((i + 1) * SAMPLE_RATE // fps)
        for tag, payload, flags in ((b"00dc", frame, 0x10 if frame[0] else 0),
                                    (b"01wb", pcm[start:end], 0x10)):
            index.extend(struct.pack("<4sIII", tag, flags, len(media), len(payload)))
            media.extend(chunk(tag, payload))
    return chunk(b"RIFF", b"AVI " + chunk(b"LIST", b"hdrl" + headers) +
                 chunk(b"LIST", media) + chunk(b"idx1", index))


def encode_groups(frames, fps, four_colours=False):
    for start in range(0, len(frames), fps):
        group = frames[start:start + fps]
        # Rank a dictionary hit against the tile's smallest literal representation.
        savings = Counter()
        for blocks in group:
            for tile in blocks:
                if tile is not None:
                    colours = len(set(tile))
                    if colours > 1:
                        savings[tile] += 3 if colours == 2 else (
                            7 if four_colours and colours in (3, 4) else 15
                        )
        dictionary = {tile: i for i, (tile, _) in enumerate(savings.most_common(256))}
        yield from (encode_tiles(blocks, dictionary, i == 0, four_colours)
                    for i, blocks in enumerate(group))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("renderer", type=Path, help="compiled palette_reference executable")
    parser.add_argument("source", type=Path, help="320x240 RGB24 source")
    parser.add_argument("audio", type=Path, help="source with matching 8 kHz mono PCM")
    parser.add_argument("output", type=Path)
    parser.add_argument("--fps", type=int, choices=(12, 15, 20, 25), default=15)
    parser.add_argument("--tile-hold", type=int, choices=range(13), default=0,
                        help="retain near-unchanged RGB tiles within this RMS tolerance (default 0)")
    parser.add_argument("--display-palette", type=Path, help="256 RGB24 colours for display dithering")
    parser.add_argument("--four-colour-tiles", action="store_true", help="write packed PNT3 tiles")
    args = parser.parse_args()
    if args.four_colour_tiles and not args.display_palette:
        parser.error("--four-colour-tiles requires --display-palette")
    render = [str(args.renderer.resolve()), "--indices", "1"]
    patterns = b""
    with tempfile.TemporaryDirectory() as scratch, args.source.open("rb") as source:
        table = Path(scratch) / "patterns.bin"
        if args.display_palette:
            render = [render[0], "--patterns", str(args.display_palette), str(table)]
        if args.display_palette or args.tile_hold:
            render.extend((str(args.fps), str(args.tile_hold)))
        pixels = subprocess.check_output(render, stdin=source)
        if args.display_palette:
            patterns = table.read_bytes()
    if not pixels:
        parser.error("the source contains no frames")
    pcm = subprocess.check_output(["ffmpeg", "-nostdin", "-v", "error", "-i", args.audio,
                                   "-map", "0:a:0", "-ac", "1", "-ar", str(SAMPLE_RATE),
                                   "-c:a", "pcm_s16le", "-f", "s16le", "-"])
    frames = list(changed_tiles(pixels, WIDTH, HEIGHT, args.fps))
    packets = list(encode_groups(frames, args.fps, args.four_colour_tiles))
    avi = make_avi(packets, pcm, args.fps, patterns, args.four_colour_tiles)
    args.output.write_bytes(avi)
    seconds = len(packets) / args.fps
    bitrate = sum(map(len, packets)) * 8 / seconds / 1000
    peak = 8 * max(sum(map(len, packets[i:i + args.fps]))
                   for i in range(len(packets))) / min(seconds, 1) / 1000
    print(f"{len(frames)} frames, {len(avi)} AVI bytes, {bitrate:.1f} kb/s video, {peak:.1f} kb/s peak 1 s")


if __name__ == "__main__":
    main()
