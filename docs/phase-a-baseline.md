# Phase A — Cinepak and playback baseline

The current player already decodes to a persistent native indexed surface and caches palette indices during Cinepak codebook updates. These are existing properties to preserve in Phase B. The measurements below cover a portable host run and archived netBook runs. The current production path has no fine-grained ARM stage timings.

## Current implementation

| Area | Implementation |
|---|---|
| Cinepak parser | `CinepakDecoder` reads big-endian frame, strip and chunk headers from bounded cursors. It supports full and selective colour and grayscale book updates, strip inheritance, mixed V1/V4 blocks, V1-only blocks and inter-frame skips. A zero-byte packet or a valid zero-strip frame can repeat the previous output. A failed decode invalidates the bound sequence until reset. |
| Codebook layout | Each of 32 strip slots contains separate 256-entry V1 and V4 arrays. Each entry has 12 bytes for four RGB triplets and a one-byte defined flag. With byte alignment this is **212,992 bytes (208 KiB)** of resident book storage, **6,656 bytes per strip**, even in indexed mode or with a single active strip. Indexed mode uses the first four colour bytes of each entry. A strip inheritance assignment copies both books. |
| Block rendering | A V1 entry covers four 2×2 quadrants of a 4×4 block. V4 draws one 2×2 vector per quadrant. The shared renderer selects indexed or RGB24 and the vector scale. Inter skips leave framebuffer bytes untouched. Indexed damage accumulates left and right bounds per four scanlines until cleared, including changes from decoded frames that miss presentation. |
| Native pixels and colour | The display bitmap uses EPOC `EColor256`, one palette index byte per pixel. At setup a 4,096-byte RGB444 lookup maps cell midpoints to the nearest default EPOC palette index. On each updated book entry, the decoder converts four luma values with shared signed chroma using clipped `R = Y + 2V`, `G = Y − trunc(U/2) − V` and `B = Y + 2U`. The indexed decoder stores the lookup results. RGB24 exists for portable reference decoding and a separate display upload path. Normal AVI playback has no intermediate RGB frame. |
| Frame ownership and copies | The playback worker owns a tightly packed indexed frame and a 256 KiB compressed packet buffer. The decoder borrows the frame and palette for the sequence. Native windowed upload copies each row to scratch and calls `SetScanLine` on a Window Server bitmap. Presentation uses `BitBlt`, `UpdateScreen` and `Flush`. The partial-present path reduces the blit region while ordinary staging still uploads the frame. |
| Zoom | Half size samples alternate columns and rows. Native size copies indices. Exact 2× expands indices via a 256-entry table of 16-bit pixel pairs and duplicates each row. It writes the locked bitmap directly when available, with a scanline fallback. Fit-to-screen preserves aspect ratio and uses nearest-neighbour row and column maps for nonintegral factors. Fast Full at 320×240 on a 640×480 EColor256 screen can double directly to validated LCD memory when the window is safely docked and visible. It falls back to Window Server presentation when verification or eligibility fails. |
| AVI | `AviReader` walks RIFF AVI 1.0, `hdrl`, `strl`, `movi` and nested `rec ` lists. It validates chunk sizes and word padding. It selects a `cvid` video stream and mono 8 kHz 8-bit or 16-bit PCM, then reports packet offsets and sizes in file order. It streams through chunks without using `idx1` for random access. The worker uses independent audio and video cursors with two 8 KiB structural read caches on the same file. Cache overlaps can satisfy part of a payload directly. The worker requires zero stream starts and caps source frames at 320×240. |
| Sound and synchronization | The worker collects up to 800 PCM samples per submission. `CPcmAudio` applies gain, converts to A-law and submits one asynchronous request at a time to the sound driver. The configured driver buffer is 3,200 A-law bytes. Accepted and played samples are tracked separately. Driver bytes played provide the 8 kHz master clock and AVI rate/scale sets video deadlines. Late pictures can be discarded for presentation while their packets still decode to preserve inter-frame state. A tick-derived clock advances video after audio drains. |
| ARM build | The app and benchmark scripts use GCC `3.0-psion-98r2`, `-O2 -march=armv4t -mapcs-32 -mshort-load-bytes -msoft-float -fcheck-new -fvtable-thunks`, MARM release defines and the EPOC startup/link/PETRAN recipe. No handwritten assembly or inline assembly was found in the source tree. The scripts do not select Thumb or specify `-mcpu=strongarm1100`. Phase C needs object disassembly and an ABI check against GCC-generated callers before assembly is introduced. |

