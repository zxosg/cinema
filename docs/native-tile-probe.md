# Native Psion tile playback probe

PNT1 is an experimental AVI codec for 320×240 stock netBook EColor256
pixels. Cinema 0.3.21 can open it from the player, playlist, or file
recognizer. The encoder converts RGB to the stock palette and applies Bayer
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
encoder chooses a dictionary for each keyframe and its following deltas.
It ranks tiles by the payload bytes a dictionary hit would save. Each
keyframe carries 4 KiB of dictionary data, so a fresh decoder can restart
at any indexed keyframe.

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
For an optional bitrate reduction, add `--tile-hold 8`. The encoder
can retain a near-unchanged tile until its source RGB difference exceeds
the tolerance or the next keyframe refreshes it. Zero is the default.
The experimental encoder buffers the clip in memory, so start with
short clips. Install Cinema 0.3.21, copy the AVI to a folder on the
Psion, and open it in Cinema. Use Fast Full for the direct-LCD path;
the live colour controls are disabled for PNT1 because dithering is
already encoded. Use `--native-probe` as shown below to collect timings
with the standalone benchmark.

### Dither at display resolution

Cinema 0.3.23 supports an opt-in PNT2 profile of the same tile codec.

```sh
python3 tools/convert.py input.mp4 output-pnt2.avi --codec pnt2 --fps 15 --tile-hold 8
```

The encoder builds a palette for the clip and matches each colour to an
ordered 2×2 pattern in the netBook's stock palette. It writes one colour
code per source pixel. At exact 2× zoom, including Fast Full for 320×240
video, Cinema uses two packed lookup rows to expand those codes directly
to display pixels. At other zooms it uses the nearest stock index.
The pattern stays aligned to the image and skipped tiles retain their
colour codes. The PNT2 bitmap format appends 256 five-byte entries to
the 40-byte AVI bitmap header. Each entry contains the nearest index,
then the four dither indices in row-major order. Tile packets use the
same layout as PNT1. Existing PNT1 clips keep their encoded colours.

The interactive `~/cinema-convert.sh` reads its Cinema profile menu from
`tools/convert.py --list-profiles`. Use `~/cinema-convert.sh --cinema --help`
to see all current project options and `~/cinema-convert.sh --cinema`
followed by converter arguments to run a conversion directly.

`--display-colours 96` limits the clip palette to 96 colours instead of
256. For 780 frames from the TV Motion MP4 at 320×240, 15 fps, and
`--tile-hold 8`, the legacy PNT1 encode was 27.47 MB with a 6.22 Mb/s
one-second video peak. PNT2 at 256 colours was 27.24 MB with a 6.19 Mb/s
peak, and at 96 colours it was 26.87 MB with a 6.10 Mb/s peak.
These are encoder measurements. Playback speed and perceived quality
for PNT2 still need a netBook run.

### Four-colour tile payload estimate

The audit replayed the existing PNT packet streams and counted literal
4×4 tiles containing exactly three or four palette codes. A four-entry
palette and sixteen 2-bit selectors would use eight payload bytes per
tile instead of sixteen, with identical palette codes. The estimate
accounts for regrouping runs of up to 32 tiles. It leaves dictionaries,
keyframe spacing, PCM and the per-frame tile sequence unchanged.

| Clip | Eligible literal tiles | Video payload before → estimated | Video bytes saved | Peak 1 s before → estimated |
|---|---:|---:|---:|---:|
| TV Motion, PNT2, 15 fps | 148,323 of 747,621 | 14.07 → 12.99 MB | 7.64% | 3.717 → 3.534 Mb/s |
| Wedding, PNT1, 15 fps | 1,244,246 of 3,722,534 | 66.37 → 57.17 MB | 13.87% | 5.614 → 5.034 Mb/s |
| Wedding, PNT1, 25 fps | 1,466,719 of 4,602,439 | 82.13 → 71.25 MB | 13.25% | 8.391 → 7.647 Mb/s |

### PNT3 prototype

Cinema 0.3.29 implements the four-colour opcode in the PNT3 AVI profile.
Opcode 5 carries four palette codes and four row-selector bytes per tile.
Each selector byte describes one row, with the low two bits for its
leftmost pixel. PNT3 uses the same display-dither table as PNT2. The new
FourCC identifies files that need a decoder supporting opcode 5.

