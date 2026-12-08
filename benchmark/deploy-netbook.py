#!/usr/bin/env python3
"""Build Cinema on Synology, install it over PLP, and collect its playback log."""

import argparse
from contextlib import contextmanager, ExitStack
import fcntl
import filecmp
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import selectors
import shutil
import signal
import socket
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
OUTPUT = HERE.parent / "artifacts" / "netbook"
DEVICE_DIR = "D:/CinemaDev"
EXE = "CinemaPlay.exe"
DEVICE_EXE = DEVICE_DIR.replace("/", "\\") + "\\" + EXE
SERIAL = Path("/dev/serial/by-id/usb-1a86_USB2.0-Ser_-if00-port0")
NAMES = (EXE, "Cinema.avi")
DIAGNOSTIC = re.compile(
    r"error|failed|cannot|could not|not found|not connected|does not exist|"
    r"no such|denied|already exists|out of space|no space|syntax|invalid",
    re.IGNORECASE,
)


class DeploymentError(Exception):
    pass


class DeviceBusy(DeploymentError):
    pass


class UnitDisconnected(DeploymentError):
    pass


def wait_for(check, seconds, message):
    deadline = time.monotonic() + seconds
    while True:
        result = check()
        if result:
            return result
        if time.monotonic() >= deadline:
            raise DeploymentError(message)
        time.sleep(0.5)


def stop_child(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def tool_paths(root):
    env = dict(os.environ, LC_ALL="C", TERM="dumb", INPUTRC="/dev/null")
    if root is None and shutil.which("plpftp") and shutil.which("ncpd"):
        return "plpftp", "ncpd", env
    if root is None:
        pattern = "**/plptools/unpacked/usr/bin/plpftp"
        root = next((p.parents[2] for p in (Path.home() / "Documents/Codex").glob(pattern)), None)
    if root is None:
        raise DeploymentError("Install PLPTools or supply the existing unpacked package with --plptools-root.")
    root = root.resolve()
    ftp = root / "usr/bin/plpftp"
    daemon = root / "usr/sbin/ncpd"
    if not ftp.is_file() or not daemon.is_file():
        raise DeploymentError(f"PLPTools executables missing under {root}")
    libraries = sorted({str(p.parent) for p in root.glob("usr/lib/**/libplp.so.0")})
    env["LD_LIBRARY_PATH"] = os.pathsep.join(libraries + [p for p in
        env.get("LD_LIBRARY_PATH", "").split(os.pathsep) if p])
    return str(ftp), str(daemon), env


def listening(port):
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=0.5):
            return True
    except ConnectionRefusedError:
        return False