The large buffers account for about **643 KiB** at native 320×240 and **868 KiB** with a 640×480 bitmap. These estimates sum codebooks, the decoded frame, packet and AVI caches, the bitmap pixel plane, the palette lookup, two app zoom maps, pixel-pair table, 640-byte scanline scratch, 1,600-byte PCM staging, 800-byte A-law staging and the configured driver sound buffer. They exclude object overhead, heap bookkeeping, stacks, Window Server backing, allocator fragmentation and transient bitmap replacement. Fast Full remains able to use a backup bitmap after drawing to the LCD. These are component estimates, not measured peak heap usage. [Decoder](../src/cinepak.cpp) · [Display](../src/epoc/indexed_display.cpp) · [Playback](../src/epoc/avi_playback.cpp) · [AVI reader](../src/avi.cpp) · [Sound](../src/epoc/pcm_audio.cpp) · [App build](../app/build-sdk.sh)

## Reproduce the portable baseline

Run from the repository root with FFmpeg and a host C++ compiler. Record the compiler and encoder versions, input SHA-256 printed by the harness, and machine configuration. Complete fixture generation before timing. Use the same input bytes for before/after optimization comparisons and run several repetitions on an otherwise idle machine.

```sh
python3 tests/make_playback_fixtures.py /tmp/cinema-phase-a-clips
sh benchmark/run-phase-a.sh /tmp/cinema-phase-a-clips/Cinema-12fps.avi \
    /tmp/cinema-phase-a-clips/Cinema-15fps.avi

for size in 320x240 480x360 640x480; do
    python3 tests/make_playback_fixtures.py "/tmp/cinema-phase-a-matrix/$size" \
        --size "$size" --fps 12 15 20 25 --seconds 2
done
sh benchmark/run-phase-a.sh /tmp/cinema-phase-a-matrix/*/*.avi

PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -v
```

The timing pass builds the current portable sources at `-O2` and times calls with a monotonic wall clock. It reports mean and nearest-rank p95/p99 per frame for decode and 2× scaling into RAM, per packet for payload reads and PCM conversion, and per returned packet for demux plus structural reads. It uses a single host file stream with OS caching and a deterministic synthetic palette. It invokes the production scaling row kernel, with RAM row duplication, and converts PCM on AVI packet boundaries. The EPOC worker has separate read caches, feeds 800-sample buffers and uses real display and audio drivers. The host pass measures neither LCD transfer nor sustained real-time playback.

A second build enables benchmark-only decoder probes. It counts V1/V4 **blocks**, explicit skipped blocks, repeated frames, book chunks and updated entries by book type. A V4 block uses four vectors. Copying an inherited strip book does not increment the update counts. An area check accounts for all blocks and both passes must return the same indexed-frame checksum. Colour conversion timing covers chroma extraction, clipping, palette lookup and book pixel stores per updated entry. It includes a clock read per entry and is sensitive to probe overhead. Do not subtract these measurements from counter-free decode totals. The reference tests separately compare Cinepak RGB24 output with FFmpeg and exercise indexed output, skips, damage, selective updates and strip inheritance.

### Host sample

One run on x86-64, GCC 15.2.0 and FFmpeg 8.0.1. Times are microseconds in **mean / p95 / p99** order. The 12-second clips provide 144 and 180 frame samples respectively.

| Stage | 320×240, 12 fps | 320×240, 15 fps |
|---|---:|---:|
| Decode, including book conversion | 56.37 / 96.46 / 133.58 | 74.81 / 134.66 / 162.57 |
| 2× scale to RAM | 68.50 / 135.36 / 192.92 | 106.08 / 173.22 / 228.66 |
| Demux and structural reads | 6.20 / 19.60 / 50.66 | 12.59 / 33.73 / 44.43 |
| Video payload read | 1.86 / 3.98 / 7.12 | 3.13 / 6.03 / 29.83 |
| Audio payload read | 1.62 / 2.82 / 3.89 | 2.54 / 5.28 / 15.70 |
| PCM-to-A-law conversion | 2.70 / 8.09 / 10.62 | 3.76 / 10.84 / 11.54 |

| Workload | V1 blocks | V4 blocks | Explicit skips | Book chunks | V1/V4 entries updated | Probed conversion total |
|---|---:|---:|---:|---:|---:|---:|
| 12 fps | 107,891 | 63,764 | 519,545 | 288 | 36,800 / 36,864 | 4.95 ms |
| 15 fps | 133,534 | 79,083 | 651,383 | 360 | 45,263 / 46,080 | 8.02 ms |

The 12 fps input SHA-256 was `f59a8e10232e07f9dea15218d2ec05aa368aebbf4ecb3ef6abe8bfe5d7180815`. The 15 fps input SHA-256 was `4f01c2422f244b6b9a141b2d40d1a8e9811cc577306444bce612831597b52ffb`. Both clips had zero repeated packets. They averaged 606 and 751 kbit/s of video payload, with peak video packet sizes of 10,675 and 10,921 bytes. AVI storage was 5.59 and 6.68 MB/min respectively, in decimal units. A peak packet size is a frame burst measurement. For codec comparison, use a fixed-duration peak bitrate window across all encoders.

