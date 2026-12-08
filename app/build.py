#!/usr/bin/env python3
"""Cross-build Cinema's EIKON application, player process and SIS package."""

import argparse
import io
from pathlib import Path
import shlex
import struct
import subprocess
import sys
import tarfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir", type=Path, help="directory for the build artifacts")
    parser.add_argument("--no-upload", action="store_true", help="keep the SIS on the build host")
    options = parser.parse_args()
    directory = Path(__file__).resolve().parent
    core = directory.parent / "src"
    output = options.output_dir or directory.parent / "artifacts" / "app"
    output.mkdir(parents=True, exist_ok=True)
    names = ("Cinema.app", "Cinema.aif", "Cinema.rsc", "CinemaPlayer.exe", "Cinema.sis", "Cinema.rdl")
    archive = io.BytesIO()
    license_text = directory.parent / "LICENSE"
    with tarfile.open(fileobj=archive, mode="w") as sources:
        sources.add(license_text, arcname="LICENSE.txt")
        sources.add(directory.parent / "tools" / "make-aif.py", arcname="make-aif.py")
        for size in (9, 12, 24, 32, 48):
            for stem in ("icon", "mask"):
                name = f"{stem}{size}.bmp"
                sources.add(directory.parent / "assets" / "icons" / name, arcname=name)
        for folder, stems, suffixes in (
            (directory, ("cinema",), (".cpp", ".def", ".hrh", ".rss", ".pkg")),
            (directory, ("worker",), (".cpp",)),
            (directory, ("trace",), (".h",)),
            (directory, ("recognizer",), (".cpp", ".def")),
            (core, ("video_decoder", "native_tile", "native_packet"), (".h",)),
            (core, ("avi", "cinepak", "msvideo1", "palette_render", "pcm_alaw", "playback_clock"), (".cpp", ".h")),
            (core / "epoc", ("view_options", "indexed_scale", "windowed_lcd_surface", "stock_palette"), (".h",)),
            (core / "epoc", ("avi_file", "avi_playback", "indexed_display", "pcm_audio"),
             (".cpp", ".h")),
        ):
            for stem in stems:
                for suffix in suffixes:
                    name = stem + suffix
                    sources.add(folder / name, arcname=name)

    remote = "sh -c " + shlex.quote((directory / "build-sdk.sh").read_text())
    ssh = [
        "ssh", "-T", "-F", "/dev/null", "-p", "2222", "-i", str(Path.home() / ".ssh/epocsdk"),
        "-o", "BatchMode=yes", "-o", "IdentitiesOnly=yes", "-o", "StrictHostKeyChecking=yes",
        "-o", "ConnectTimeout=5", "-o", "ClearAllForwardings=yes", "-o", "ForwardAgent=no",
        "epocsdk@192.168.1.192", remote,
    ]
    log_path = output / "build.log"
    with log_path.open("wb") as log:
        process = subprocess.run(
            ssh, input=archive.getvalue(), stdout=subprocess.PIPE, stderr=log, timeout=60,
        )
    log_path.write_bytes(log_path.read_bytes().replace(b"\r\n", b"\n"))
    if process.returncode:
        raise SystemExit(f"SDK build failed ({process.returncode}). See {log_path}")

    with tarfile.open(fileobj=io.BytesIO(process.stdout)) as results:
        files = {name: results.extractfile(name).read() for name in names}
    for name, uids in (
        ("Cinema.app", (0x10000079, 0x1000006C, 0x0F9C2B74)),
        ("CinemaPlayer.exe", (0x1000007A, 0, 0)),
        ("Cinema.rdl", (0x10000079, 0x1000013E, 0x0F9C2B75)),
    ):
        data = files[name]
        if len(data) < 124 or data[16:20] != b"EPOC" or struct.unpack_from("<3I", data) != uids:
            raise SystemExit(f"Unexpected E32 header for {name}")
    if struct.unpack_from("<3I", files["Cinema.aif"]) != (0x10000037, 0x1000006A, 0x0F9C2B74):
        raise SystemExit("Unexpected application information file UIDs")
    if b"Open AVI..." not in files["Cinema.rsc"]:
        raise SystemExit("RSC does not contain the expected File menu")
    for name, uid, payloads in (
        ("Cinema.sis", 0x0F9C2B74, ("Cinema.app", "Cinema.aif", "Cinema.rsc", "CinemaPlayer.exe", "Cinema.rdl")),
    ):
        package = files[name]
        if len(package) < 32 or struct.unpack_from("<I", package)[0] != uid:
            raise SystemExit(f"Unexpected SIS package UID in {name}")
        if name == "Cinema.sis" and license_text.read_bytes() not in package:
            raise SystemExit("Cinema.sis does not contain its MIT license")
        for payload in payloads:
            if files[payload] not in package:
                raise SystemExit(f"{name} does not contain {payload}")
    for name, data in files.items():
        (output / name).write_bytes(data)
    if not options.no_upload:
        uploader = directory.parent / "benchmark" / "upload-sis.py"
        result = subprocess.run([sys.executable, str(uploader), str(output / "Cinema.sis")], check=False)
        if result.returncode:
            print(f"Built {output / 'Cinema.sis'}. The Psion upload did not complete.", file=sys.stderr)


if __name__ == "__main__":
    main()