class FTP:
    """Drive readline in pipe mode and read through the next PLP prompt."""

    def __init__(self, process, transcript, work):
        self.process = process
        self.transcript = transcript
        self.work = work
        self.usable = True
        self.selector = selectors.DefaultSelector()
        self.selector.register(process.stdout, selectors.EVENT_READ)

    def reply(self, timeout=30):
        deadline = time.monotonic() + timeout
        output = bytearray()
        while not output.endswith(b"\n> "):
            if not self.selector.select(max(0, deadline - time.monotonic())):
                raise DeploymentError("Timed out waiting for plpftp. See plpftp.log.")
            chunk = os.read(self.process.stdout.fileno(), 65536)
            if not chunk:
                raise DeploymentError("plpftp exited unexpectedly. See plpftp.log.")
            self.transcript.write(chunk)
            self.transcript.flush()
            output.extend(chunk)
        return output[:-2].decode("utf-8", errors="replace").strip()

    def command(self, command, timeout=30):
        if not self.usable:
            raise DeploymentError("A new plpftp session is required.")
        try:
            self.process.stdin.write((command + "\n").encode("ascii"))
            self.process.stdin.flush()
            lines = self.reply(timeout).splitlines()
        except (OSError, DeploymentError) as error:
            self.usable = False
            raise UnitDisconnected(f"PLP connection lost during {command}: {error}") from error
        except KeyboardInterrupt:
            self.usable = False
            raise
        if lines and lines[0].strip() == command:
            lines.pop(0)
        if any(line.casefold() == "error: unit disconnected" for line in lines):
            self.usable = False
            raise UnitDisconnected(f"Serial link disconnected during {command}.")
        return "\n".join(lines)

    def checked(self, command, timeout=30):
        output = self.command(command, timeout)
        if output.casefold() == "error: in use":
            raise DeviceBusy(f"plpftp {command}: {output}")
        if DIAGNOSTIC.search(output):
            raise DeploymentError(f"plpftp {command}: {output}")
        return output

    def cd(self, path):
        self.checked(f"cd {path}")
        target = path.replace("/", "\\").casefold()
        actual = re.search(r'^Psion dir: "([^"]+)"$', self.checked("pwd"), re.M)
        if not actual or actual[1].rstrip("\\").casefold() != target.rstrip("\\"):
            raise DeploymentError(f"Could not verify device directory {path}")

    def listing(self):
        # Parse the complete listing. Unknown output must never imply a file is absent.
        entries = {}
        for line in self.command("ls").splitlines():
            match = re.fullmatch(r"([d-]\S{9})\s+(\d+)\s+(?:\S+\s+){5}(.+)", line)
            if not match:
                raise DeploymentError(f"Unexpected plpftp listing: {line}")
            mode, size, name = match.groups()
            entries[name.casefold()] = (mode[0], int(size))
        return entries

    def download(self, name, size):
        local = self.work / name
        local.unlink(missing_ok=True)
        self.checked(f"get {name}", timeout=30 + size / 1000)
        if not local.is_file() or local.stat().st_size != size:
            raise DeploymentError(f"Incomplete download of {name}")
        return local

    def digest(self, name):
        entry = self.listing().get(name.casefold())
        if entry is None:
            return None
        if entry[0] != "-":
            raise DeploymentError(f"Expected a regular file at {name}")
        return digest(self.download(name, entry[1]))

    def stage(self, source, name):
        if name.casefold() in self.listing():
            raise DeploymentError(f"Staging name already exists: {name}")
        local = self.work / name
        shutil.copyfile(source, local)
        size = source.stat().st_size
        self.checked(f"put {name}", timeout=30 + size / 1000)
        if self.listing().get(name.casefold()) != ("-", size):
            raise DeploymentError(f"Could not verify uploaded size for {name}")
        if not filecmp.cmp(source, self.download(name, size), shallow=False):
            raise DeploymentError(f"Round-trip content mismatch for {name}")

    def rename(self, old, new):
        entries = self.listing()
        if old.casefold() not in entries or new.casefold() in entries:
            raise DeploymentError(f"Unexpected device state before renaming {old} to {new}")
        self.checked(f"ren {old} {new}")
        after = self.listing()
        if old.casefold() in after or after.get(new.casefold()) != entries[old.casefold()]:
            raise DeploymentError(f"Could not verify rename {old} to {new}")

    def cinema_pids(self):
        lines = self.command("ps").splitlines()
        if not lines or lines[0].split() != ["PID", "CMD", "ARGS"]:
            raise DeploymentError(f"Unexpected plpftp process list: {lines}")
        pids = []
        for line in lines[1:]:
            match = re.fullmatch(r"\s*(\d+)\s+(\S+)(?:\s+(.*))?", line)
            if not match:
                raise DeploymentError(f"Unexpected plpftp process entry: {line}")
            pid, command, args = match.groups()
            paths = [command, (args or "").split(" ", 1)[0].strip('"')]
            if DEVICE_EXE.casefold() in (p.casefold() for p in paths):
                pids.append(pid)
            elif any(p.casefold().rsplit("\\", 1)[-1] in (EXE.casefold(), "cinemaplay")
                     for p in paths) and not any(re.match(r"^[A-Za-z]:\\", p) for p in paths):
                raise DeploymentError(f"Cannot identify the executable path for PID {pid}: {line}")
        return pids

    def stop_cinema(self):
        pids = self.cinema_pids()
        if len(pids) > 1:
            raise DeploymentError(f"Multiple instances of {DEVICE_EXE}: {pids}")
        if pids:
            try:
                self.checked(f"kill {pids[0]}")
            except DeploymentError:
                if self.cinema_pids():
                    raise
            wait_for(lambda: not self.cinema_pids(), 15, f"Cinema PID {pids[0]} kept running")

        def result_files_closed():
            # R5's RPC list can omit an executable while its result is open.
            for name, (kind, size) in self.listing().items():
                match = re.fullmatch(r"result-([a-f0-9]{16})\.txt", name)
                if match and kind == "-":
                    try:
                        self.download(f"Result-{match[1]}.txt", size)
                    except DeviceBusy:
                        return False
            return True

        wait_for(result_files_closed, 15, "A Cinema result is still open. Wait for the player to exit.")


