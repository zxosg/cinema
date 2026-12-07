# Phase 0 validation report

## SDK inspection

The Synology MCP server reported `/psion/epoc_cpp_sdk` and GCC `3.0-psion-98r2` in `/psion/gcc-3.0-psion-98r2-9/bin`. It also reported `makmake`, `rcomp`, `makesis` and Wine. MCP workspace evidence was read from:

- `cppapps/SDK/cpp/EPOC32/Include` for `D32SND.H`, `D32SND.INL`, `FBS.H`, `GDI.H`, `W32STD.H`, `E32STD.H` and `E32HAL.H`.
- `cppapps/SDK/cpp/Epoc32ex/Wscone` and `Graphics` for Window Server and bitmap examples.
- `cppapps/Projects/fb_er5/src/er5/CMixerThread.cpp` for precedent for the stock A-law path. The alternate mixer header named a newer stream API. The archived SDL project directory contained documentation only, so the probe has no SDL dependency.

## Cross-build check

MCP built E32 Hello successfully (`cfe23325c5c147e1a000bf4e37522df1`). The benchmark was uploaded to the custom MCP compile endpoint (`cf5182164f5a4a38b145eac9ff83d211`), which failed because it omits the SDK header search path. The approved full project build completed on the same container over SSH using the script below.

Run from the checkout with the dedicated identity available to SSH and the verified host key in the local known-hosts file:

```sh
python3 benchmark/build-over-ssh.py
file artifacts/CinemaPhase0.exe
sha256sum artifacts/CinemaPhase0.exe
```

The wrapper uses `epocsdk@192.168.1.192:2222` with strict host-key checking. The exact compiler, linker and image-conversion commands appear in [build.log](../artifacts/build.log) and [build-sdk.sh](../benchmark/build-sdk.sh). The script runs in a fresh temporary directory on the container. To run it directly inside that container:

```sh
sh /path/to/benchmark/build-sdk.sh /path/to/benchmark/phase0.cpp > CinemaPhase0.exe 2> build.log
```

Dependencies are the existing SDK headers, GNU MARM release startup object `eexe.o`, and `ws32.lib`, `fbscli.lib`, `gdi.lib`, `efsrv.lib`, `euser.lib`. The toolchain uses GNU `g++`, `ld`, `dlltool`, assembler and PETRAN. The build uses `-O2`, `-march=armv4t`, `-mapcs-32`, `-mshort-load-bytes`, `-msoft-float`, `-fcheck-new` and `-fvtable-thunks`, with the SDK's MARM release defines. It links through `_E32Startup` and converts with PETRAN Build 175, `-nocall` and UIDs `0x1000007a / 0 / 0`.

The delivered [CinemaPhase0.exe](../artifacts/CinemaPhase0.exe) is 8,836 bytes. The build and wrapper checked the E32 magic and UID tuple. Host `file` identified it as a Psion Series 5 executable. SHA-256:

```text
0225b1e5fb3ff0abc02b3a6c944b48934ae53676ec36229a9ef215c1ea46767c
```

## Manual netBook run

