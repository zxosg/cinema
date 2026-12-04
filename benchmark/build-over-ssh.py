#!/usr/bin/env python3
"""Build on the configured Synology SDK container and save the image and log."""

import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile


def main():
    directory = Path(__file__).resolve().parent
    artifacts = directory.parent / "artifacts"
    artifacts.mkdir(exist_ok=True)
    remote_build = "sh -c " + shlex.quote((directory / "build-sdk.sh").read_text()) + " sh -"
    ssh = [
        "ssh", "-T", "-F", "/dev/null", "-p", "2222", "-i", str(Path.home() / ".ssh/epocsdk"),
        "-o", "BatchMode=yes", "-o", "IdentitiesOnly=yes", "-o", "StrictHostKeyChecking=yes",
        "-o", "ConnectTimeout=5", "-o", "ClearAllForwardings=yes", "-o", "ForwardAgent=no",
        "epocsdk@192.168.1.192", remote_build,
    ]
    log_path = artifacts / "build.log"
    with (directory / "phase0.cpp").open("rb") as source, log_path.open("wb") as log:
        process = subprocess.run(
            ssh, stdin=source, stdout=subprocess.PIPE, stderr=log, timeout=60, check=False
        )
    log_path.write_bytes(log_path.read_bytes().replace(b"\r\n", b"\n"))
    if process.returncode:
        raise SystemExit(f"SDK build failed ({process.returncode}). See {artifacts / 'build.log'}")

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
            os.replace(temporary, artifacts / "CinemaPhase0.exe")
        finally:
            temporary.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