```sh
python3 tools/convert.py input.mp4 output-pnt3.avi --codec pnt3 --fps 15 --tile-hold 8 --display-colours 96
```

In the matched 780-frame TV Motion encode, PNT3 reduced video payload
from 26.00 MB to 22.68 MB (12.8%) and peak one-second video bitrate from
6.10 to 5.55 Mb/s (9.1%). The decoded index streams matched byte for byte,
and both clips contained the same audio and display-dither table.

### Local packet compression experiment

On the 780-frame PNT3 motion encode, exact copies from adjacent tiles
saved less than 0.1% of video payload. A sparse mask against the
previous tile saved an estimated 2.4%, and 3-bit palette selectors
for five to seven colours saved an estimated 6.4%. These tile estimates
allow two extra command bytes per converted tile.

The PNT4 profile wraps each PNT3 packet in an independent
LZ4 block. It keeps the keyframe byte first for seeking. The next three
bytes contain the uncompressed body length, or zero followed by the
original packet. The host chooses raw packets when compression fails
to save space. A bound based on the tile grid limits the benchmark's
additional scratch space to 85,697 bytes at 320×240.

| Encoding | Video bytes | Peak 1 s video bitrate |
|---|---:|---:|
| PNT3 | 22,679,279 | 5.546 Mb/s |
| PNT4, standard LZ4 | 19,964,002 | 4.968 Mb/s |
| PNT4, LZ4 HC level 12 | 18,751,396 | 4.627 Mb/s |

Use the local probe to repack a PNT3 AVI. It preserves PCM, keyframe
positions and the display-dither table.

```sh
python3 benchmark/pnt4_probe.py input-pnt3.avi output-pnt4.avi --level 12
```

In the matched test the portable decoder produced identical indices for
all 780 frames. The converter exposes `--codec pnt4` and uses LZ4 HC
level 12. It appears in the `cinema-convert.sh` profile menu. Use the
same frame rate, tile hold and palette size for the PNT3 and PNT4 runs.
Cinema 0.3.30 adds PNT4 playback alongside PNT1, PNT2 and PNT3. The
standalone benchmark still uses `--play --native-probe --packet-probe`
to enable it. The worker log reports packet expansion time and scratch
memory for a PNT4 run.

The first netBook comparison used the same one-second excerpt in both
formats, played three times each at 15 fps in Fast Full. PNT3 used
172,605 video bytes and PNT4 used 145,552. Both presented all 45 frames,
played 24,000 audio samples, and passed the final LCD check on every run.
PNT3 took a median of 4 decode ticks and 3 video-read ticks per replay.
PNT4 took 8 decode ticks and 3 video-read ticks. The packet-expansion
counter reported 0, 0, and 1 tick. Each tick is 15.625 ms, which limits
the resolution of per-frame timings on this excerpt. This confirms
playback and size savings. A longer motion-heavy test is needed to
establish the effect on sustained frame delivery.
[NetBook traces](../artifacts/netbook/pnt4-packet-probe/)

A full 783-frame TV Motion replay at 15 fps in Fast Full used matched
encodes from the same D: folder. Cinema 0.3.29 played PNT3, and the
standalone probe played PNT4. The decoded index streams matched on the
host. PNT4 reduced the AVI from 13.59 MB to 10.27 MB. PNT3 presented
774 frames and PNT4 presented 775. PNT4 cut video reads from 591 to 466
ticks but increased total decoding from 265 to 436 ticks, including
185 ticks of packet expansion. Both reported zero empty-audio
observations. The probe passed final LCD verification.
[PNT4 trace](../artifacts/netbook/pnt4-full-motion/pnt4.txt)

A local 256-colour wedding encode at 15 fps and tile hold 8 produced
6,272 frames. PNT4 reduced the AVI from 57.48 MB to 50.89 MB and peak
one-second video bitrate from 4.70 to 4.10 Mb/s. Continuous decoding
and decoding with a fresh framebuffer at each keyframe produced
identical index streams across the full clip.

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

## Real-footage compression and playback check

The source was a 12-second excerpt starting at 00:15 in the local TV
motion and colour demo. It was normalized to 320×240 with the Cinema
converter. All AVI storage rates include 8 kHz mono PCM. Video bitrates
exclude audio and container overhead.

