# Native Psion tile playback probe

PNT1 is a benchmark-only AVI codec for 320×240 stock netBook EColor256
pixels. The encoder converts RGB to the stock palette and applies Bayer
4×4 at source resolution. The decoder reconstructs those indices into a
persistent 320×240 surface. Fast Full doubles the indices to 640×480
through the existing, verified direct-LCD path. The probe checks the
actual display palette and uses Cinema's AVI reader, PCM playback and
audio clock.

## AVI and packet layout

Use the FourCC `PNT1` in the video stream header and bitmap compression
field, with bit depth 8. Pixels are top-down stock palette indices. The
file interleaves video with 8 kHz, signed 16-bit mono PCM. The AVI index
marks each independently decodable keyframe.

Video packets start with a byte set to `1` for a keyframe or `0` for a
delta. Three seconds at 15 fps produce keyframes at frames 0, 15 and 30.
Each keyframe carries all 256 dictionary tiles (4 KiB). Delta packets
retain the previous dictionary and framebuffer. There is no palette
change command.

Each command's high three bits select its operation. The low five bits
encode the run length minus one, up to 32 tiles. Tile order is left to
right, top to bottom. Command runs may cross a row of tiles.

| Opcode | Operation | Run payload |
|---|---|---|
| 0 | Skip | Empty. Allowed only in deltas. |
| 1 | Solid | One palette index for the run. |
| 2 | Literal | Sixteen row-major indices per tile. |
| 3 | Mask | Two indices and a little-endian 16-bit mask per tile. Bit 0 controls the top-left pixel. |
| 4 | Dictionary | One index into the 256-tile dictionary per tile. |

The probe rejects truncated payloads, reserved commands, trailing data,
out-of-bounds runs and deltas without valid prior state. The offline
encoder chooses a single dictionary from frequent tiles and sends it
with each keyframe. That repeats 4 KiB of data every second and allows a
fresh decoder to restart at any indexed keyframe.

## Verify and reproduce

### Convert an existing video

Run this from the checkout with Python 3, FFmpeg, FFprobe, and a host
C++11 compiler available. Use a new output filename.

```sh
python3 tools/convert.py input.mp4 output-pnt1.avi --codec pnt1 --fps 15
```

The converter fits the picture inside 320×240 with letterboxing as
needed. It converts the audio to 8 kHz mono PCM, or supplies silence
if the source has no audio. PNT1 accepts 12, 15, 20, and 25 fps.
The experimental encoder buffers the clip in memory, so start with
short clips. To play it on the Psion, build the benchmark decoder via
`--native-probe` as shown below.

### Reproduce the benchmark fixtures

The motion AVI contains 45 video frames and exactly the same 24,000
PCM samples as the Cinepak control. FFprobe recognizes the AVI streams
and the three keyframes. The portable decoder reconstructs all native
pixels byte for byte against the offline renderer, including when
explicitly reset before every keyframe. The host tests exercise all five
tile operations, malformed packets and skip/restart behavior.

All eight 320×240 host fixtures matched the renderer byte for byte.
Video bitrate includes the repeated keyframe dictionaries. It excludes
AVI and PCM bytes.

| Input fps | Motion avg / peak 1 s kb/s | Graphics avg / peak 1 s kb/s |
|---|---:|---:|
| 12 | 526.3 / 535.5 | 334.2 / 340.2 |
| 15 | 634.5 / 647.5 | 382.9 / 409.0 |
| 20 | 808.4 / 831.4 | 494.9 / 501.4 |
| 25 | 985.3 / 1012.4 | 592.1 / 595.9 |

On the 15 fps motion clip, 172,723 of 216,000 tiles were skipped and
31,872 used the dictionary. Literals represented 10,927 tiles and about
75% of the video bytes, including their command headers. The AVI was
288,436 bytes including audio and indexing.

