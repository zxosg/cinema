#!/usr/bin/env python3
"""Build on the configured Synology SDK container and save the image and log."""

import argparse
import io
import re
import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile
import tarfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    target = parser.add_mutually_exclusive_group()
    target.add_argument("--display", action="store_true", help="build the Phase 3 display probe")
    target.add_argument("--audio", action="store_true", help="build the Phase 4 audio probe")
    target.add_argument("--play", action="store_true", help="build the Phase 5 AVI player")
    parser.add_argument("--output-dir", type=Path)
    parser.add_argument("--deploy-run", help="build the isolated serial playback test for this run ID")
    parser.add_argument("--smc-probe", action="store_true", help="enable experimental SMC in the playback test")
    parser.add_argument("--native-probe", action="store_true", help="enable experimental PNT1 in the playback test")
    parser.add_argument("--packet-probe", action="store_true", help="enable experimental PNT4 packet compression")
    parser.add_argument("--windowed-lcd", action="store_true", help="build the windowed LCD display probe")
    options = parser.parse_args()
    if options.packet_probe and not options.native_probe:
        parser.error("--packet-probe requires --native-probe")
    if options.windowed_lcd and not options.display:
        parser.error("--windowed-lcd requires --display")
    if (options.smc_probe or options.native_probe) and not options.play:
        parser.error("codec probes require --play")
    if options.deploy_run is not None and (
        not options.play or not re.fullmatch(r"[0-9a-f]{16}", options.deploy_run)
    ):
        parser.error("--deploy-run requires --play and a 16-digit lowercase hex ID")
    directory = Path(__file__).resolve().parent
    artifacts = options.output_dir or directory.parent / "artifacts"
    artifacts.mkdir(parents=True, exist_ok=True)
    core = directory.parent / "src"
    platform = core / "epoc"
    if options.display:
        image_name, log_name = "CinemaDisplay.exe", "display-build.log"
        paths = (directory / "display.cpp", platform / "indexed_display.cpp",
                 platform / "indexed_display.h", platform / "indexed_scale.h", platform / "windowed_lcd_surface.h",
                 platform / "view_options.h", core / "palette_render.h")
        argument = "--display-tar"
    elif options.audio:
        image_name, log_name = "CinemaAudio.exe", "audio-build.log"
        paths = (directory / "audio.cpp", platform / "pcm_audio.cpp",
                 platform / "pcm_audio.h", core / "pcm_alaw.cpp", core / "pcm_alaw.h")
        argument = "--audio-tar"
    elif options.play:
        image_name, log_name = "CinemaPlay.exe", "play-build.log"
        paths = (directory / "player.cpp", platform / "indexed_scale.h", platform / "windowed_lcd_surface.h",
                 platform / "view_options.h", platform / "stock_palette.h",
                 core / "video_decoder.h", core / "smc_probe.h", core / "native_tile.h",
                 core / "native_packet.h") + tuple(
            component / (stem + suffix)
            for component, stems in (
                (core, ("avi", "cinepak", "msvideo1", "palette_render", "pcm_alaw", "playback_clock")),
                (platform, ("avi_playback", "avi_file", "indexed_display", "pcm_audio")),
            )
            for stem in stems
            for suffix in (".cpp", ".h")
        )
        argument = "--play-tar"
    else:
        image_name, log_name = "CinemaPhase0.exe", "build.log"
        paths = ()
        argument = "-"

    if paths:
        archive = io.BytesIO()
        with tarfile.open(fileobj=archive, mode="w") as sources:
            for path in paths:
                prefix = ""
                if options.windowed_lcd and path.name == "display.cpp":
                    prefix = "#define CINEMA_WINDOWED_LCD_PROBE 1\n"
                if options.deploy_run and path.name == "player.cpp":
                    prefix = f'#define CINEMA_SERIAL_RUN "{options.deploy_run}"\n'
                if options.smc_probe and path.name in ("avi.cpp", "avi_playback.cpp"):
                    prefix += "#define CINEMA_SMC_PROBE 1\n"
                if options.native_probe and path.name in ("avi.cpp", "avi_playback.cpp"):
                    prefix += "#define CINEMA_NATIVE_PROBE 1\n"
                if options.packet_probe and path.name in ("avi.cpp", "avi_playback.cpp"):
                    prefix += "#define CINEMA_PNT4_PROBE 1\n"
                if prefix:
                    contents = prefix.encode() + path.read_bytes()
                    entry = tarfile.TarInfo(path.name)
                    entry.size = len(contents)
                    sources.addfile(entry, io.BytesIO(contents))
                else:
                    sources.add(path, arcname=path.name)
        source = archive.getvalue()
    else:
        source = (directory / "phase0.cpp").read_bytes()
    remote_build = "sh -c " + shlex.quote((directory / "build-sdk.sh").read_text()) + " sh " + argument
    ssh = [
        "ssh", "-T", "-F", "/dev/null", "-p", "2222", "-i", str(Path.home() / ".ssh/epocsdk"),
        "-o", "BatchMode=yes", "-o", "IdentitiesOnly=yes", "-o", "StrictHostKeyChecking=yes",
        "-o", "ConnectTimeout=5", "-o", "ClearAllForwardings=yes", "-o", "ForwardAgent=no",
        "epocsdk@192.168.1.192", remote_build,
    ]
    if options.deploy_run:
        ssh = [
            "ssh", "-T", "-F", str(Path.home() / ".ssh/config"),
            "-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=yes",
            "-o", "ConnectTimeout=5", "-o", "ClearAllForwardings=yes",
            "-o", "ForwardAgent=no", "psion", remote_build,
        ]
    log_path = artifacts / log_name
    with log_path.open("wb") as log:
        process = subprocess.run(
            ssh, input=source, stdout=subprocess.PIPE, stderr=log, timeout=60, check=False
        )
    log_path.write_bytes(log_path.read_bytes().replace(b"\r\n", b"\n"))
    if process.returncode:
        raise SystemExit(f"SDK build failed ({process.returncode}). See {log_path}")

    image = process.stdout
    if (
        len(image) < 124
        or image[16:20] != b"EPOC"
        or struct.unpack_from("<3I", image) != (0x1000007A, 0, 0)
    ):
        raise SystemExit("SDK returned an unexpected E32 image")
    with tempfile.NamedTemporaryFile(dir=artifacts, delete=False) as output:
        temporary = Path(output.name)
        try:
            output.write(image)
            output.close()
            os.replace(temporary, artifacts / image_name)
        finally:
            temporary.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