@contextmanager
def connection(options, run):
    ftp_path, daemon_path, env = tool_paths(options.plptools_root)
    work = run / "transfer"
    work.mkdir(exist_ok=True)
    endpoint = f"127.0.0.1:{options.port}"
    with ExitStack() as stack:
        if not listening(options.port):
            serial = options.serial or (SERIAL if SERIAL.exists() else Path("/dev/ttyUSB0"))
            if not serial.exists():
                raise DeploymentError(f"Serial adapter unavailable at {serial}")
            log = stack.enter_context((run / "ncpd.log").open("ab"))
            daemon = stack.enter_context(subprocess.Popen(
                [daemon_path, "-d", "-p", endpoint, "-s", str(serial), "-b", "115200"],
                stdout=log, stderr=subprocess.STDOUT, env=env,
            ))
            stack.callback(stop_child, daemon)

            def daemon_ready():
                if daemon.poll() is not None:
                    raise DeploymentError("ncpd exited. See ncpd.log.")
                return listening(options.port)

            wait_for(daemon_ready, 5, "ncpd did not listen. See ncpd.log.")
        transcript = stack.enter_context((run / "plpftp.log").open("ab"))
        process = stack.enter_context(subprocess.Popen(
            [ftp_path, "-p", endpoint], cwd=work, env=env, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        ))
        stack.callback(stop_child, process)
        ftp = FTP(process, transcript, work)
        stack.callback(ftp.selector.close)
        banner = ftp.reply(timeout=20)
        if "Connected to a " not in banner:
            raise DeploymentError(f"PLP link did not connect: {banner}")
        yield ftp


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def write_journal(run, journal, state):
    journal["state"] = state
    temporary = run / "transaction.tmp"
    with temporary.open("w") as stream:
        json.dump(journal, stream, indent=2)
        stream.flush()
        os.fsync(stream.fileno())
    temporary.replace(run / "transaction.json")
    fd = os.open(run, os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def rollback(ftp, run, journal):
    # Reconcile the actual files after a failure or disconnect, including a lost rename reply.
    ftp.stop_cinema()
    for entry in reversed(journal["files"]):
        name, stage, backup = (entry[key] for key in ("name", "stage", "backup"))
        current = ftp.digest(name)
        saved = ftp.digest(backup)
        old, new = entry["old"], entry["new"]
        if saved is not None and saved != old:
            raise DeploymentError(f"Backup content changed: {backup}")
        if current == new and (saved is not None or old is None):
            ftp.rename(name, stage)
            current = None
        if current is None and saved is not None:
            ftp.rename(backup, name)
            current = ftp.digest(name)
        if current != old or (saved is not None and backup.casefold() in ftp.listing()):
            raise DeploymentError(f"Unexpected content at {name}; see transaction.json before recovery.")
    write_journal(run, journal, "rolled-back")


def install(ftp, run, run_id):
    ftp.cd("D:/")
    if "cinemadev" not in ftp.listing():
        ftp.checked("mkdir CinemaDev")
    ftp.cd(DEVICE_DIR)
    if f"result-{run_id}.txt" in ftp.listing():
        raise DeploymentError("Run result already exists on the netBook")
    entries = []
    for name in NAMES:
        stage = f"{run_id}-{name}.stage"
        backup = f"{run_id}-{name}.backup"
        source = run / name
        ftp.stage(source, stage)
        entries.append(dict(name=name, stage=stage, backup=backup, new=digest(source)))
    ftp.stop_cinema()
    for entry in entries:
        if entry["backup"].casefold() in ftp.listing():
            raise DeploymentError(f"Backup name already exists: {entry['backup']}")
        entry["old"] = ftp.digest(entry["name"])
    journal = {"files": entries}
    write_journal(run, journal, "pending")
    try:
        for entry in entries:
            if entry["old"] is not None:
                ftp.rename(entry["name"], entry["backup"])
            ftp.rename(entry["stage"], entry["name"])
        write_journal(run, journal, "installed")
    except (OSError, DeploymentError, KeyboardInterrupt):
        try:
            rollback(ftp, run, journal)
        except (OSError, DeploymentError) as error:
            print(f"Automatic rollback could not finish: {error}. Retry with --recover {run_id}.",
                  file=sys.stderr)
        raise


def collect(ftp, run, run_id, timeout, require_direct=False):
    result_name = f"Result-{run_id}.txt"
    deadline = time.monotonic() + timeout
    observed = False
    entry = None
    while time.monotonic() < deadline:
        running = ftp.cinema_pids()
        if running and not observed:
            observed = True
            print(f"Cinema running on netBook (PID {', '.join(running)})", flush=True)
        entry = ftp.listing().get(result_name.casefold())
        if entry and not running:
            try:
                local = ftp.download(result_name, entry[1])
            except DeviceBusy:
                # The RPC process list can omit the player while it is writing.
                time.sleep(0.5)
                continue
            except UnitDisconnected:
                raise
            except DeploymentError:
                if ftp.listing().get(result_name.casefold()) == entry:
                    raise
                continue
            result = run / result_name
            shutil.copyfile(local, result)
            values = dict(re.findall(r"^(\w+)=(-?\d+)\s*$", result.read_text(), re.M))
            expected = {"play_log_version": "2", "launch_drive": "68", "input_drive": "68",
                        "input_open_status": "0", "play_status": "0", "complete": "1",
                        "playback_stage": "6"}
            if any(values.get(key) != value for key, value in expected.items()) or any(
                int(values.get(key, 0)) <= 0 for key in ("frames_decoded", "frames_presented")
            ):
                raise DeploymentError(f"Playback failed or its result was incomplete. See {result}")
            if require_direct and int(values.get("direct_lcd_frames", 0)) <= 0:
                raise DeploymentError(f"Fast Full presented no direct LCD frames. See {result}")
            print(f"Playback passed. Result saved to {result}")
            return
        time.sleep(0.5)
    if entry:
        try:
            shutil.copyfile(ftp.download(result_name, entry[1]), run / result_name)
        except DeploymentError as error:
            print(f"Could not save partial result: {error}", file=sys.stderr)
    detail = "Cinema was observed running" if observed else "Cinema launch could not be confirmed"
    raise DeploymentError(f"{detail}. No completed result within {timeout:g}s.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--avi", type=Path, help="video/PCM AVI to deploy as Cinema.avi")
    action.add_argument("--recover", metavar="RUN_ID", help="restore the previous installation")
    parser.add_argument("--serial", type=Path, help="override serial adapter path")
    parser.add_argument("--port", type=int, default=7501, help="local ncpd port (default 7501)")
    parser.add_argument("--plptools-root", type=Path, help="root of an unpacked PLPTools package")
    parser.add_argument("--render", choices=("nearest-native", "nearest-2x", "bayer2-native",
                                               "bayer4-native", "bayer2-2x", "bayer4-2x", "bilinear-2x"),
                        help="select a benchmark display and palette mode")
    parser.add_argument("--compact", action="store_true",
                        help="use compact rather than expanded Bayer patterns in the benchmark")
    parser.add_argument("--fast-full", action="store_true",
                        help="use the application's verified direct LCD path with a 2x render mode")
    parser.add_argument("--smc-probe", action="store_true",
                        help="enable experimental SMC only in the benchmark player")
    parser.add_argument("--native-probe", action="store_true",
                        help="enable experimental PNT1 only in the benchmark player")
    native_modes = parser.add_mutually_exclusive_group()
    native_modes.add_argument("--native-prepared", action="store_true",
                        help="double PNT1 frames in RAM before copying to LCD")
    native_modes.add_argument("--native-damage", action="store_true",
                              help="double only the changed PNT1 spans directly to LCD")
    parser.add_argument("--frame-trace", action="store_true",
                        help="record timing and playback decisions for the first 1024 frames")
    parser.add_argument("--settle-ms", type=int, choices=(500, 1000),
                        help="leave the event loop running briefly before starting audio")
    parser.add_argument("--timeout", type=float, default=90, help="playback result timeout in seconds")
    options = parser.parse_args()
    if (options.frame_trace or options.settle_ms) and not (options.avi and options.render):
        parser.error("--frame-trace and --settle-ms require --avi and --render")
    if (options.native_prepared or options.native_damage) and not (options.native_probe and options.fast_full and
                                        options.render == "nearest-2x"):
        parser.error("PNT1 presentation options require --native-probe --fast-full --render nearest-2x")
    if options.fast_full and (not options.avi or not options.render or
                              not options.render.endswith("-2x")):
        parser.error("--fast-full requires --avi and a 2x --render mode")
    if not 1 <= options.port <= 65535 or not 0 < options.timeout < float("inf"):
        parser.error("port and playback timeout must be in range")
    if options.recover and not re.fullmatch(r"[a-f0-9]{16}", options.recover):
        parser.error("invalid recovery run ID")
    if options.avi and (not options.avi.is_file() or options.avi.stat().st_size == 0):
        parser.error("--avi must point to a non-empty local file")
    if options.render and not options.avi:
        parser.error("--render requires --avi")
    if options.compact and (not options.render or options.render.startswith("nearest")):
        parser.error("--compact requires a Bayer or bilinear rendering mode")
    OUTPUT.mkdir(parents=True, exist_ok=True)
    with (OUTPUT / ".lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise DeploymentError("Another Cinema deployment is using this workspace") from None
        if options.recover:
            run = OUTPUT / options.recover
            journal = json.loads((run / "transaction.json").read_text())
            if journal["state"] != "pending":
                raise DeploymentError("Recovery requires a pending transaction")
            with connection(options, run) as ftp:
                ftp.cd(DEVICE_DIR)
                rollback(ftp, run, journal)
            print(f"Restored the previous installation. Journal saved to {run}")
            return
        for pending in OUTPUT.glob("*/transaction.json"):
            if json.loads(pending.read_text())["state"] == "pending":
                raise DeploymentError(f"Resolve the interrupted installation with --recover {pending.parent.name}")
        run_id = secrets.token_hex(8)
        run = OUTPUT / run_id
        run.mkdir()
        print(f"Run {run_id}. Output directory {run}", flush=True)
        shutil.copyfile(options.avi, run / "Cinema.avi")
        render_config = None
        if options.render:
            zoom = "1" if options.render.endswith("-native") else "3"
            if options.fast_full:
                zoom = "6" if options.native_damage else "5" if options.native_prepared else "4"
            mode = {"nearest": "0", "bayer2": "1", "bayer4": "2", "bilinear": "3"}
            render_config = run / f"Render-{run_id}.cfg"
            cache = "1" if options.compact else "0"
            trace = "t" if options.frame_trace else ""
            settle = {None: "", 500: "5", 1000: "1"}[options.settle_ms]
            render_config.write_text(
                zoom + mode[options.render.split("-")[0]] + cache + trace + settle,
                encoding="ascii")
        build = [sys.executable, str(HERE / "build-over-ssh.py"), "--play",
                 "--deploy-run", run_id, "--output-dir", str(run)]
        if options.smc_probe:
            build.append("--smc-probe")
        if options.native_probe:
            build.append("--native-probe")
        subprocess.run(build, check=True)
        launched = False
        try:
            with connection(options, run) as ftp:
                install(ftp, run, run_id)
                if render_config:
                    ftp.stage(render_config, render_config.name)
                launched = True
                ftp.checked(f"run {DEVICE_EXE}")
                collect(ftp, run, run_id, options.timeout, require_direct=options.fast_full)
        except UnitDisconnected:
            if not launched:
                raise
            print("Serial link dropped after sending launch. Reconnecting to collect the same run.",
                  flush=True)
            with connection(options, run) as ftp:
                ftp.cd(DEVICE_DIR)
                collect(ftp, run, run_id, options.timeout, require_direct=options.fast_full)


if __name__ == "__main__":
    def interrupted(signum, frame):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, interrupted)
    try:
        main()
    except (DeploymentError, OSError, subprocess.SubprocessError, KeyboardInterrupt) as error:
        print(f"Deployment stopped: {error or 'interrupted'}", file=sys.stderr)
        sys.exit(1)
