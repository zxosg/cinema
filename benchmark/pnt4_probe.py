#!/usr/bin/env python3
"""Wrap each PNT3 video packet in an independent LZ4 block for host testing."""

import argparse
import ctypes
import ctypes.util
from pathlib import Path
import struct

from encode_native import HEIGHT, WIDTH, make_avi


def chunks(data, start, end):
    while start < end:
        if end - start < 8:
            raise ValueError("truncated RIFF chunk header")
        tag, size = struct.unpack_from("<4sI", data, start)
        body = start + 8
        start = body + size + (size & 1)
        if start > end:
            raise ValueError("truncated RIFF chunk body")
        yield tag, body, size


def read_pnt3(path):
    data = path.read_bytes()
    if len(data) < 12 or data[:4] != b"RIFF" or data[8:12] != b"AVI ":
        raise ValueError("expected a single-RIFF AVI")
    fps = None
    patterns = None
    video, audio = [], []
    for tag, start, size in chunks(data, 12, len(data)):
        if tag != b"LIST" or size < 4:
            continue
        list_type = data[start:start + 4]
        if list_type == b"hdrl":
            for entry, header, length in chunks(data, start + 4, start + size):
                if entry != b"LIST" or data[header:header + 4] != b"strl":
                    continue
                for kind, body, count in chunks(data, header + 4, header + length):
                    if kind == b"strh" and count >= 28 and data[body:body + 8] == b"vidsPNT3":
                        scale, rate = struct.unpack_from("<II", data, body + 20)
                        if scale != 1 or rate not in (12, 15, 20, 25):
                            raise ValueError("unsupported PNT3 frame rate")
                        fps = rate
                    if kind == b"strf" and count == 1320:
                        if struct.unpack_from("<IiiHH4s", data, body) != (40, WIDTH, HEIGHT, 1, 8, b"PNT3"):
                            raise ValueError("invalid PNT3 bitmap header")
                        patterns = data[body + 40:body + count]
        if list_type == b"movi":
            for entry, body, count in chunks(data, start + 4, start + size):
                if entry == b"00dc":
                    packet = data[body:body + count]
                    if len(packet) < 2 or packet[0] > 1:
                        raise ValueError("invalid PNT3 packet")
                    video.append(packet)
                elif entry == b"01wb":
                    audio.append(data[body:body + count])
    if fps is None or patterns is None or not video:
        raise ValueError("expected a PNT3 AVI from Cinema's converter")
    return video, b"".join(audio), fps, patterns


def pack_packets(packets, level):
    library = ctypes.util.find_library("lz4")
    if not library:
        raise RuntimeError("liblz4 is required by the host prototype")
    lz4 = ctypes.CDLL(library)
    compress = lz4.LZ4_compress_HC if level else lz4.LZ4_compress_default
    compress.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
    if level:
        compress.argtypes.append(ctypes.c_int)
    lz4.LZ4_compressBound.argtypes = [ctypes.c_int]
    largest = max(map(len, packets))
    out = ctypes.create_string_buffer(lz4.LZ4_compressBound(largest))
    for packet in packets:
        body = packet[1:]
        size = compress(body, out, len(body), len(out), *([level] if level else []))
        if 0 < size < len(packet):
            yield packet[:1] + len(body).to_bytes(3, "little") + ctypes.string_at(out, size)
        else:
            yield packet[:1] + bytes(3) + packet


def peak(packets, fps):
    sizes = list(map(len, packets))
    return 8 * max(sum(sizes[i:i + fps]) for i in range(len(sizes))) / min(1, len(sizes) / fps)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--level", type=int, choices=range(13), default=0,
                        help="LZ4 HC level, or 0 for standard LZ4")
    args = parser.parse_args()
    if args.output.exists():
        parser.error("output already exists")
    video, pcm, fps, patterns = read_pnt3(args.input)
    packed = list(pack_packets(video, args.level))
    avi = make_avi(packed, pcm, fps, patterns, four_colours=True, packet_compression=True)
    with args.output.open("xb") as stream:
        stream.write(avi)
    original, compressed = sum(map(len, video)), sum(map(len, packed))
    print(f"{len(video)} frames, {len(avi)} AVI bytes, "
          f"video bytes {original} -> {compressed}, "
          f"peak 1 s {peak(video, fps) / 1e6:.3f} -> {peak(packed, fps) / 1e6:.3f} Mb/s")


if __name__ == "__main__":
    main()
