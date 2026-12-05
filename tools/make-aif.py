"""Wrap an ER5 bitmap store in an application-information file."""
import binascii
import struct
from pathlib import Path


def build_aif(mbm, uid, caption):
    if struct.unpack_from("<3I", mbm) != (0x10000037, 0x10000042, 0):
        raise ValueError("expected an ER5 file-store MBM")
    index = struct.unpack_from("<I", mbm, 16)[0]
    if index != len(mbm) - 11 * 4:
        raise ValueError("invalid MBM index")
    count, *offsets = struct.unpack_from("<11I", mbm, index)
    if count != 10 or offsets[0] != 20:
        raise ValueError("expected five bitmap/mask pairs")
    for start, end in zip(offsets, offsets[1:] + [index]):
        length = struct.unpack_from("<I", mbm, start)[0]
        if start + length != end:
            raise ValueError("invalid bitmap extent")

    body = mbm[20:index]
    caption_offset = 20 + len(body)
    label = caption.encode("ascii")
    if len(label) >= 32:
        raise ValueError("caption is too long for the short descriptor")
    encoded = bytes([(len(label) << 2) | 2]) + label
    directory_offset = caption_offset + len(encoded)
    uids = struct.pack("<3I", 0x10000037, 0x1000006A, uid)
    checksum = binascii.crc_hqx(uids[::2], 0) | (binascii.crc_hqx(uids[1::2], 0) << 16)

    # Cardinality-coded counts, then little-endian offsets and language/width.
    directory = bytearray(b"\x02")
    directory.extend(struct.pack("<IH", caption_offset, 1))  # English
    directory.append(10)
    for start, mask, width in zip(offsets[::2], offsets[1::2], (9, 12, 24, 32, 48)):
        for offset, bits in ((start, 8), (mask, 1)):
            dimensions = struct.unpack_from("<2I", mbm, offset + 8)
            depth = struct.unpack_from("<I", mbm, offset + 24)[0]
            if dimensions != (width, width) or depth != bits:
                raise ValueError(f"expected a {width}px {bits}-bit bitmap")
        directory.extend(struct.pack("<IH", start, width))

    # Version 1, visible, standalone, and no document types or new-file command.
    directory.extend(struct.pack("<5IB", 1, 0, 0, 0, 1, 0))
    return uids + struct.pack("<II", checksum, directory_offset) + body + encoded + directory


if __name__ == "__main__":
    Path("Cinema.aif").write_bytes(
        build_aif(Path("aif.mbm").read_bytes(), 0x0F9C2B74, "Cinema")
    )