1. On a host, create the 8 MiB sequential-read fixture with `dd if=/dev/urandom of=CinemaRead.bin bs=1048576 count=8`. Copy the executable and the fixture to the Psion with PsiWin or CompactFlash. Place the fixture at the root of any drive you want to test, using `C:\CinemaRead.bin`, `D:\CinemaRead.bin`, or `E:\CinemaRead.bin`. A missing drive or fixture is logged and the other tests continue.
2. On the original netBook, record the displayed EPOC build, free space on the tested drives, card model, power state, and sound volume. Use an audible volume and let existing audio finish. Preserve any previous `C:\CinemaPhase0.txt` before launch, since the benchmark replaces that report.
3. From the System screen, open the executable. Leave the netBook awake and its display unobstructed. Watch for moving 320×240 colour stripes, then listen for a roughly ten-second tone. Record silence, audible breaks, display artifacts or error dialogs. Symbian documents opening a native setup executable from the System screen in its [R5 SDK installation guide](https://waghornswood.net.nz/Auda/psion/sysdoc/adk/Makesis/Installing_Applications.html).
4. Copy `C:\CinemaPhase0.txt` off the device. Look for `complete=1` and inspect each subsystem status. Preserve any partial log and the last visible activity if the run aborts. Repeat at least three times and save each report under a distinct filename. Record whether each run is the first after startup, because the two sequential read passes may encounter different caching.

| Log fields | Interpretation |
|---|---|
| `tick_period_us`, `*_ticks` | Seconds = ticks × tick period ÷ 1,000,000. Use elapsed totals for throughput. A zero tick count is below the available resolution. |
| `read_drive`, `read_bytes`, `read_ticks` | Drive is logged as ASCII decimal, 67 for C, 68 for D, and 69 for E (version 4 onward). Divide bytes by seconds for sequential throughput. Pass 2 immediately rereads the same fixture. |
| `timer_requested_us`, `timer_min_ticks`, `timer_max_ticks`, `timer_total_ticks` | Compare the 30-request mean and min/max to 10, 66.667 and 83.333 ms. The latter two approximate 15 and 12 fps frame periods. |
| `screen_mode`, `display_frames`, `display_ticks`, `display_pixel_changes` | Divide frames by seconds, and check that the sampled pixel changed throughout the run. The test uploads 240 RGB565 scanlines, blits, flushes and reads one screen pixel per frame. Readback samples the Window Server result, with visual confirmation still required. |
| `sound_completed_requests`, `sound_submitted_bytes`, `sound_played_bytes`, `sound_drain_ticks` | A full run submits 100 × 800 bytes at 8,000 samples/s. Compare 80,000 bytes and roughly ten seconds with the driver counter and the audible result. Compare completion and drain timing to estimate buffering. A request or drain timeout returns an error. |
| `ram_*`, `heap_*` | System RAM and current process heap statistics. Record the values alongside the device configuration. |

## Hardware check and open risks

**Partial.** The first original netBook run completed the memory and timer probes. Versions 2 and 3 completed on the netBook. Version 3 captured internal-drive throughput and both display timings. The measurements run serially. They cannot establish sustained playback, usable A/V synchronization, PCM device support or headroom with decoding under concurrent I/O, rendering and audio.

- Confirm the actual screen mode, RGB565 conversion cost and whether backed-up window updates are consistently visible.
- Confirm that the stock sound channel opens on the netBook's installed R5 build, accepts sustained A-law, drains cleanly and exposes a useful sample clock. Evaluate a native PCM route or measure PCM-to-A-law conversion at the audio boundary after results arrive.
- Use device logs to bound usable heap, timer jitter and file throughput across storage types. A clean sequential throughput result leaves interleaved I/O, frame deadlines and drift to later integration tests.

## First netBook run and display fix

The version 1 log confirmed a 640×480 screen in R5 mode 6 (`EColor256`), a 15,625 µs system tick, and 17,768,448 bytes of free system RAM. Thirty observations per timer setting were 1, 5 and 6 ticks for requests of 10, 66.667 and 83.333 ms respectively. Both fixture opens returned `-1` (`KErrNotFound`), so file throughput remains pending. The device reported `WSERV 36` after recording the screen configuration. Display throughput and sound were unavailable in that run.

The benchmark called `RBackedUpWindow::UpdateScreen()` without first calling `MaintainBackup()`. Version 2 enables full backup before activating the window. The R5 SDK accepted and linked the call. The version 2 rerun completed and is recorded below. Look for `phase0_log_version=2` and `complete=1` in the version 2 log. [Window Server panic reference](https://docs.huihoo.com/symbian/s60-5th-edition-cpp-developers-library-v2.1/GUID-35228542-8C95-4849-A73F-2B4F082F0C44/sdk/doc_source/reference/SystemPanics/WSERVWindowServerPanics.html)

## Version 2 netBook rerun

The device log ended with `complete=1`. The Window Server fix let both display and sound probes finish.

| Probe | Actual netBook result |
|---|---|
| Display | 180 iterations in 3,493 ticks (54.58 s, 3.30 iterations/s). The sampled screen pixel changed on 51 of 179 transitions. The test included 240 RGB565 scanline uploads per frame, a blit to the 256-colour window, a flush and a pixel readback. This path misses the 12 fps target. The aggregate timing leaves the costs of upload, blit, and readback unresolved. |
| Audio | The stock driver completed all 100 requests and reported 80,000 bytes played from the 8 kHz mono A-law stream. The measured drain completed after 10.36 s. Audibility and gaps were not reported. |
| Timers | At a 15.625 ms system tick, the 10 ms requests took 1–3 ticks, 66.667 ms requests took 5–10 ticks, and 83.333 ms requests took 6–45 ticks. The last range includes a 703.125 ms maximum. |
| Memory | 17,608,836 bytes free system RAM (16.79 MiB). The benchmark process initially reported 7,956 free heap bytes. |
| File reads | Both fixture opens returned `KErrNotFound`. Throughput remains unmeasured. Use the exact name `CinemaRead.bin` in the root of C: or D:. |

The display result warrants measuring bitmap upload and blit separately and comparing a native `EColor256` staging bitmap. The current elapsed time includes readback overhead. The audio counter is encouraging for A-law output, with audible continuity, PCM handling and synchronized playback still open.

## Version 3 display comparison

Version 3 logs start with `phase0_log_version=3`. Expect two moving stripe passes followed by the same sound probe. The display test runs 180 frames at 320×240 in each staging mode on the same Window Server surface. `bitmap_mode=7` is RGB565 and `bitmap_mode=6` is indexed. The indexed pass maps the same pattern to the SDK's default palette before timing begins.

Compare `display_ticks` and `display_pixel_changes` for the two passes, and check `display_rgb565_status` and `display_indexed_status`. The breakdown records row pattern construction (`display_pattern_ticks`), scanline upload (`display_upload_ticks`), the blit and Window Server flush (`display_blit_flush_ticks`), and the synchronous pixel readback (`display_readback_ticks`). The readback can include waiting for prior server work. Individual calls are quantized by the tick period, so use aggregate times. This pair measures the complete benchmark paths, including their different per-pixel row construction.

Version 3 was cross-built on Synology and the E32 header verified. Device measurements follow.

### Version 3 netBook results

Both display passes returned status 0 on the 640×480 `EColor256` screen. The benchmark logged `complete=1`.

| Per-frame average across 180 frames | RGB565 | Native `EColor256` |
|---|---:|---:|
| Total | 303.82 ms | 21.79 ms |
| Pattern generation | 0.26 ms | 0.09 ms |
| Scanline upload | 7.64 ms | 4.34 ms |
| Blit and flush | 293.49 ms | 17.10 ms |
| Readback | 2.43 ms | 0.26 ms |
| Iterations/s | 3.29 | 45.90 |
| Sampled pixel transitions | 51 of 179 | 63 of 179 |

Native staging improved the measured display workload by about 14×. The bulk of the reduction was in blit and flush, consistent with the RGB565-to-native conversion or a slower Window Server path for mismatched modes. The timing cannot distinguish between those causes. At 15 fps the nominal period is 66.67 ms, leaving 44.88 ms per frame after the isolated indexed display load. The synthetic pattern uses a precomputed palette, so that remainder still needs to cover real colour mapping, decoding, concurrent I/O, audio and scheduling. The pixel sample does not count distinct presented frames.

The internal drive read 8 MiB in 56 ticks (9.14 MiB/s), then 40 ticks (12.80 MiB/s) on the immediate repeat. D: returned `KErrNotFound`. Free system RAM was 8.53 MiB, with the read fixture present. The 30 waits per timer setting were 1, 5 and 6 ticks for requests of 10, 66.667 and 83.333 ms respectively.

Sound returned `-14` (`KErrInUse` per R5 `e32std.h`) before logging capabilities. This points to setup, with the sound channel open the likely failure. The log does not identify what held the resource. Version 2 remains the successful isolated A-law measurement. A rerun with other sound activity stopped can check whether the setup error recurs.

## Drive comparison and version 4

Each successful pass read 8 MiB. The drive letter in the log identifies the fixture location independently of where the executable was launched.

| Submitted log | Fixture drive | Pass 1 ticks / MiB/s | Pass 2 ticks / MiB/s |
|---|---|---:|---:|
| `CinemaPhase0_c.txt` | C: | 43 / 11.91 | 55 / 9.31 |
| `CinemaPhase0_d.txt` | D: | 586 / 0.87 | 416 / 1.23 |
| `CinemaPhase0_e.txt` | C: | 64 / 8.00 | 46 / 11.13 |

Version 3 probed C: and D: explicitly, so the E-labelled run yielded a second C: sample. All three runs completed. Indexed display took 251 ticks for 180 iterations in each run, and the sound driver reported all 80,000 bytes played in 631–632 ticks. The E-labelled run also recorded a 42-tick maximum (656.25 ms) on a 10 ms timer request.

Version 4 adds the explicit E: fixture path. It was cross-built on Synology and the E32 header verified. To measure E:, run with `E:\CinemaRead.bin` present and check for `phase0_log_version=4`, `read_drive=69`, and `read_status=0`. E: device throughput was captured in the follow-up below.

## Phase 1 host AVI parser checks

Run `python3 tests/test_avi.py` from the checkout with a C++ compiler, FFmpeg and ffprobe on PATH. The test runner builds the inspector in a temporary directory with `-std=c++98 -Wall -Wextra -Werror -pedantic`. It generates 320×240, 15 fps Cinepak AVI fixtures with 8 kHz mono PCM, covering both sample widths and both stream orders. It compares dimensions, frame rate, sample format, and each packet's type, file offset and size in order with ffprobe. It also checks odd padding, `rec ` nesting, truncated input, oversized chunk lengths, injected source failures and rejection of multi-RIFF OpenDML.

All three tests passed with GCC 15.2.0 and FFmpeg 8.0.1. The portable parser also compiled to an ARMv4T object with GCC `3.0-psion-98r2` via the Synology MCP custom endpoint (build `87fb7e376cbf4e15a2bef74ee20f5e39`). For that object check, the header and implementation were concatenated into one translation unit because the endpoint stages one source file. Phase 1 did not link or run an EPOC application.

## Phase 2 Cinepak decoder checks

Run the portable parser and decoder suite with:

```sh
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -v
```

The decoder tests compile with strict C++98 warnings and generate deterministic, short 320×240 Cinepak AVI fixtures with FFmpeg 8.0.1. At 12 fps the fixture uses one strip per frame, and at 15 fps it uses four. Both contain keyframes and inter frames. Every decoded RGB24 byte matched FFmpeg's raw output. The host checks also exercise selective grayscale updates, cross-strip inheritance, skipped and repeat blocks, short payloads, uninitialized vector references, bad sizes and output stride guards.

All six host test methods passed with AddressSanitizer and UndefinedBehaviorSanitizer. Leak detection was disabled because the sandbox prevents LeakSanitizer from operating.

GCC `3.0-psion-98r2` compiled the standalone header-plus-implementation probe to an ARMv4T object via the Synology MCP server (build `29d3ae9eb9e94e468c88bcb3af6b3f0d`). The object check did not run the decoder on the netBook. Decoder throughput, colour mapping cost and playback frame deadlines remain unmeasured.

## Phase 3 display probe

Build the probe on the existing Synology SDK container through the dedicated SSH wrapper:

```sh
python3 benchmark/build-over-ssh.py --display
file artifacts/CinemaDisplay.exe
sha256sum artifacts/CinemaDisplay.exe
```

The wrapper sends the probe, backend and header as an archive containing three fixed files. The remote script compiles the two C++ translation units with GCC 3.0 and the Phase 0 MARM ABI flags, links the same SDK startup object and import libraries, and invokes PETRAN. The original build command without `--display` was also rechecked in an isolated output directory. [Display build log](../artifacts/display-build.log)

[CinemaDisplay.exe](../artifacts/CinemaDisplay.exe) is 6,680 bytes. The SDK build and wrapper checked the E32 header. SHA-256:

```text
8ad7869d63053a8c8a3ca07798ace837c2897774dae52e0efc3914923906bfad
```

1. Copy the executable to the netBook and open it from the System screen. Preserve any previous `C:\CinemaDisplay.txt` before launch. The probe replaces that file.
2. Keep the screen unobstructed and watch for a moving 320×240 colour pattern. Record any colour artifacts or error dialog.
3. Retrieve `C:\CinemaDisplay.txt`. A successful run has `display_status=0`, `complete=1`, 180 frames and a positive `display_pixel_changes`. The two deliberately invalid upload calls should return `KErrArgument` (-6) and presentation before a successful upload should return `KErrNotReady` (-18).
4. Convert each timing to milliseconds per frame as ticks × tick period in microseconds ÷ 180 ÷ 1,000. Setup is a one-off timing. Upload includes RGB24-to-index conversion and bitmap scanline writes. Present includes the blit and flush. Readback samples the window and can wait for prior work. Synthetic RGB generation is outside the timed intervals.

**Completed on the netBook with version 3.** This is an isolated display probe. The generated RGB24 pattern bypasses AVI parsing, decoding and audio, so the resulting figures will measure display cost independently of the rest of playback.


### Phase 3 crash investigation

The first netBook launch reported a main-thread `KERN-EXEC 3`. This panic identifies an unhandled exception. The original log was unavailable during diagnosis, so the faulting operation is still unknown. [Symbian kernel panic reference](https://docs.huihoo.com/symbian/s60-5th-edition-cpp-developers-library-v2.1/GUID-35228542-8C95-4849-A73F-2B4F082F0C44/sdk/doc_source/reference/SystemPanics/KernExecPanics.html)

Probe version 2 follows the Phase 0 Window Server setup order, uses a raw heap buffer for the generated RGB input, and flushes progress markers before allocation, display setup, validation, the first upload, present and readback, and cleanup. Setup timings include checkpoint writes in this diagnostic build. The frame timings exclude those writes. Re-run the cross-built image and preserve `C:\CinemaDisplay.txt` even if it ends without `complete=1`. Its last `stage=` line identifies the operation that was about to run. That version was rerun on hardware as described below.


The version 2 log ended at `stage=window_construct`, after successful RGB buffer allocation and screen setup. The mounted executable hash matched the version 2 build. Unlike the working Phase 0 code, the original backend constructed its window-group and window wrappers before `RWsSession::Connect()`. The R5 header shows that Window Server client objects keep a command-buffer pointer. Binding these wrappers before the session has its buffer is the likely cause of the exception.

Version 3 constructs both wrappers after connecting and adds separate `window_group_connect`, `window_construct`, and `window_activate` checkpoints. The updated image cross-built successfully. The netBook rerun confirmed the revised initialization completed successfully.

### Version 3 netBook measurements

The display probe completed 180 frames with `display_status=0` and `complete=1`. The two invalid RGB24 spans returned `KErrArgument` and present-before-upload returned `KErrNotReady` as expected. The sampled screen pixel changed on 77 of 179 transitions. No visual observation was supplied with the log.

| Measured interval | Ticks | Average per frame |
|---|---:|---:|
| RGB24 palette conversion and bitmap upload | 322 | 27.95 ms |
| Blit and flush | 208 | 18.06 ms |
| Pixel readback | 7 | 0.61 ms |
| Sum of timed intervals | 537 | 46.61 ms |

The timed display workload corresponds to 21.45 iterations/s. The setup took 36 ticks (562.5 ms), including the flushed diagnostic checkpoints. Synthetic pattern generation was outside the timed intervals. The measured display cost leaves approximately 20.05 ms per frame at 15 fps or 36.72 ms at 12 fps for decoding, I/O, audio and scheduling. That remaining budget has yet to be verified under concurrent playback.

## Phase 4 audio probe

```sh
python3 benchmark/build-over-ssh.py --audio
file artifacts/CinemaAudio.exe
sha256sum artifacts/CinemaAudio.exe
```

The existing Synology SDK compiled the audio probe, portable converter and R5 backend with GCC `3.0-psion-98r2`, linked the E32 image with the MARM startup object and converted it with PETRAN. [Audio build log](../artifacts/audio-build.log)

[CinemaAudio.exe](../artifacts/CinemaAudio.exe) is 6,792 bytes and its E32 header was verified. SHA-256:

```text
f250ecaf287089d7f6ea274bda318a8d93c7990a2a4b56051a9c4cc641c3f8e9
```

The seven host test methods passed. The PCM test verifies capacity and odd-byte error handling, exact G.711 boundary codes, and all 65,536 PCM16 input values plus all 256 PCM8 values. FFmpeg 8.0.1 decodes the resulting A-law codes. Every reconstructed sample falls within the corresponding quantization half-step of the input.

### Manual netBook run

1. Preserve any previous `C:\CinemaAudio.txt`. The probe replaces it. Close other sound applications, set an audible volume and run the executable from the System screen.
2. Listen for a roughly ten-second tone and a roughly one-second tone. The first is generated as PCM16 and the second as PCM8. Record missing sound, gaps, or playback that continues after the probe ends.
3. Copy `C:\CinemaAudio.txt` off the device. Expect `audio_log_version=1`, `odd_pcm_status=-6`, `concurrent_submit_status=-14` and `played_after_cancel=0`. The two stream groups should finish with `stream_status=0` and accepted/played counts of 80,000 and 8,000 respectively. `audio_status=0` and `complete=1` mark a successful run. Preserve any partial log.
4. Calculate elapsed time as ticks × tick period. Compare the acceptance and drain times to see how much audio was buffered after the final request. An `audio_status=-14` immediately after `stage_open` indicates the stock sound channel was busy.

**The asynchronous backend completed on the netBook.** The log confirms callback delivery, cancellation, restart and complete drain. Audible continuity and A/V clock behaviour during playback remain open.

### Phase 4 netBook run

The executable on the card matched the Phase 4 build hash. `CinemaAudio.txt` recorded `audio_status=0` and `complete=1`. The two deliberate invalid submissions returned the expected errors, and cancellation reset the played counter to zero.

| Source PCM | Completed requests | Accepted and played samples | Acceptance time | Time through drain |
|---|---:|---:|---:|---:|
| 16-bit | 100 | 80,000 | 9.781 s | 10.203 s |
| 8-bit | 10 | 8,000 | 1.047 s | 1.469 s |

The driver reported a 3,200-byte buffer. The interval from final acceptance to observed drain was 27 ticks (421.875 ms) for both streams. The largest observed request durations were 35 and 36 ticks. These timings include driver buffering and the scheduler, and do not measure acoustic latency. No listening observation accompanied the log.

### Display repeat and E: storage measurement

`CinemaDisplay_e2.txt` contains a successful version 3 display run. Its 180 frames took 323 upload, 209 present and 6 readback ticks, or **46.70 ms per frame** across the timed intervals. The C-labelled baseline was 46.61 ms. Both recorded 77 sampled pixel changes. The executable's launch location and display timing are distinct from file-read throughput.

The version 4 `CinemaPhase0.txt` on the same volume also recorded successful 8 MiB sequential reads from D: and E:. D: took 463 and 402 ticks (1.11 and 1.27 MiB/s). E: took 393 and 385 ticks (1.30 and 1.33 MiB/s). These are independent sequential-read measurements.

## Phase 5 integrated player

```sh
python3 benchmark/build-over-ssh.py --play
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -v
python3 tests/make_playback_fixtures.py /tmp/cinema-playback-fixtures
```

The Synology build compiled the portable core and EPOC adapters with GCC `3.0-psion-98r2`, linked against the installed R5 MARM release SDK and verified the resulting E32 image. [Player build log](../artifacts/play-build.log)

The version 1 executable on the Phase 5 branch is 21,864 bytes. SHA-256:

```text
a83d251d88d146433b23ac983bbb41eeec38b02a7f0d73bc51dbcc94d6d3dbcd
```

All eight host tests passed, including frame deadlines for 12, 15 and 30000/1001 fps, late-frame decisions and arithmetic limits. The generated 12-second clips contain 144 and 180 video frames, respectively, and 96,000 PCM samples each. Every RGB24 frame matched FFmpeg when passed through Cinema's parser and decoder on the host.

### Manual playback check

1. Start with `Cinema-12fps.avi`. Copy the clip as `Cinema.avi` to the root of C:, D: or E: on the netBook. The launcher tries those drives in that order. Ensure the intended copy is the first one found. Preserve any previous `C:\CinemaPlay.txt`.
2. Run `CinemaPlay.exe` from the System screen with other sound applications closed. Watch for moving video and a white flash in the upper-left corner paired with a beep every two seconds. Note any visible lead or lag, audio breaks, unexpected pauses or display corruption.
3. Save `C:\CinemaPlay.txt` before repeating with `Cinema-15fps.avi`. Search for `play_status=0`, `complete=1`, the expected decoded frame count and `audio_played=96000`. Report `frames_presented` and `frames_dropped` separately. Presentation means Window Server accepted the blit. `max_present_late_samples` converts to milliseconds at eight samples per millisecond and measures lateness through the flush, without measuring LCD or speaker latency. `audio_empty_observations` counts polls where the played count caught up with accepted samples before end-of-stream. It does not by itself establish an audible underrun.
4. Save partial logs on error. The flushed `stage_entered` codes identify file parsing (0), allocation (1), display (2), audio (3), first-frame preparation (4), playback (5) and drain completion (6).

**Integrated hardware playback completed on the netBook.** The bring-up runs below measure frame delivery and audio drain. Sustained performance across representative material and acoustic/visual sync remain Phase 6 work.

### Phase 5 netBook playback logs

All six runs reached stage 6 with `play_status=0` and `complete=1`. The driver reported 96,000 accepted and played samples and zero audio-empty observations in every run. The table uses the input drive and frame rate recorded by the player. Output fps divides presentations by the logged elapsed playback time, which ranged from 11.78 to 11.83 seconds for the nominal 12-second clips.

| Log suffix | Actual input | Decoded | Presented | Dropped | Output fps | Max present lateness |
|---|---|---:|---:|---:|---:|---:|
| `c_12fps` | C: at 12 fps | 144 | 142 | 2 | 12.05 | 93.4 ms |
| `c_15fps` | C: at 15 fps | 180 | 168 | 12 | 14.24 | 91.4 ms |
| `d_12fps` | D: at 12 fps | 144 | 137 | 7 | 11.60 | 107.8 ms |
| `d_15fps` | D: at 15 fps | 180 | 86 | 94 | 7.27 | 86.4 ms |
| `e_12fps` | D: at 12 fps | 144 | 140 | 4 | 11.85 | 99.4 ms |
| `e_15fps` | D: at 12 fps | 144 | 120 | 24 | 10.15 | 112.4 ms |

The E-labelled runs opened D: because the player tries C:, D:, then E:. Both opened a 12 fps file. To isolate E:, leave the test clip only at `E:\Cinema.avi` and check for `input_drive=69` and the intended `video_rate`. The 12 fps C: run was close to full delivery, and the 15 fps D: run dropped more than half its frames. No run presented all source frames. The data does not isolate the cause of the storage-dependent difference. The integration log does not time file reads separately. There is no accompanying flash/beep observation, and neither driver drain nor blit timestamps establish acoustic/visual sync.

## Phase 6 optimized build

```sh
python3 benchmark/build-over-ssh.py --play
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -v
python3 tests/make_playback_fixtures.py /tmp/cinema-playback-fixtures
mkdir -p /tmp/cinema-sustained-fixtures
for fps in 12 15; do
    ffmpeg -nostdin -v error -stream_loop 4 \
        -i "/tmp/cinema-playback-fixtures/Cinema-${fps}fps.avi" -map 0 -c copy \
        "/tmp/cinema-sustained-fixtures/Cinema-${fps}fps-60s.avi"
done
```

[CinemaPlay.exe](../artifacts/CinemaPlay.exe) is 23,472 bytes. The Synology GCC 3.0 build linked and converted the R5 executable and verified its E32 header. SHA-256:

```text
9f7b643a35023c15553cdbda4a914c96faf2e295ec2739e3aba8cecf013d0d1f
```

All eight host tests passed. The Cinepak cases also passed under AddressSanitizer and UndefinedBehaviorSanitizer with sandbox-incompatible leak detection disabled. The host suite checks indexed output against a separate palette pass over FFmpeg's RGB24 output at 320×240, 12 and 15 fps. It also checks indexed selective updates, repeat frames, inherited codebooks and row guards. The supplied 60-second files repeat the original Phase 5 fixtures five times without re-encoding. Both passed a host parser and indexed decoder run, reproducing their declared frame and PCM sample counts. The palette table in the test is synthetic, so this verifies equivalence of the two mapping orders. Visual colour quality remains a device check. [Build log](../artifacts/play-build.log)

### NetBook comparison procedure

1. Repeat the two 12-second Phase 5 fixtures on the same drives with version 2. On each drive, place the new executable and intended clip there, rename the clip to `Cinema.avi`, and launch that copy. Check `play_log_version=2`, the reported `input_drive` (67 for C:, 68 for D:, or 69 for E:), and the actual `video_rate`. The launcher prefers its own drive, with fallback if the fixture is absent.
2. Repeat with the 60-second fixtures. The 12 fps clip contains 720 frames and the 15 fps clip contains 900. Each contains 480,000 audio samples. Save `C:\CinemaPlay.txt` after every run. Record whether each flash and beep appear aligned and whether playback has noticeable gaps.
3. Compare frames presented and dropped, maximum presentation lateness, audio samples played, and elapsed time. The new `video_read_ticks/calls` and `audio_read_ticks/calls` are cumulative file-server reads, including startup. The `*_cached_payload_bytes` fields show cache reuse. Decode timing now includes palette lookup for changed codebook entries. Upload timing now covers indexed scanline staging.

**Optimized hardware measurements are recorded below.** The previous six logs are the baseline. The 60-second synthetic tests establish the measured baseline. Representative real footage remains unmeasured.

### Phase 6 serial runs from E:

PLPTools deployed the optimized executable to E: and verified the transferred binary against the host SHA-256. The four existing fixtures ran from E: at their intended rates. The original fixture names were restored after each run. Each report recorded `input_drive=69`, `play_status=0`, `complete=1`, and zero audio-empty observations.

| Fixture | Frames presented | Dropped | Audio samples played |
|---|---:|---:|---:|
| 12 fps, 12 seconds | 142/144 | 2 | 96,000 |
| 15 fps, 12 seconds | 178/180 | 2 | 96,000 |
| 12 fps, 60 seconds | 720/720 | 0 | 480,000 |
| 15 fps, 60 seconds | 895/900 | 5 | 480,000 |

The 60-second synthetic 12 fps fixture reached full frame delivery. The 15 fps fixture still missed five presentations. These runs verified video submission and audio driver drain. PLPTools did not observe the display or speaker, so flash/beep alignment was checked separately in the native app. Reports are in `artifacts/netbook/phase6-e/`.

## Phase 7 app and converter

The native EIKON application, resource file and playback worker cross-built on Synology. The E32 headers match their application and executable UIDs, the app exports its factory at ordinal 1, and the SIS contains all three verified payloads. The SDK's MakeSIS produced an installer identified by the host as a Psion Series 5 Application Installer. [Build log](../artifacts/app/build.log)

All nine host tests passed. The converter suite covers a silent source and a source with a short 44.1 kHz soundtrack. Both outputs are 320×240 Cinepak AVI at the requested frame rate. Each one-second fixture has exactly 8,000 mono PCM samples at 8 kHz, with silence for missing or ended audio.

PLPTools transferred the SIS to `E:\Cinema.sis` and verified it by reading the file back. **Native installation, launch and playback were confirmed on the netBook with version 0.1.1.** Stop and Close were confirmed with 0.1.2. The user also confirmed replay after Stop and successful removal through Add/Remove. Prior Phase 6 device runs used the standalone player. See the [native app checklist](native-app.md) for reproduction.

### EIKON file picker crash

On Cinema 0.1.0, File → Open produced `USER 22` on the netBook. The panic indicates an out-of-range position in an 8-bit descriptor. Cinema passed an empty path to the R5 dialog, while the working PatiSonic picker supplies a drive-qualified path. An empty starting path is the likely trigger. [USER panic reference](https://docs.huihoo.com/symbian/s60-5th-edition-cpp-developers-library-v2.1/GUID-35228542-8C95-4849-A73F-2B4F082F0C44/sdk/doc_source/reference/SystemPanics/UserPanics.html)

Cinema 0.1.1 seeds the picker with C: on first use and remembers the selected folder. It checks the AVI extension after the dialog returns. The new SIS cross-built, its resource and payload checks passed, and PLPTools transferred it to `E:\Cinema-0.1.1.sis`. The user confirmed that the updated native app opened and played a 60-second clip from E:. The report did not specify the frame rate, frame counts or perceived A/V sync.

### EIKON menu visibility

On 0.1.1 the playback window covered the File menu. The worker uses a separate foreground Window Server group and originally placed the video at `(0, 0)`. Version 0.1.2 places native-app video in the right half of the 640×480 display, vertically centered, leaving the left File menu area clear. Standalone benchmark placement remains at the origin. The native SIS cross-built successfully and was transferred and verified through PLPTools at `E:\Cinema-0.1.2.sis`. The user confirmed Stop and Close work on the netBook.

The user confirmed that the flashes and beeps appeared aligned near the beginning and end of the 60-second 12 fps clip from E:. This was a visual and listening check. The measured zero-drop result comes from the separate standalone run.

## Cinema 0.2.0 controls and AVI recognizer

The native app and optional AVI recognizer cross-built on Synology. The build verified the E32 UIDs, the File menu resource and the exact binary payloads of both SIS packages. The PCM host test covers mute, 50% gain, an invalid gain, and compatibility at the original 100% setting.

Device checks for this update are pending. First install the controls update and test file information, buttons, dragging, all four zooms, tap-to-exit at full display, volume and Stop. Start at 1:1 when comparing frame delivery to the earlier benchmark. Window Server scaling costs at half and double size are unmeasured. Install the recognizer after checking the app, then open a known-good fixture directly from System. Also verify that an AVI with another codec is left available to its ordinary handler. Test Add/Remove for the recognizer independently.

### Cinema 0.2.0 silent exit

Opening a fixture through the 0.2.0 GUI closed the app without displaying video or a visible error. The 0.2.1 diagnostic build flushes GUI checkpoints to `C:\CinemaUi.txt` and worker checkpoints to `C:\CinemaWorker.txt`. It defers metadata redraws and records file-open leaves and process exit status. These changes do not establish the cause. The last GUI stage and any worker log are needed from a rerun.

The 0.2.1 device log recorded `inspect_result=0` and stopped before the metadata checkpoint. No worker log was produced. Version 0.2.2 removes the custom heap cleanup callback from GUI header inspection, closes the file directly through its cleanup-stack entry, and avoids calling Stop when the worker is inactive. It adds checkpoints around input close and path storage. The new path cross-built on Synology and awaits the same fixture test.

Version 0.2.2 closed the AVI and stored the path, then panicked with `USER 22` at the metadata checkpoint. The worker log on the device was version 201 and therefore does not describe that launch. Version 0.2.3 bounds the filename copy by both the selected name's length and the panel buffer's capacity, eliminating the out-of-range descriptor slice. It also logs the current worker's settings-open return code. The revised SIS cross-built successfully. The user confirmed that opening the fixture and selecting zoom levels worked on the netBook.

## Cinema 0.2.4 indexed zoom

The player update cross-built on Synology. All ten host tests passed, including index preservation and row bounds for half-size, doubling, and mapped scaling. The worker log records initial and final zoom, elapsed ticks, frame delivery, and upload/present totals. Upload includes scaling. Presentation uses an unscaled indexed blit. The controls and recognizer use the existing interfaces.

PLPTools transferred and read back `E:\Cinema-0.2.4.sis`. The two isolated display probes used the same 48 changing frames per zoom setting. Both completed and sampled 47 pixel transitions in each mode. Timings below sum upload (including any software scaling), present/flush and pixel readback. Pattern generation and one-time zoom setup were outside the timed interval.

| Zoom | Original Window Server scaling | Native indexed scaling | Speedup |
|---|---:|---:|---:|
| 0.5:1 | 95.05 ms/frame | 20.51 ms/frame | 4.63× |
| 1:1 | 29.62 ms/frame | 29.62 ms/frame | 1.00× |
| 2:1 | 570.96 ms/frame | 88.54 ms/frame | 6.45× |
| Full screen | 568.68 ms/frame | 88.54 ms/frame | 6.42× |

At 640×480 the measured isolated display path is about 11.3 iterations/s and still exceeds the 83.3 ms budget for 12 fps. The user confirmed that the 0.2.4 device test passed. Integrated frame rates at the new zooms were not reported. The host reports are in `artifacts/netbook/indexed-zoom-9zpkv37c/`.

## Cinema 0.2.5 direct FBS bitmap writes

All ten host tests passed and the installer and matching display probe cross-built on Synology. PLPTools uploaded and read back `C:\Cinema-0.2.5.sis`. The updated probe completed on the netBook with 48 direct uploads and 47 sampled pixel changes in each doubling mode. The comparison uses the 0.2.4 scanline probe and the same 48-frame workload.

| Zoom | 0.2.4 scanlines | 0.2.5 locked bitmap writes |
|---|---:|---:|
| 2:1 | 88.54 ms/frame | 87.89 ms/frame |
| Full screen | 88.54 ms/frame | 86.59 ms/frame |

Totals include upload, blit/flush and pixel readback. Upload alone took 23.11 ms at 2:1 and 21.81 ms at full screen, compared to 21.48 ms and 20.51 ms with scanlines. The slight total improvement does not establish a faster upload path. Blit/flush still accounts for roughly 64 ms per frame. The isolated path remains above the 83.3 ms budget for 12 fps before decoding or audio. Integrated playback is pending. [Direct probe log](../artifacts/netbook/direct-zoom-xhd1ihco/CinemaScaleDirect.txt)

## Cinema 0.2.6 dirty-region blits

The ARM app and probe cross-built on Synology. All eleven host tests passed, including accumulation of dirty bands across discarded presentations, repeat packets, and reset after presentation. PLPTools uploaded and read back `C:\Cinema-0.2.6.sis`.

The netBook probe compared full and partial blits using the same two moving rectangles at 2:1, covering 8.33% of the image. Both passes sampled 47 pixel transitions across 48 frames. The partial path performed 48 region updates.

| Operation | Full frame | Dirty regions |
|---|---:|---:|
| Upload | 23.76 ms/frame | 22.14 ms/frame |
| Present and flush | 63.80 ms/frame | 14.00 ms/frame |
| Total including readback | 87.89 ms/frame | 36.46 ms/frame |

This is a 2.4× display speedup for sparse changes. Upload still stages the whole bitmap. Integrated AVI playback has not yet been measured with this version, and clips that change much of the screen will fall back to full-frame blits. The worker logs `partial_presents` and `unchanged_presents`. [NetBook log](../artifacts/netbook/dirty-zoom-_rqwqgao/CinemaScaleDirty.txt)

### Integrated 0.2.6 playback at 2:1

A standalone build with initial zoom set to 2:1 and added presentation counters was launched over PLPTools. Both 60-second fixtures were read from E:. Their original names were restored after the runs.

| Run | Decoded | Presented | Dropped | Audio played | Status |
|---|---:|---:|---:|---:|---|
| 12 fps | 720 | 441 | 279 | 480,000 | Complete |
| 15 fps, first attempt | 285 | 133 | 152 | 151,800 | `KErrCorrupt` during playback |
| 15 fps, retry | 900 | 434 | 466 | 480,000 | Complete |

The complete runs averaged 7.53 and 7.42 presentations per logged second. Neither produced a partial or unchanged presentation. Both reported zero audio-empty observations. The first 15 fps error did not reproduce on retry. The log lacks the failing playback operation, so the cause is unresolved. The serial link also dropped during collection. Reconnecting allowed recovery of both complete reports. [Run reports](../artifacts/netbook/play-2x-026-d0b9hv98/)

A host replay inspected damage independently for each source frame. Neither fixture met the existing partial-blit conditions. On the 12 fps file, 630 of 720 frames exceeded the rectangle limit and 89 exceeded the area limit. On the 15 fps file, 795 of 900 exceeded the rectangle limit and 104 exceeded the area limit. The first frame of each clip required a full refresh. In a host-only experiment, repeatedly merging the adjacent pair that added the least pixel area, up to 8 rectangles and within the existing 50% budget, made 570 and 745 source frames eligible respectively. These counts do not account for damage accumulation across dropped frames or measure netBook performance.

## Cinema 0.2.7 fast full screen

`python3 app/build.py` cross-built the app and worker with the Synology ER5
SDK and GCC 3.0 at `-O2`. The app uses the R5 EIKON menu observer. The worker
uses `ScreenInfo` from `euser.lib` and the existing Window Server, bitmap and
graphics libraries. [Build log](../artifacts/app/build.log)

`PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -v` passed
all 11 host tests, including the FFmpeg reference comparisons. PLPTools
uploaded `C:\Cinema-0.2.7.sis` and verified the transfer byte for byte.
It also confirmed both 60-second fixtures on E:. The installer SHA-256 is
`cdbc0555fa163aa88114a37803401ec13e4a0c6206a12ad186ba02f3a5731301`.
Direct LCD rendering and UI transitions are pending measurements on the netBook.

1. Install the SIS and run `E:\Cinema-12fps-60s.avi` with ordinary full screen.
   Preserve `C:\CinemaWorker.txt` immediately after completion.
2. Repeat with **Fast full screen (netBook)**. Allow the clip to complete without
   switching modes and preserve the new log. Repeat both runs with
   `E:\Cinema-15fps-60s.avi`.
3. Compare `frames_presented`, `frames_dropped`, audio completion and lateness.
   Expect 720 and 900 decoded frames respectively, and 480,000 played audio
   samples per complete run. A positive `direct_lcd_frames` establishes that
   the process used the LCD path. A zero count can indicate fallback, even
   when playback succeeds. Judge visible artifacts and audible sync on-device.
4. In a separate run, open the menu during fast playback, tap the video to
   leave full screen, switch away and back, and suspend and resume. Check for
   redraw artifacts, including when a system overlay retains Cinema's focus.

### 12 fps zoom and menu run

The user played the 60-second fixture from E:, changed zoom levels and opened
the menu several times. Cinema 0.2.7 started at 1:1 and ended at 2:1. The
worker completed successfully, decoded 720 frames, presented 593 and dropped
127. It reported 480,000 played audio samples. Both `direct_lcd_frames` and
`lcd_verification_failures` were zero. The log does not show whether fast
full screen was selected or whether a prerequisite prevented the LCD check.
The mixed-zoom run cannot establish the fast mode's frame rate or the visual
result of the menu transitions. The UI log was still held open by Cinema
when PLPTools retrieved the worker log.

### Fast full-screen run and redraw issues

The subsequent worker log from the original netBook recorded 900 decoded
frames, 897 presented, 3 dropped, 865 presented directly to the LCD, zero
LCD verification failures and 480,000 played audio samples. The worker
exited successfully in fast full screen. The frame and audio totals match
the 60-second 15 fps fixture, though the log does not capture the filename.
The user observed that the video covered menus during playback and that the
final frame stayed on screen after playback, hiding the UI. Fast full screen
therefore remains experimental even though the direct LCD path engaged.
Cinema still held the UI log open when PLPTools retrieved the worker log.

## Cinema 0.2.8 display handoff checks

1. Start the 12 fps fixture from E: and select **Fast full screen (netBook)**.
   Press Menu while the video is playing. Check that the entire menu stays
   visible while audio continues. Dismiss it, then use Zoom to show the
   video again. Repeat from ordinary full screen.
2. Select fast full screen again and allow playback to finish. Check that
   the final frame disappears, including outside the Cinema client area,
   and that the controls become visible. Repeat using **Stop** after
   opening the menu. Switch away and back during fast playback and check
   the ordinary 1:1 fallback.
3. Preserve `C:\CinemaWorker.txt` after completion and close Cinema before
   collecting `C:\CinemaUi.txt`. Check for `video_hidden=1` and
   `ui_redrawn=0` in the UI log. The worker distinguishes `frames_hidden`
   from late frames and records `direct_lcd_frames` and `audio_played`.

The Synology ER5 ARM build succeeded with `python3 app/build.py`. All 11
host tests passed. PLPTools uploaded and verified `C:\Cinema-0.2.8.sis`
byte for byte. The menu and end-of-playback redraw checks are pending on
the netBook.

## Cinema 0.2.9 menu dismissal

On the original netBook, 0.2.8 kept the menu visible but left video hidden
after menu dismissal until the user changed zoom or restarted playback.
With 0.2.9, open and dismiss the menu using the 12 fps clip in both 1:1 and
fast full screen. Allow a few seconds with the menu open. Confirm that
video stays hidden while the menu is visible, then returns at the current
playback position without a zoom change. Fast full screen should return
at 1:1. Compare the transition with `video_resumed_after_menu` in the UI
log and verify natural completion and Stop still restore the controls.

The Synology ER5 ARM build passed, all 11 host tests passed, and PLPTools
verified the byte-for-byte transfer of `C:\Cinema-0.2.9.sis`. The user confirmed on the original netBook that video resumes correctly
after dismissing the menu, without changing zoom or restarting playback.

### Cinema 0.2.9 baseline evidence

The most recent 0.2.9 worker log collected over PLPTools was a 12-second
15 fps run with menu or zoom interaction. It recorded 180 decoded frames,
114 presented, 64 deliberately hidden, two late drops, and 39 direct LCD
frames. All 96,000 audio samples were played and the worker exited with
status zero. The UI log was still open. This run establishes that the
LCD path engaged in 0.2.9 but does not measure uninterrupted throughput.
[Worker log](../artifacts/netbook/baseline-029-h8f610w_/transfer/CinemaWorker.txt)

Use the existing 60-second fixtures for throughput and
`E:\Cinema-15fps-5min.avi` for the extended sync check. The five-minute
fixture is a simple grid with an aligned white flash and 880 Hz tone
every five seconds. Each marker lasts 200 ms. FFmpeg decoded all 60
markers at the expected frame and sample boundaries. The Cinema parser
reported 4,500 Cinepak frames and 2,400,000 samples of 8 kHz mono PCM.
The simple image keeps the transfer manageable and is intended for drift
checks. Throughput on moving clips is measured with the existing fixtures.

On the netBook, observe the first and last flash/tone pairs with fast
full screen enabled. Record whether either signal visibly or audibly
leads the other. Preserve the final worker log and compare its frame and
sample totals with the fixture totals. Playback counters alone cannot
measure LCD and speaker latency.

The 0.2.9 60-second 12 fps run decoded all 720 frames. It presented 677,
including 676 direct LCD frames, dropped 8 late frames and deliberately
hid 35 during the menu handoff. All 480,000 audio samples played and the
worker exited successfully. No LCD verification failures were recorded.
[12 fps worker log](../artifacts/netbook/baseline-029-60s-qbqldz1d/transfer/CinemaWorker.txt)

The 0.2.9 60-second 15 fps run decoded all 900 frames. It presented 875,
including 868 direct LCD frames, dropped 8 late frames and deliberately
hid 17 during the menu handoff. All 480,000 audio samples played and the
worker exited successfully. No LCD verification failures were recorded.
Both one-minute runs include the switch into fast full screen, so the
total presentation counts include frames deliberately hidden for the
menu and frames presented before direct drawing engaged.
[15 fps worker log](../artifacts/netbook/baseline-029-15fps-6kx9c1vv/transfer/CinemaWorker.txt)

The full-size PLPTools upload disconnected. The same fixture was staged
as an 88,454-byte packed file and expanded on the netBook. The expander
reported status zero after checking the unpacked content, and PLPTools
confirmed the resulting file size of 5,995,230 bytes.

The five-minute 0.2.9 run decoded all 4,500 frames and presented 4,461,
including 4,458 direct LCD frames. It dropped 8 late frames and deliberately
hid 31 during the menu handoff. The worker reported all 2,400,000 audio
samples played, no LCD verification failures and a successful exit. The
UI log records successful hide, automatic resume, and repaint at exit.
Visual and audible observations are recorded separately from these counters.
[Worker log](../artifacts/netbook/baseline-029-5min-8yi_6ied/transfer/CinemaWorker.txt)
[UI log](../artifacts/netbook/baseline-029-5min-8yi_6ied/transfer/CinemaUi.txt)

The user observed that the beep and blink were in sync during the
five-minute run on the original netBook. This was an on-device visual and
audible check. Stop, task switching, and suspend/resume still need
dedicated checks for the 0.2.9 baseline.

## Cinema 0.3.0 focus, pause and volume checks

The user confirmed that 0.2.9 menu show/hide and Play/Stop worked. Switching
apps could leave video visible over other apps, the selected volume was
inaudible as a change, and Play did not pause playback. Suspend/resume
was not tested.

1. With the 60-second clip playing, switch to another application from
   both 1:1 and fast full screen. Confirm the other application is unobstructed
   and that Cinema's picture returns at 1:1 when switching back from fast full
   screen. The worker log reports `focus_hides`.
2. Pause for several seconds, then resume. Verify that sound stops after
   queued audio drains, the picture freezes, and playback resumes from
   that point. Repeat with Ctrl+P and test Stop while paused. The worker
   reports `pause_count` at natural completion.
3. Test volume on a clip with audible sound. Compare full volume, a few
   downward steps, mute and unmute. The UI logs `volume_requested`. The
   worker reports `volume_changes` and `volume_final` for newly submitted
   buffers. Repeat one volume command from the Audio menu while using
   fast full screen.
4. Check menu dismissal, natural completion and suspend/resume on the short
   fixture. Re-run the 60-second 15 fps test after confirming focus behavior
   to measure any overhead from the additional foreground checks.

The Synology ER5 ARM build passed at `-O2`, all 11 host tests passed,
and PLPTools verified `C:\Cinema-0.3.0.sis` byte for byte. The new
controls and focus behavior remain to be confirmed on-device.

## Cinema 0.3.1 compact layout and native volume

The user confirmed that 0.3.0 fixed application switching and that pause
worked. Volume was still too low. PatiSonic's log showed the netBook
accepted numeric driver volume with a maximum value of 7. The test
`output.avi` measured -13.5 dBFS mean with peaks at 0 dBFS on the host.

On 0.3.1, verify the controls fit in the compact panel and a 320×240
clip opens at 160×120 next to it. Try 100% and compare audibly with a
lower setting and mute. Finish a run at 100% and check for
`driver_volume_max=7`, `driver_volume_status=0`,
`driver_volume_mode=4` and `driver_volume_value=7` on this netBook.
Check that pause/resume and switching away from the small view still
work, and that menu dismissal restores fast playback at the small zoom.

The 0.3.1 ARM build passed at `-O2`, all 11 host tests passed, and
PLPTools verified `C:\Cinema-0.3.1.sis` byte for byte. The new panel
and Cinema's driver volume on this device remain to be checked.

## Cinema 0.3.2 optional full-screen borders

Play a 320×180 clip such as `output.avi` and choose **Zoom → Full screen**.
Toggle **Black borders** on and off. On a 640×480 netBook the centered
picture is 640×360, so there should be 60 black pixels above and below it
when the option is on. Verify that the menu, a smaller zoom, switching apps
and playback completion remove the border along with the video window.
Repeat with a 320×240 clip to confirm that the toggle leaves the picture
unchanged when it fills the LCD. The border is a Window Server blank
window behind the video, with no additional framebuffer writes.

The 0.3.2 ARM build and all 11 host tests passed. PLPTools verified
`C:\Cinema-0.3.2.sis` byte for byte. The border appearance and Window
Server handoff checks remain to be confirmed on-device.

## Cinema 0.3.3 linked windows and playback indicators

The pre-change screenshot from C: shows the player canvas beside the
controls and a second button row for volume. See [the approved wireframe
and plan](ui-plan.md). The 0.3.3 build implements the player panel,
docking, shortcuts, and indicators. The playlist is the next phase.

1. Open a 320×240 clip. Confirm the canvas starts at 160×120 above the
   left edge of the panel. Drag the title near all four work-area edges.
   The canvas and panel should stay together without losing the buttons.
2. Check Ctrl+M and Ctrl+Shift+M in both directions. Larger windowed
   zooms are available only when the panel and canvas fit together.
   Space and Enter toggle pause. Esc stops while the player has focus.
   In a menu or file dialog the same keys should act on the open UI.
3. Check that the progress indicator advances during playback, freezes
   on pause, and resets when a clip starts. Compare the total with the
   clip duration. Tap across the volume meter, check the displayed
   percentage, and try mute using Ctrl+U.
4. Verify menu dismissal, switching apps and the optional black bars in
   full screen. Re-run the sustained 12/15 fps fixtures to check display
   and timing with UI refreshes.

## Cinema 0.3.4 file-open descriptor fix

The 0.3.3 UI drew successfully on the netBook and panicked with USER 22
after selecting a clip. Its trace stopped at `display_metadata`, before
`metadata_filename_set`. The new layout requested a 96-character prefix
even for shorter filenames. Restore the bounded descriptor copy from the
previous build. Reopen a short filename and check that metadata appears
and playback starts. Verify that long filenames are clipped in the panel.

## Cinema 0.3.5 canvas dragging and five-second seeking

The user confirmed that 0.3.4 opens files successfully. The 0.3.5 build
makes the docked canvas draggable, enables black borders by default,
and adds the arrow keys for volume and seeking. Seeking uses the same
8 kHz sample target for audio and video. Forward seeks continue decoding
from the current Cinepak state when possible. Backward seeks reconstruct
that state from the start in batches while servicing menu and window
requests. The device latency of reconstruction is unmeasured.

1. Drag the canvas at 0.5:1 and 1:1, including toward the edges. Compare
   with dragging the title bar and check the canvas remains docked.
2. Open a widescreen clip in full screen and check for black borders
   without enabling the option manually. Switch apps to check the borders
   disappear with the playback window.
3. Press Up and Down during playback and check the percentage and audible
   response. Try Right and Left within the first minute, near the end, and
   while paused. Use the flash/tone fixture to check A/V sync after seeking.
   Confirm that repeated seeks, Stop during a seek, and resuming from a
   paused seek work. The UI logs requested sample positions and the worker
   logs completed seeks.
4. Repeat the 12/15 fps runs without seeking before proceeding to playlist
   integration.

The ER5 ARM build and all 11 host tests passed. PLPTools verified
`C:\Cinema-0.3.5.sis` byte for byte. Canvas dragging, the default black
borders and seek behavior are pending device checks.

## Cinema 0.3.6 canvas drag and playlist

The user reported that dragging the canvas still had no effect in 0.3.5.
Unlike the title bar, the worker's video window did not request ER5 drag
events. The 0.3.6 canvas now enables the same event filter and reports
`canvas_drag_updates` in the worker log.

1. Drag the video at 0.5:1 and 1:1, then drag the title bar. Verify the panel
   and canvas stay snapped near each edge. Check that opening menus and
   leaving full screen still hand drawing back to Window Server.
2. Open **File → Playlist** or use Ctrl+L. Add two known-good AVIs. Test
   Enter, double-tap, Prev, Next, and Remove. Let an item finish to check
   automatic advance and confirm Stop leaves the queue in place.
3. Close and reopen Cinema to check queue order, selection, and the last
   folder. If an entry points at an unavailable drive, check that selecting
   it reports the error and the queue remains usable.
4. Switch to full screen with the pane open, then try the player
   shortcuts. Repeat the 12/15 fps playback checks and verify seeking
   remains synchronized.

The ER5 ARM build and all 11 host tests passed. PLPTools found no
connected device on two attempts, so 0.3.6 was retained locally for
deployment. Canvas dragging and playlist behavior are unverified on
the netBook.

## Cinema 0.3.7 playlist and zoom follow-up

The 0.3.6 UI log showed volume and zoom events but no seek requests.
The available worker log ended at playback startup, so the report
does not establish the result of a seek that reached the worker.
0.3.7 handles cursor scan codes as well as translated key codes.
Both player and playlist route Left and Right to seeking. The File
menu offers the same actions for a separate check of the worker.
A paused seek keeps a pending repaint if the menu still hides video.

1. Open the playlist, use Ctrl+I, and confirm the rows use 8-point Arial.
   Test Up and Down at both ends of a multi-item list and confirm the
   volume does not change.
2. Seek both directions from the player, with the playlist open, and
   from the File menu, during playback and while paused. Check the
   displayed time, picture, and beep/flash sync. Collect the UI's
   `seek_requested_samples` and worker's `seek_count`.
3. Cycle Zoom from 0.5:1 through 1:1 and 2:1. Tap a centered 2:1 canvas
   to exit. Select zoom again and let a clip finish and the next
   playlist item start. Check the retained zoom, including fast full
   screen after a foreground or menu handoff.
4. Open About and check the version, ARM build, credits and license
   notice. Verify the installed full MIT license and repeat the
   12/15 fps playback and suspend/resume checks.

The ER5 ARM build passed at `-O2`, all 11 host tests passed, and the
SIS build confirmed it contains the MIT text. PLPTools transferred
`C:\Cinema-0.3.7.sis` and verified it byte for byte. Playlist fonts,
input routing, zoom retention and seek A/V sync still need device checks.

## Cinema 0.3.8 shared settings startup fix

On the original netBook, 0.3.7 drew its GUI, then faulted with
`KERN-EXEC 3` after opening an AVI. The worker trace recorded
`zoom_initial=1852795252` and `canvas_drag_updates=544499815` before
any video presentation. Those values correspond to text bytes where
the shared settings expected integers. The app initialized selected
fields but left the new tap and drag counters untouched. The tap
counter could make the UI adopt an invalid zoom and index past the
zoom label array.

0.3.8 clears the full shared settings structure before use and checks
zoom before applying a tap or indexing a label. Open the same AVI and
verify the worker begins in the selected zoom and the UI remains open.
Repeat file opening after closing and reopening Cinema, then check
playlist navigation, seeking, retained zoom, and About.

## Cinema 0.3.9 menus and bundled recognizer

The ER5 ARM build passed at `-O2`, all 11 host tests passed, and the
SIS build confirmed it contains the exact RDL payload and MIT text.
PLPTools read back the installer byte for byte from the netBook.
The previous recognizer was present on C: before this update.

1. Install 0.3.9. Open a supported Cinepak/PCM AVI directly from System,
   first with Cinema closed and then with Cinema already open. Try a
   different drive if available and confirm an unsupported AVI is left
   available to its ordinary handler.
2. Press F from the player and from the playlist. Check that a 320×240
   test clip uses the direct LCD path when eligible. Verify menu and
   focus handoffs, black borders, and that the shortcut does not fire
   inside the file picker.
3. Check playlist navigation, five-second seeks while playing or paused,
   retained zoom across playlist advance, and About on the LCD.
4. Repeat the 12/15 fps playback and suspend/resume checks on this build.

An isolated R5 probe loaded the installed recognizer and the bundled
candidate in separate runs. Each selected Cinema's app UID
`0x0F9C2B74` for `C:\Rec039Good.avi`. The probe stopped after reporting
that UID and did not verify cleanup, rejection of the negative fixture,
or normal System dispatch. Those checks remain open. The positive
and negative fixtures are on C: for the System test.
[Candidate probe log](../artifacts/netbook/recog-039-_1v5j56c/transfer/Rec039.txt)

## Cinema 0.3.10 application icon

The ARM build generated `Cinema.aif` using the ER5 bitmap converter.
The output contains the Cinema application UID and five pairs
at 9, 12, 24, 32, and 48 pixels. Each pair is an eight-bit color icon
and a one-bit positive mask. The source previews preserve the
clapperboard and remove its background. The build verified the exact
AIF, recognizer, and MIT license payloads in the SIS.

After installation, check the icon in the System Apps bar and in a list
view using smaller icons. Verify the surrounding desktop shows through
the mask while the white film and clapper details stay opaque.

Decoded all five masks from the packed AIF and compared them pixel for
pixel with the source masks. All matched. All 11 host tests passed.
PLPTools read back and verified `C:\Cinema-0.3.10.sis` byte for byte.
The icon's appearance in the netBook System screen remains unverified.

## Device feedback after 0.3.11

The user confirmed the icon renders correctly, five-second seeking works,
the canvas can be dragged, the playlist advances, and play/resume behaves
as intended. The user also observed incorrect video colors after another
application changed the display depth.

Cinema currently checks EColor256 when it constructs the screen device
and verifies raw LCD address and geometry when entering fast full screen.
It does not explicitly refresh its screen-mode state on a mode change.
The proposed device check exercises depth changes during ordinary and
fast playback, then verifies palette rendering, UI redraw and A/V sync
when returning to Cinema. System AVI launch remains a separate open check.

### Physical display mode probe

A read-only ER5 probe cross-built successfully. It reports the active
display mode, palette attributes, and Window Server mode geometry in
`C:\CinemaScreenMode.txt`. PLPTools found no connected device on either
deployment attempt. The physical depth and mode-index relationship
remain unmeasured, so no automatic display-mode change was added.

The reconnected netBook reported EColor256 (mode value 6) at 640×480.
Window Server listed two screen modes, one 640×480 and one 480×640.
Both reported rotation value 0. No second colour depth is advertised by
this enumeration. A second reading after the other app changes depth is
needed to determine whether the active mode query sees that change.
[Baseline probe log](../artifacts/netbook/screen-mode-baseline-6dmrfhy1/transfer/CinemaScreenMode.txt)

## Cinema 0.3.12 UI, loop, settings and display fallback

The player panel adds a thin outline, a boxed playback status,
a red close control, lighter buttons, and labelled metadata rows.
F enters fast full screen and restores the preceding zoom on the
second press. Playback → Loop video repeats the current clip only
after natural completion. Cinema saves the volume, panel position,
zoom and loop preference on normal exit.

The ER5 SDK exposes no verified physical-depth switch for 16 colours,
256 colours and 16 greys. The read-only probe remains available.
Cinema now enables screen-device notifications, invalidates the LCD
verification on a screen change, and gates raw writes on the reported
256-colour mode. Other modes use Window Server. Actual rendering at an
alternate physical depth is pending a way to reproduce the change.

On the netBook, check the panel and close control, F round trips from
0.5:1, 1:1 and 2:1, Stop while looping, and settings after reopening.
Also verify playlist advance with looping off.

## Cinema 0.3.13 compact layout and playlist drafts

The panel remains 320 pixels wide. Check that the labels, metadata,
volume percentage, and time share a vertically centred row baseline.
Open stays in the File menu and on Ctrl+O. Check Play/Pause, Stop, Prev,
Next, Zoom and Loop in the six-button row. Prev and Next should dim
at the respective ends of the saved playlist.

With a saved queue, open the playlist, add one clip, and remove another.
Cancel, reopen, and check the original queue and selection. Repeat with
Esc and while a clip advances automatically. Make the same edits and
press OK. Restart Cinema and verify the edited queue and selection.
While the draft is open, main controls and automatic advance should
continue using the saved queue.

### User validation of 0.3.13

The user confirmed the revised layout and playlist, opening AVI from
System, display handoffs, the playback performance check, and looping.
No new frame counters or alternate-depth measurements were supplied.

## Cinema 0.3.14 title alignment and window edge

The Cinema title and playback status move down one pixel. A two-pixel
bevel is drawn inside the existing panel dimensions, and the panel
requests a two-pixel Window Server shadow. Check the title alignment
and shadow on the netBook. The platform may render the shadow differently
from a simulated preview.

## Cinema 0.3.16 playlist navigation

The user reported that Prev and Next were both dimmed with a populated
playlist. At a single saved item, both old boundary checks disabled the
buttons. Enable both whenever the saved queue is nonempty. Manual Prev
and Next wrap at the ends, and either restarts a one-item queue. Natural
advance still stops at the last item when Loop is off.

Check an empty queue, one saved clip, and a multi-item queue. Try both
directions at both ends. Verify that pending additions do not enable
navigation before OK saves them.

## Cinema 0.3.17 progress repaint

The user reported that the entire panel blinked every second. The UI
called a full redraw whenever the elapsed second changed. In steady
playback the UI now invalidates only the progress meter and time value.
Playback state or zoom changes still update their controls.
Check for flicker during playback and after pausing, seeking and opening
or closing menus.

The user confirmed that the once-per-second panel flicker is fixed on the
netBook in 0.3.17.

## Planned Cinema 0.3.18 hardware validation

Check H to hide and show controls while playing, including after switching
to another app and returning via the task list. With Always on top enabled,
verify that the underlying application retains keyboard focus and that pen
input outside the canvas reaches it. Verify single tap, drag, and double
tap inside the canvas, then repeat when paused and after leaving fast
full screen. Test closing Cinema during playback from its close button,
menu and the system task list. Verify audio stops without restarting the
queue. Check that logging is off on first launch, can be enabled during
playback and preserves existing files when disabled.

The Synology SDK SSH endpoint rejected the configured identity with
`Permission denied (publickey)`. The SDK connector returned the same
failure. The 0.3.18 EPOC build and hardware checks remain pending.

The SDK connection was restored after loading the existing private key into
the SSH agent. Cinema 0.3.18 was built and its installer was read back from
`C:\\C318.SIS` over PLP with an exact byte match.

## Cinema 0.3.19 positioning and priority checks

Drag the canvas to all four screen edges with the controls hidden using H,
then repeat with Always on top while another application has focus. Repeat
with the playlist open before hiding the controls. Show the controls again
and verify that every visible window fits and the canvas docks above the
controls. Repeat while paused and from fast full screen. Check that the
worker starts and remains at `EPriorityForeground` across app switches.
These checks require the netBook.

## Playlist shortcuts and MS Video 1

**Ctrl+N** advances to the next playlist clip. **Ctrl+Shift+N** goes to the
previous clip. The shortcuts invoke the same commands as the Playlist menu.

AVI playback selects Cinepak or MS Video 1 from the stream format. MS Video 1
accepts CRAM, MSVC and WHAM FourCCs with RGB555 or an indexed 8-bit palette.
It decodes bottom-up 4×4 blocks with solid, two-colour and eight-colour
encodings and preserves skipped blocks. AVI palette changes recolour retained
indices, including pixels in skipped blocks. Only indexed MS Video 1 needs
an additional index surface of 75 KiB at 320×240. The playback worker
allocates only the selected codec's decoder. [Format description](https://wiki.multimedia.cx/index.php/Microsoft_Video_1)

Both codecs use the same presentation, A/V clock and audio backend. MS Video
1 retains RGB for live colour and zoom changes, and writes changed blocks
to the native indexed surface at 1× and 2× through the shared palette
renderer. The host tests compare every RGB24 output byte with FFmpeg using
a 320×240 encoder-generated clip and hand-built fixtures for the block
modes, skips and palette changes. They also compare integrated native 2×
indices against a full-frame reference and reject truncated packets.
[FFmpeg reference decoder](https://ffmpeg.org/doxygen/trunk/msvideo1_8c_source.html)

The GCC 3.0 EPOC build succeeded after SDK access was restored. The SIS
upload to `C:/Cinema-e2ca2fea2898.sis` was verified by PLP readback.

Two one-second 320×240 fixtures were decoded on the netBook and presented
at 640×480 with Bayer 4×4 and 8 kHz mono PCM. Both decoded all 12 video
frames, played all 8,000 samples and recorded zero audio queue-empty
observations. The RGB555 sample presented 12 frames. The indexed sample,
which changes its source palette midstream, presented seven. Both final
prepared framebuffer checksums matched the output obtained by passing
FFmpeg's decoded RGB through the portable palette renderer. These short
tests establish hardware playback and output correctness. Frame pacing
on longer, moving clips and live shortcut handling in the installed app
remain separate hardware checks.

- [RGB555 fixture](../artifacts/netbook/0d17e7b4a2560018/MsvRgb18.avi) · [RGB555 log](../artifacts/netbook/0d17e7b4a2560018/Result-0d17e7b4a2560018.txt)
- [Indexed fixture](../artifacts/netbook/0d17e7b4a2560019/MsvIdx19.avi) · [Indexed log](../artifacts/netbook/0d17e7b4a2560019/Result-0d17e7b4a2560019.txt)

## Playlist open crash follow-up

After a report of `KERN-EXEC 3` on playlist open, the UI now posts playlist
playback to an idle callback. EIKON can finish handling Enter, double-click,
or a navigation shortcut before Cinema refreshes or removes the playlist.
Both playlist and shell opens still use the same AVI validation and playback
startup path.

AVI header inspection retains the indexed MS Video 1 palette's offset and
count. The worker reads the table only when it binds the indexed decoder.
This removes the palette from the UI's metadata objects and the table
scratch buffer from header parsing. The host regression test opens the
indexed AVI with a source that refuses palette-sized reads during inspection,
then verifies complete decoding with normal reads against FFmpeg.

All 16 host tests passed. The netBook replay decoded all 12 indexed frames,
played all 8,000 audio samples and matched the reference framebuffer checksum.
The updated SIS was verified at `C:/Cinema-78871229dfa3.sis`. The standalone
replay verifies the worker's palette path. The installed playlist interaction
was then retested by the user, who confirmed the videos played correctly.
[Replay log](../artifacts/netbook/0d17e7b4a2560020/Result-0d17e7b4a2560020.txt)