```sh
c++ -std=c++11 -O2 -Isrc benchmark/palette_reference.cpp src/palette_render.cpp -o /tmp/palette-reference
python3 benchmark/encode_native.py /tmp/palette-reference \
  /tmp/cinema-phase-e/motion-320x240-15fps.rgb \
  /tmp/cinema-phase-e/motion-320x240-15fps-cinepak.avi /tmp/pnt1.avi
python3 -m unittest discover -s tests -p test_native_tile.py
python3 benchmark/deploy-netbook.py --native-probe --fast-full --render nearest-2x --avi /tmp/pnt1.avi
```

Generate the source and Cinepak control with
[the Phase E commands](phase-e-codec-comparison.md#reproduce). The probe
uses nearest 2× for display because the input already carries Bayer
dithering. In the [stock-palette preview](../artifacts/netbook/9fba02d1234364e1/cinepak-pnt1-preview.png),
the left side shows Cinepak with integrated 2× dithering and the right
shows PNT1 with source-resolution dithering. Doubling the source pattern
makes the dither grain visibly coarser. This preview simulates the
palette and does not capture the physical LCD.

## netBook Fast Full result

Both runs use the same three-second, 320×240, 15 fps source, 640×480
Fast Full output and identical audio. The standalone GCC 3.0 PNT1
build and the three parts of its AVI were verified through PLP readback
after two full-file transfers disconnected. The launcher reassembled the
AVI on D: before measuring playback.

| Metric | Cinepak | PNT1 |
|---|---:|---:|
| Video bitrate, kb/s | 712.0 | 634.5 |
| Decode plus any in-player dithering, ms/decoded frame | 17.01 | 2.43 |
| Display presentation, ms/presented frame | 17.71 | 23.79 |
| Video read, ms/decoded frame | 4.17 | 10.76 |
| Presented / decoded frames | 45 / 45 | 44 / 45 |
| Direct LCD frames | 44 | 43 |
| Presented frames per logged second | 14.77 | 14.44 |
| Maximum presentation lateness against audio clock, ms | 58.0 | 132.0 |
| Logged colour buffer bytes | 546,864 | 80,896 |

PNT1 took one seventh of Cinepak's decode time on this clip and used
11% less video bandwidth. The direct presentation routine doubled
PNT1's indices while copying Cinepak's already scaled surface, so its
presentation timings include different work. Both played all 24,000
audio samples with zero audio queue-empty observations. The PNT1
framebuffer checksum was `1926039029`, matching the host's independently
doubled reference. The PNT1 buffer total counts the source surface and
dictionary. The reported buffer totals exclude other playback allocations.

The 15.625 ms system clock limits these measurements to aggregate
estimates. The pilot measures neither the frame-time tail nor sustained
performance on longer or photographic footage.

[PNT1 device log](../artifacts/netbook/8d376ad5952f279c/Result-8d376ad5952f279c.txt) ·
[Cinepak control log](../artifacts/netbook/61f3d82288e92915/Result-61f3d82288e92915.txt)

## 25 fps Fast Full follow-up

The same synthetic motion scene at 25 fps used 985.3 kb/s of PNT1 video
and the identical three seconds of 8 kHz mono PCM. After the host USB
serial port returned, the executable and all five AVI parts passed PLP
readback. The netBook reassembled the 421,466-byte AVI before playback.

| Metric | PNT1 at 15 fps | PNT1 at 25 fps |
|---|---:|---:|
| Presented / decoded frames | 44 / 45 | 63 / 75 |
| Presented frames per logged second | 14.44 | 20.57 |
| Direct LCD frames | 43 | 62 |
| Decode, ms/decoded frame | 2.43 | 2.29 |
| Video read, ms/decoded frame | 10.76 | 5.63 |
| Display presentation, ms/presented frame | 23.79 | 31.99 |

The 25 fps run played all 24,000 audio samples with zero audio
queue-empty observations. LCD verification reported zero failures.
The final framebuffer checksum, `1186048105`, matched the host reference.
Playback reached about 21 presented fps over this three-second clip.
The presentation stage, which doubles native indices while writing the
LCD, was the largest measured cost. The next comparison can test
preparing doubled rows in RAM and copying them to the LCD in bulk,
while holding the encoded AVI and displayed indices fixed.

[25 fps device log](../artifacts/netbook/0e77b00fb858eda6/Result-0e77b00fb858eda6.txt)

## RAM doubling and bulk LCD transfer

The opt-in `--native-prepared` benchmark updates a persistent 640×480
RAM surface from the changed 4×4 tile bands. Changes accumulate across
dropped frames. The display then bulk-copies the prepared surface
through the existing verified direct-LCD path. This adds 300 KiB to the
source index surface and dictionary.

| Same 25 fps AVI | Double while writing LCD | Double in RAM, then bulk copy |
|---|---:|---:|
| Presented / decoded frames | 63 / 75 | 64 / 75 |
| Presented frames per logged second | 20.57 | 20.90 |
| Direct LCD frames | 62 | 63 |
| Entire presentation stage, ms/presented frame | 31.99 | 30.76 |
| Measured RAM doubling, ms/presented frame | — | 6.59 |
| Remaining presentation time, ms/presented frame | — | 24.17 |
| Logged colour buffer bytes | 80,896 | 388,096 |

Both runs played the same 24,000 audio samples with zero audio
queue-empty observations and matched the host checksum `1186048105`.
The remaining presentation time includes the first Window Server blit
and LCD verification. The one-frame improvement in three seconds at
an additional 300 KiB does not justify changing the default path
based on this run. A larger reduction would require copying fewer
pixels, for example by testing changed-band LCD writes with full
refresh on re-entry to Fast Full.

[RAM-doubling device log](../artifacts/netbook/e69bc28275567680/Result-e69bc28275567680.txt)

## Changed spans written directly to the LCD

The opt-in `--native-damage` benchmark doubles only the changed source
spans in Fast Full, directly into the verified LCD buffer. Skipped
presentations retain their pending changes. The path uses a complete
refresh at keyframes and when Window Server verification must be
re-established. Focus, visibility, geometry and screen-device changes
invalidate the cached LCD state. The benchmark includes an untimed
comparison of the final LCD contents against the source indices doubled
in both directions.

| Same 25 fps AVI | Full direct writes | RAM doubling and bulk copy | Changed direct spans |
|---|---:|---:|---:|
| Presented / decoded frames | 63 / 75 | 64 / 75 | 70 / 75 |
| Presented frames per logged second | 20.57 | 20.90 | 22.86 |
| Presentation, ms/presented frame | 31.99 | 30.76 | 6.92 |
| Direct LCD bytes, excluding initial Window Server blit | 19,046,400 | 19,353,600 | 5,557,184 |
| Logged colour buffer bytes | 80,896 | 388,096 | 80,896 |

The two full-write byte counts are calculated from direct frame counts
and the 640×480 surface size. The changed-span counter recorded 67
partial updates in 69 direct frames. It presented seven more frames
than the original path and cut total direct LCD bytes by 71%.
The final LCD matched the expected image byte for byte, and all 24,000
audio samples played with zero audio queue-empty observations. This was
one three-second synthetic clip. The remaining five drops warrant a
longer run and per-frame timing before changing the default.

```sh
python3 benchmark/deploy-netbook.py --native-probe --fast-full \
  --render nearest-2x --native-damage --avi output-pnt1.avi
```

[Changed-span device log](../artifacts/netbook/028aad59706fbfa2/Result-028aad59706fbfa2.txt)

## 30-second frame trace

The 25 fps fixture was repeated ten times in a continuous AVI on D:.
This produced 750 frames and 240,000 PCM samples with the same 8 kHz
audio clock throughout. The original trace run presented 746 frames.
The final LCD image matched the host reference, and the audio queue
had zero observed empty events. The fixture repeats synthetic motion
and does not characterize varied footage.

All four drops were frames 2–5. The first Window Server blit and LCD
verification took 13 ticks, about 203 ms, after the audio clock started.
The next four frames were already past their deadlines when checked
after decoding. Frames 6–750 all presented. The remaining 29 keyframes
used direct LCD writes and did not trigger a drop.

| Timed stage | Average (ms) | p95 (ms) | p99 (ms) |
|---|---:|---:|---:|
| Video file reads per decoded frame | 1.71 | 15.63 | 15.63 |
| Decode per decoded frame | 1.06 | 15.63 | 15.63 |
| Presentation per presented frame | 3.48 | 15.63 | 31.25 |

Samples use the 15.625 ms system clock. Zero-tick samples mean that
the operation did not cross a tick boundary. The log stores up to
1,024 frames in RAM and writes them after measurement. Each `frame=`
row is CSV with the frame number, decision, PNT1 keyframe flag, packet
bytes, file-read ticks, decode ticks, presentation ticks, LCD bytes,
audio deadline, audio position at the decision, and audio position at
completion. The decision codes are 1 for presented, 2 for dropped after
decoding, 3 for dropped at presentation, and 4 for hidden.

[Initial 30-second trace](../artifacts/netbook/c37a25e81d659b97/Result-c37a25e81d659b97.txt)

### Startup priming replay

The changed-span benchmark now presents the first reference frame
before starting the audio clock. It keeps frame 1 staged for the first
audio deadline. The replay used the already assembled AVI, and the host
waited until after playback to poll PLP.

| Same 30-second AVI | Original startup | Primed startup |
|---|---:|---:|
| Frames presented / decoded | 746 / 750 | 750 / 750 |
| Frames dropped | 4 | 0 |
| Maximum presentation lateness against audio clock | 151 ms | 51 ms |
| Audio samples played | 240,000 | 240,000 |
| Audio queue-empty observations | 0 | 0 |
| Final LCD byte comparison | Match | Match |

The pre-audio presentation took 12 ticks, about 188 ms. Frame 1 still
had a Window Server presentation after audio started, but its measured
cost fell to six ticks, about 94 ms. All other frames used the verified
direct path. The result establishes complete playback on this repeated
synthetic fixture. Diverse and higher-bitrate footage still needs a
longer comparison.

[Primed 30-second trace](../artifacts/netbook/157003d1e1d450f4/Result-157003d1e1d450f4.txt)

### Optional event-loop settling

The same updated executable played the same 30-second PNT1 file twice,
first without a pause and then with `--settle-ms 500`. It ran the EPOC
event loop after allocation and the first decode, before priming the
LCD and feeding audio.

| Metric | No added pause | 500 ms setting |
|---|---:|---:|
| Measured pause | 0 ms | 516 ms |
| Playback setup to audio start | 938 ms | 1,672 ms |
| Pre-audio reference blit | 188 ms | 188 ms |
| First timed presentation | 94 ms | 0 ticks |
| Direct-path frames | 749 | 750 |
| Frames presented / decoded | 750 / 750 | 750 / 750 |
| Maximum presentation lateness against audio clock | 51 ms | 48 ms |

Both runs played all 240,000 PCM samples with zero audio queue-empty
observations and matched the reference on the final LCD. In the delayed
run the first frame was already visible from priming and the timed
presentation used the verified direct path. Zero ticks means the
operation did not span a 15.625 ms clock boundary. The overall startup
difference on this pair was 734 ms. The two runs were consecutive on
one clip, so that difference includes run-to-run startup variation.
The pause remains opt-in.

[No-delay control](../artifacts/netbook/eea6d9d50d1572e6/Result-no-delay.txt) ·
[500 ms device trace](../artifacts/netbook/eea6d9d50d1572e6/Result-eea6d9d50d1572e6.txt)
