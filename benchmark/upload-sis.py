#!/usr/bin/env python3
"""Upload a Cinema SIS to the Psion's C: root and verify its contents."""

import argparse
import fcntl
import importlib.util
from pathlib import Path
import secrets
import struct
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sis", type=Path)
    parser.add_argument("--plptools-root", type=Path)
    parser.add_argument("--serial", type=Path)
    parser.add_argument("--port", type=int, default=7501)
    options = parser.parse_args()
    source = options.sis.resolve()
    try:
        with source.open("rb") as stream:
            if stream.read(4) != struct.pack("<I", 0x0F9C2B74):
                parser.error("expected a Cinema SIS package")
    except OSError as error:
        parser.error(str(error))

    directory = Path(__file__).resolve().parent
    spec = importlib.util.spec_from_file_location("netbook_deploy", directory / "deploy-netbook.py")
    deployment = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(deployment)
    try:
        deployment.OUTPUT.mkdir(parents=True, exist_ok=True)
        checksum = deployment.digest(source)
        with (deployment.OUTPUT / ".lock").open("a") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            with tempfile.TemporaryDirectory(prefix="cinema-sis-upload-") as work:
                for attempt in range(2):
                    try:
                        with deployment.connection(options, Path(work)) as ftp:
                            ftp.cd("C:/")
                            name = "Cinema.sis"
                            existing = ftp.digest(name)
                            if existing not in (None, checksum):
                                name = f"Cinema-{checksum[:12]}.sis"
                                existing = ftp.digest(name)
                            if existing is None:
                                staged = f"Cinema-{secrets.token_hex(4)}.upload"
                                ftp.stage(source, staged)
                                ftp.rename(staged, name)
                            elif existing != checksum:
                                raise deployment.DeploymentError(f"C:/{name} has different contents")
                            print(f"Verified SIS on the Psion at C:/{name}")
                            return 0
                    except deployment.UnitDisconnected:
                        if attempt:
                            raise
    except (OSError, deployment.DeploymentError) as error:
        print(f"PLP upload failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