| Codec and rate | Video average kb/s | Video peak 1 s kb/s | AVI MB/min |
|---|---:|---:|---:|
| Cinepak, 15 fps | 633.1 | 853.2 | 5.84 |
| PNT1, 15 fps | 2780.3 | 5746.5 | 21.86 |
| Cinepak, 25 fps | 871.8 | 1100.7 | 7.65 |
| PNT1, 25 fps | 3600.4 | 7998.2 | 28.04 |

The current PNT1 encoder used 4.4× Cinepak's video bitrate at 15 fps.
Literal tiles accounted for 96.7% of the PNT1 video bytes at both
rates. As a host estimate, compressing each 25 fps PNT1 packet with
LZ4 and keeping the smaller representation gave about 3014 kb/s
including a four-byte size field per packet. More compact literal
coding alone offers a limited reduction on this clip.

An offline experiment held the last emitted 4×4 tile when changes in
its original RGB pixels stayed within both a per-channel RMS threshold
and a maximum channel change of three times that threshold. The
comparison used the last emitted tile as its reference, so small
skipped changes could not accumulate indefinitely. Keyframes refreshed
all tiles. The resulting packets used the existing PNT1 commands.

| RGB RMS threshold (0–255) | Video kb/s at 25 fps | RGB PSNR vs source, dB |
|---|---:|---:|
| 0, current encoder output | 3600.4 | 23.96 |
| 3 | 1979.1 | 23.94 |
| 5 | 1482.3 | 23.91 |
| 8 | 1138.6 | 23.86 |
| 12 | 906.8 | 23.78 |

The PSNR measurements include the stock Bayer conversion in every
variant. Average pixel metrics do not characterize visible trails or
changes at moving edges.

### netBook check at 25 fps

For the device run, a two-second section of the real-footage excerpt
was transferred via nine PLP parts and verified by readback. The netBook
assembled four copies into an eight-second AVI before timing. The
clip used 3052.2 kb/s average and 3393.0 kb/s peak over one second,
so this run covered a higher bitrate than the synthetic probe. The
8 Mb/s host peak was outside the selected device section.

| Metric | Real-footage run |
|---|---:|
| Frames presented / decoded | 157 / 200 |
| Presented frames per logged second | 19.82 |
| Frames dropped | 43 |
| Video read, average / p95 | 12.73 / 31.25 ms |
| Decode, average / p95 | 3.28 / 15.63 ms |
| Presentation, average / p95 | 15.63 / 31.25 ms |
| Audio samples played | 64,000 |
| Audio queue-empty observations | 0 |

All 43 drops were reported at the check after decoding, and occurred
throughout the run. Six of eight keyframes were dropped. The display
performed 38 full direct writes. File-read and presentation costs
both grew relative to the synthetic probe, while average decode cost
remained small. The final LCD byte comparison and the independent
host checksum `764986345` both matched.

[Real-footage device trace](../artifacts/netbook/2526d0844f65c121/Result-2526d0844f65c121.txt)

### Tile-hold device comparison

The converter now implements the optional encoder experiment as
`--tile-hold`. Zero gives the original output. At nonzero tolerances,
the encoder compares a tile with the RGB source at its last emitted
update. The decoder and AVI FourCC are the same in both runs.

```sh
python3 tools/convert.py input.mp4 output-pnt1.avi --codec pnt1 --fps 25 --tile-hold 8
```

The netBook used the same two-second excerpt repeated four times,
25 fps Fast Full, changed-span LCD writes, and identical PCM. The
tile-hold AVI was assembled from four PLP parts verified by readback
before playback.

| Metric | Original PNT1 | Tile hold 8 |
|---|---:|---:|
| Video bitrate, average / peak 1 s | 3052.2 / 3393.0 kb/s | 1141.2 / 1163.7 kb/s |
| Frames presented / decoded | 157 / 200 | 195 / 200 |
| Presented frames per logged second | 19.82 | 24.66 |
| Video read, average per decoded frame | 12.73 ms | 2.03 ms |
| Decode, average per decoded frame | 3.28 ms | 0.55 ms |
| Presentation, average per presented frame | 15.63 ms | 1.92 ms |
| Total bytes written directly to the LCD | 24,731,520 | 8,236,032 |

