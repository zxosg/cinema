# Deploy Cinema to the netBook over serial

`python3 app/build.py` attempts to upload every successful Cinema SIS build to
the Psion's `C:/` root and verifies the transfer through PLP. The local package
is available even when PLP is unavailable. Use
`python3 benchmark/upload-sis.py PATH` to retry an existing package.

The workflow below deploys the separate playback benchmark.

Run this from the Cinema checkout on the Linux machine attached to the netBook.
Enable the netBook's serial remote link at 115200 baud and leave the CF card in
the netBook. The deployment uses the configured `psion` SSH alias and its
known host key. It sends the current checkout's player sources through
`benchmark/build-over-ssh.py --play` to the existing SDK container, which uses
`/psion/epoc_cpp_sdk` and returns the checked MARM E32 executable.

```sh
python3 tests/make_playback_fixtures.py /tmp/cinema-fixtures --seconds 2
python3 benchmark/deploy-netbook.py --avi /tmp/cinema-fixtures/Cinema-12fps.avi
```

The first command requires FFmpeg. For your own Cinepak/PCM AVI, pass it directly
with `--avi`. The serial command requires Python 3.11 or later and PLPTools.
It checks for installed tools and the previously unpacked package under
`~/Documents/Codex`. Use `--plptools-root /path/to/unpacked` with another
package location. It reuses a local daemon on port 7501 when present. Otherwise
it starts a loopback-only daemon and stops it on exit. The default serial path
is the CH340 by-ID link, with `/dev/ttyUSB0` as a fallback. Use `--serial` or
`--port` to override those settings.

For the fixed-palette SMC experiment, pass `--smc-probe` alongside `--avi`.
This builds the SMC decoder into the standalone benchmark executable.
Use `--native-probe` to build the [experimental PNT1 decoder](native-tile-probe.md)
into that executable.
To test the app's Fast Full rendering path, add `--fast-full --render bayer4-2x`.
The benchmark gives its own window group focus and keeps the normal LCD
verification and fallback checks. The command requires at least one
direct LCD frame in the downloaded result.
For PNT1, use `--native-probe --fast-full --render nearest-2x` and add
`--native-prepared` to test RAM doubling before the LCD transfer, or
`--native-damage` to test direct writes of changed spans.
Add `--frame-trace` to record per-frame timing and decisions for the
first 1,024 frames. The benchmark writes the trace after playback.
Add `--settle-ms 500` or `--settle-ms 1000` to test a startup pause after
the first decode. The event loop continues during the pause and the
audio clock starts afterward.

The serial build runs `D:\CinemaDev\CinemaPlay.exe` with
`D:\CinemaDev\Cinema.avi`. These are the executable and playback input.
Both files are staged and read back before the active pair is replaced. The
command retains any previous versions in the same directory as
`<run-id>-<filename>.backup`.

The command stops a process only when PLPTools reports the exact executable
path. On this netBook, the RPC process list can omit the player. The command
also checks that previous result files are closed before replacing the pair.

Each run saves the SDK build log, PLP transcript, transaction journal, and any
collected `Result-<run-id>.txt` under `artifacts/netbook/<run-id>/`. The
player creates the uniquely named result on D:, so the tests can finish between
process polls without losing evidence of launch. The command succeeds when
the fresh log records playback completion, a zero playback status, and frames
decoded and presented. The command retries while the player holds the log open
and reconnects once if PLPTools reports a disconnect after launch. Set
`--timeout` in seconds for longer clips.

If the connection drops during promotion, reconnect the serial link and run:

```sh
python3 benchmark/deploy-netbook.py --recover <run-id>
```

Use the same PLPTools and port overrides if needed. Recovery checks the files
against the host journal, then restores the previous pair or removes the newly
active names by moving them back to staging. It leaves the backups and staged
files available for inspection when the on-device state is ambiguous. A pending
transaction blocks subsequent deployments from the same checkout until recovery
finishes.