### Host configuration matrix

All 12 short fixtures passed decoding, block accounting and the checksum comparison between timed and probed builds. The values below are mean / p95 / p99 decode times in microseconds. The two-second clips contain 24 to 50 frames each, so their tail percentiles represent individual slow frames and are suitable for smoke testing the matrix.

| Source size | 12 fps | 15 fps | 20 fps | 25 fps |
|---|---:|---:|---:|---:|
| 320x240 | 85.2 / 146.0 / 146.1 | 57.0 / 99.7 / 136.4 | 48.3 / 86.8 / 112.0 | 47.6 / 86.0 / 123.8 |
| 480x360 | 87.6 / 162.8 / 213.4 | 74.0 / 152.3 / 171.2 | 93.0 / 170.7 / 214.1 | 73.7 / 108.8 / 164.3 |
| 640x480 | 159.0 / 385.0 / 595.3 | 144.5 / 315.9 / 318.7 | 116.5 / 277.0 / 320.3 | 96.0 / 153.5 / 255.7 |

## Archived StrongARM netBook measurements

The integrated runs used historical 320×240, 60-second AVIs from `E:\` and the standalone player. Use the archived executable and media identity where known, or record new hashes for a rerun. `User::TickCount()` had a **15.625 ms** quantum. Per-frame figures derived from accumulated ticks are approximate.

| Measured interval | 12 fps ticks | 12 fps ms/frame | 15 fps ticks | 15 fps ms/frame |
|---|---:|---:|---:|---:|
| Cinepak decode including codebook conversion | 176 | 3.82 | 233 | 4.05 |
| Indexed bitmap upload | 557 | 12.09 | 674 | 11.70 |
| Presentation submission and flush | 742 | 16.10 | 933 | 16.29 |
| Video reader underlying file calls | 67 | 1.45 | 104 | 1.81 |
| Audio reader underlying file calls | 195 | 4.23 | 185 | 3.21 |

Presentation time is normalized by frames presented. Other rows use frames decoded. The 12 fps run presented 720 of 720 frames. The 15 fps run presented 895 of 900. Each logged 58.48 seconds of playback, corresponding to 12.31 and 15.30 presentations/s by that clock. Playback primes one frame before the elapsed timer starts. In each run the driver accepted and played 480,000 samples and the worker observed the audio queue empty before EOF zero times. This counter samples queue state and does not measure acoustic underruns. Maximum presentation lateness against the audio sample clock was 899 and 798 samples (112.38 and 99.75 ms at 8 kHz). An external flash-and-tone recording is needed to measure acoustic A/V alignment. [12 fps run log](../artifacts/netbook/phase6-e/CinemaPlay-E-12fps-60s.txt) · [15 fps run log](../artifacts/netbook/phase6-e/CinemaPlay-E-15fps-60s.txt)

The archived display probe used synthetic frames and measured 48 iterations per mode. Its native path averaged 3.58 ms for upload and 8.46 ms for present. Its 2× path with 71 upload ticks and 198 present ticks averaged 23.11 ms for scale plus bitmap writes and 64.45 ms for present. Subtracting the native upload figure would also count the change in bytes written and cannot isolate scaling. A separate audio-only hardware probe accepted and played 80,000 16-bit-source samples in 100 asynchronous requests and observed drain at 10.203 s from start. That elapsed time includes real-time audio consumption, scheduler and driver buffering. [Display probe log](../artifacts/netbook/direct-zoom-xhd1ihco/CinemaScaleDirect.txt) · [Audio probe report](validation-report.md#phase-4-netbook-run)

Historical display intervals were larger than decode intervals for the 60-second integrated configuration. Other media, zoom and display paths may give a different ranking. The archived runs do not provide standalone ARM colour conversion or scaling costs, EPOC audio service CPU time, or per-frame decode p95/p99 at useful resolution.

## Reproduce and extend the target baseline

```sh
python3 benchmark/build-over-ssh.py --play --output-dir /tmp/cinema-phase-a-sdk
python3 benchmark/build-over-ssh.py --display --output-dir /tmp/cinema-phase-a-sdk
python3 benchmark/build-over-ssh.py --audio --output-dir /tmp/cinema-phase-a-sdk
```

Follow the existing manual run procedures for the [integrated player](validation-report.md#phase-5-integrated-player) and the [serial workflow](serial-deployment.md). Preserve input and executable SHA-256, storage drive, screen mode, zoom, exact output log and first-run versus repeated-read status. For integrated playback use a longer clip per target frame rate and collect startup and steady-state intervals separately. Run GUI playback as a separate configuration because the standalone executable uses native mode without the GUI's zoom options. Current EPOC playback rejects 480×360 and 640×480 input. Those sizes are portable decoder workloads until the worker limit changes.

The initial Phase A session used archived hardware results. The configured SDK SSH build could not open a socket from that workspace. Automatic approval review rejected sending the source bundle to the configured SSH host because the source transfer and destination had no explicit authorization. The serial netBook became available for the follow-up below. The remote SDK metadata did confirm the compiler version. The standalone benchmark bundles now include the existing `view_options.h` dependency, which was missing from both display and player packaging.

Before selecting an ARM kernel, measure conversion and rendering in batches using identical Cinepak books and update totals, with a separately timed empty harness. Measure the scaling kernel into matched RAM and locked bitmaps separately from the Window Server transfer, and identify direct LCD frames independently. Separate audio conversion and submission service time from request wait time. For per-frame hardware tails, first validate a sufficiently fine user-mode clock on the actual R5 device. Until then retain tick results as quantized samples and use aggregate timings for short stages. Keep a portable checksum run paired with the target timing run.

## Phase B follow-up

### Fresh serial control

The connected netBook ran the installed archived binary from `D:\CinemaDev`. The two-second motion clip was verified by SHA-256 against the existing Phase A fixture. All 24 frames were decoded and presented, all 16,000 audio samples were accepted and played, and the audio queue had zero empty observations. Maximum presentation lateness was 758 audio samples (94.75 ms). Decode, bitmap upload and display presentation recorded 15, 17 and 40 ticks respectively, or approximately 9.77, 11.07 and 26.04 ms per frame at the 15.625 ms tick quantum. This is a fresh control for the archived binary. [Motion control log](../artifacts/netbook/phase-b-motion-09abf85e/Result-0c8f68c338d84725.txt) · [Executable and fixture hashes](../artifacts/netbook/phase-b-motion-09abf85e/sources.txt)

### Indexed rendering change

Indexed V1 entries now cache two pre-expanded four-pixel rows. Each row is written twice by the renderer. Indexed V4 entries store four consecutive palette bytes. The decoder dispatches once per strip to an indexed or RGB24 rendering specialization. It retains byte-access semantics for arbitrary caller alignment and pitch. Skipped blocks keep the prior pixels and partial presentation still uses the accumulated damage bounds.

The active indexed book uses 3,584 bytes per strip with byte alignment, down from 6,656 bytes. Inherited indexed strips copy 46% fewer codebook bytes. The decoder still reserves room for RGB24 books within the same storage, so this change reduces the active working set and inheritance traffic without reducing the object's allocated size. The audio, AVI reader, display backend and zoom pipeline are outside this change. [Decoder header](../src/cinepak.h) · [Decoder implementation](../src/cinepak.cpp)

The 12 host fixtures produced byte-identical RGB24 and indexed frames against the Phase A decoder. The regression suite also covers rebinding a single decoder from indexed to RGB24 and back. On the two 12-second clips, ten alternating before/after runs returned the following medians of the run statistics. Times are in microseconds.

| Source | Before mean / p95 / p99 | After mean / p95 / p99 |
|---|---:|---:|
| 320×240, 12 fps | 43.61 / 71.75 / 93.43 | 42.49 / 63.45 / 87.43 |
| 320×240, 15 fps | 46.15 / 75.44 / 114.45 | 43.98 / 66.32 / 97.03 |

Repeated host runs varied with workstation load.

### Matched StrongARM run

The EPOC SDK built both standalone players with GCC 3.0 at `-O2`. The builds used the same player sources and flags, with the original Cinepak source restored for the control. The run IDs differ so each player writes a separate result log. Both ran the same 24-frame, 320×240, 12 fps motion AVI from `D:\CinemaDev` and presented every frame. Each played all 16,000 audio samples with zero audio queue-empty observations.

| Stage | Original ticks | Optimized ticks |
|---|---:|---:|
| Decode | 16 | 11 |
| Bitmap upload | 17 | 12 |
| Presentation submission and flush | 32 | 24 |
| Video file reads | 11 | 3 |
| Audio file reads | 17 | 11 |
| Logged elapsed | 133 | 133 |

At 15.625 ms per tick, decode averaged about 10.42 ms/frame in the original run and 7.16 ms/frame in the optimized run. The observed difference was 3.26 ms/frame, or 31% lower. Both builds sustained the clip's presentation rate. These are single runs on a coarse clock. Upload, presentation and I/O also varied between runs, so the 31% figure needs longer repeated measurements before it can serve as a StrongARM speedup estimate. The optimized benchmark executable grew by 1,244 bytes. [Original run](../artifacts/netbook/2c8a572cb676e541/Result-2c8a572cb676e541.txt) · [Optimized run](../artifacts/netbook/f382341818ee3259/Result-f382341818ee3259.txt)