Both runs played the same 64,000 samples with zero audio queue-empty
observations. The tile-hold final LCD matched the independent host
reference checksum `2054384845`. Four of the five remaining drops
immediately followed full keyframe writes, and the other was a late
keyframe. The 15.625 ms system clock limits individual frame timing
precision.

[Host motion comparison](../artifacts/netbook/77d5d2fa5eab08a0/tile-hold-motion.mp4)
shows the original encoder output on the left and tile hold on the
right. Its exact-palette [still preview](../artifacts/netbook/77d5d2fa5eab08a0/tile-hold-frame.png)
uses the frame with the most changed indices. This is a local preview
of the source excerpt. Other scenes and physical LCD motion quality
remain to be checked.

[Tile-hold device trace](../artifacts/netbook/77d5d2fa5eab08a0/Result-77d5d2fa5eab08a0.txt)

### Changed spans at keyframes

During continuous decoding a PNT1 keyframe still reconstructs every tile
independently. The decoder compares tiles with the prior decoded surface
and records only changed spans. Damage from dropped presentations
accumulates until the next successful presentation. Resetting the decoder
requires the first keyframe to refresh the entire surface. The verified
Fast Full path still performs a full reference refresh when its LCD
verification is invalidated.

On the same eight-second tile-hold AVI, the seven keyframes after startup
covered about 72% of the screen with bounding spans. The original 50%
area cutoff turned those into full writes. Fast Full now allows keyframe
spans covering up to 87.5% of the screen. Larger changes fall back to a
full write, and the 50% cutoff still applies to delta frames.

| Same eight-second AVI | Original tile hold | Keyframe comparison, 50% cutoff | Keyframe comparison, 87.5% cutoff |
|---|---:|---:|---:|
| Frames presented / decoded | 195 / 200 | 198 / 200 | 200 / 200 |
| Drops immediately after full keyframe writes | 4 | 2 | 0 |
| Bytes per presented keyframe after startup | 307,200 | 307,200 | 221,696 |
| Direct LCD bytes over the run | 8,236,032 | 8,236,032 | 7,637,504 |

All three runs played the same 64,000 samples with zero audio queue-empty
observations. The final LCD byte check passed and matched the host checksum
`2054384845`. The host tests also exercised independent keyframe restarts
and accumulated damage across skipped presentations.

[50% cutoff trace](../artifacts/netbook/e698cf84751f3708/Result-e698cf84751f3708.txt) ·
[87.5% cutoff trace](../artifacts/netbook/880446f59dbefe9b/Result-880446f59dbefe9b.txt)

For the longer stress check, the netBook assembled six copies of a
2.4-second nature excerpt with a hard cut from moving water to a forest
scene. It played the 14.4-second, 25 fps AVI with the new keyframe path
and tile hold set to 8. The device presented 356 of 360 frames and
played all 115,200 PCM samples with zero audio queue-empty observations.
All six in-clip cuts were presented. One drop occurred at a repeat
boundary, and three drops in total occurred on keyframes. The final LCD
comparison passed and matched the independent host checksum `611650389`.

This was one short source repeated to include multiple hard cuts. It
provides a sustained playback check for that workload. Tile hold
remains opt-in while its visual quality is evaluated across more footage.

[Scene-cut stress trace](../artifacts/netbook/cae0942e3222642f/Result-cae0942e3222642f.txt)

### Cinema 0.3.21 trial installer

The application, AVI recognizer and playback worker were built with
PNT1 enabled. The SIS was verified through a byte-for-byte PLP readback
and saved to `C:/Cinema-7320fa98765e.sis`. The app uses changed-span
writes and keyframe comparison in Fast Full for PNT1. The optional
startup-pause experiment is available in the standalone benchmark.
Installation and live playback through this SIS remain to be tested
on the device.

Start with a short clip at 15 fps:

```sh
python3 tools/convert.py input.mp4 trial.avi --codec pnt1 --fps 15 --tile-hold 8
```

Try the same excerpt at 25 fps for a performance comparison. If motion
shows trails, lower the hold tolerance to 5 or omit the option for a
reference encode. Lower tolerances can increase the video bitrate.
