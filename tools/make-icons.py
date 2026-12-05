#!/usr/bin/env python3
"""Convert the supplied clapperboard to ER5 icon and inverted-mask pairs."""

from collections import deque
from pathlib import Path
import struct
import subprocess

ICON_DIR = Path(__file__).resolve().parents[1] / "assets" / "icons"
SIZES = (9, 12, 24, 32, 48)
INK_THRESHOLD = 100


def grayscale(path):
    header = path.read_bytes()[:24]
    if header[:8] != b"\x89PNG\r\n\x1a\n" or header[12:16] != b"IHDR":
        raise ValueError(f"{path} is not a PNG")
    width, height = struct.unpack_from(">II", header, 16)
    pixels = subprocess.check_output([
        "ffmpeg", "-nostdin", "-v", "error", "-i", str(path),
        "-pix_fmt", "gray", "-frames:v", "1", "-f", "rawvideo", "-",
    ])
    if len(pixels) != width * height:
        raise ValueError("unexpected grayscale raster size")
    return pixels, width, height


def extract_artwork(pixels, width, height):
    # The connected pale area outside the black outline is background.
    # Flooding from a padded edge keeps all enclosed white artwork opaque.
    stride = width + 2
    mask = bytearray(stride * (height + 2))
    for row in range(height):
        offset = (row + 1) * stride + 1
        mask[offset:offset + width] = bytes(
            1 if value < INK_THRESHOLD else 0
            for value in pixels[row * width:(row + 1) * width]
        )
    for x in range(stride):
        mask[x] = mask[-1 - x] = 2
    for row in range(1, height + 1):
        mask[row * stride] = mask[(row + 1) * stride - 1] = 2
    edge = deque(list(range(1, width + 1)) + list(range(height * stride + 1, height * stride + width + 1)))
    edge.extend(row * stride + x for row in range(1, height + 1) for x in (1, width))
    for index in edge:
        if not mask[index]:
            mask[index] = 2
    # Visit original perimeter seeds even when they lie on ink.
    while edge:
        point = edge.popleft()
        if mask[point] != 2:
            continue
        for neighbor in (point - 1, point + 1, point - stride, point + stride):
            if not mask[neighbor]:
                mask[neighbor] = 2
                edge.append(neighbor)

    left, top, right, bottom = width, height, 0, 0
    for y in range(height):
        line = mask[(y + 1) * stride + 1:(y + 1) * stride + 1 + width]
        visible = [x for x, pixel in enumerate(line) if pixel != 2]
        if visible:
            left, right = min(left, visible[0]), max(right, visible[-1] + 1)
            top, bottom = min(top, y), y + 1
    if left >= right or top >= bottom:
        raise ValueError("could not find the clapperboard outline")
    art_width, art_height = right - left, bottom - top
    side = max(art_width, art_height) * 112 // 100
    inset_x, inset_y = (side - art_width) // 2, (side - art_height) // 2
    icon, opacity = bytearray(side * side), bytearray(side * side)
    for y in range(art_height):
        for x in range(art_width):
            source_x, source_y = x + left, y + top
            if mask[(source_y + 1) * stride + source_x + 1] != 2:
                destination = (y + inset_y) * side + x + inset_x
                opacity[destination] = 255
                value = pixels[source_y * width + source_x]
                icon[destination] = max(0, min(255, (value - 20) * 255 // 220))
    return icon, opacity, side


def scale(pixels, source_size, size):
    return subprocess.check_output([
        "ffmpeg", "-nostdin", "-v", "error", "-f", "rawvideo", "-pixel_format", "gray",
        "-video_size", f"{source_size}x{source_size}", "-i", "-",
        "-vf", f"scale={size}:{size}:flags=area", "-frames:v", "1",
        "-pix_fmt", "gray", "-f", "rawvideo", "-",
    ], input=pixels)


def write_bitmap(path, pixels, size):
    subprocess.run([
        "ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "rawvideo", "-pixel_format", "gray",
        "-video_size", f"{size}x{size}", "-i", "-", "-frames:v", "1",
        "-pix_fmt", "bgr24", str(path),
    ], input=pixels, check=True)


def main():
    icon, opacity, side = extract_artwork(*grayscale(ICON_DIR / "cinema-source.png"))
    for size in SIZES:
        coverage = scale(opacity, side, size)
        color = scale(icon, side, size)
        mask = bytes(255 if pixel >= 110 else 0 for pixel in coverage)
        if len(mask) != size * size or set(mask) != {0, 255}:
            raise ValueError(f"invalid binary mask for {size}px")
        # Undo premultiplication before quantizing the visible edge of the glyph.
        bitmap = bytes(
            min(255, pixel * 255 // alpha) if visible else 0
            for pixel, alpha, visible in zip(color, coverage, mask)
        )
        write_bitmap(ICON_DIR / f"icon{size}.bmp", bitmap, size)
        write_bitmap(ICON_DIR / f"mask{size}.bmp", bytes(255 - pixel for pixel in mask), size)


if __name__ == "__main__":
    main()
