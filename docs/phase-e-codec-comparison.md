# Phase E · Apple Video and Apple Graphics in AVI

SMC is the first candidate for a standalone netBook prototype. At 320×240
and 15 fps it had the smallest motion fixture and the highest RGB PSNR on
both fixtures. Its graphics fixture still took 76% more space than MS Video 1.
Defer RPZA: its strong SSIM on motion came with more than twice the video
bitrate of either existing codec in the primary motion test.

## AVI interoperability

- FFmpeg 8.0.1 muxed and decoded RPZA in AVI with both `azpr` and `rpza`.
  The two tag probes yielded identical RGB SHA-256 hashes. The AVI headers
  advertised 24 bits, while the actual decoder output was RGB555. Treat the
  FourCC as the codec identifier and validate the RPZA payload independently
  of that header depth. RPZA uses big-endian 4×4 block commands with skips,
  solid colours, interpolated colours and individual pixels.
  [RPZA format](https://wiki.multimedia.cx/index.php/Apple_RPZA)
- FFmpeg muxed and decoded SMC in AVI with the four bytes `smc `, including
  the trailing space. The 8-bit AVI stream format contained all 256 palette
  entries. On the primary motion fixture the decoded RGB matched the
  encoder's quantized input byte for byte. SMC uses 4×4 indexed blocks,
  palette groups, repeats and skips.
  [SMC format](https://wiki.multimedia.cx/index.php/Apple_SMC)

## 320×240 at 15 fps

Each encoder received the same RGB24 frames. Motion uses FFmpeg's moving
`testsrc2` shapes. Graphics uses `testsrc` bars and gradients. Each three-second
AVI has 8 kHz mono PCM, identical duration and frame count, and a requested
one-second GOP. Cinepak uses one strip. SMC uses one adaptive 256-colour
palette for the clip with encoder-side dithering disabled. RGB metrics are
against the original source before any netBook display conversion.

| Scene | Codec | Video kb/s avg / peak 1 s | AVI MB/min | RGB PSNR dB | RGB SSIM | Host CPU ms/frame |
|---|---|---:|---:|---:|---:|---:|
| Motion | Cinepak | 712.0 / 714.8 | 6.53 | 40.95 | .94507 | .220 |
| Motion | MS Video 1 | 635.3 / 682.9 | 5.96 | 33.45 | .98165 | .190 |
| Motion | RPZA | 1588.5 / 1632.6 | 13.11 | 35.48 | .99658 | .177 |
| Motion | SMC | 513.8 / 520.2 | 5.07 | 42.40 | .98808 | .208 |
| Graphics | Cinepak | 645.8 / 662.0 | 6.04 | 28.02 | .90704 | .240 |
| Graphics | MS Video 1 | 211.7 / 242.1 | 2.78 | 29.20 | .98377 | .161 |
| Graphics | RPZA | 1123.2 / 1169.4 | 9.62 | 30.73 | .99189 | .176 |
| Graphics | SMC | 491.3 / 501.6 | 4.90 | 53.87 | .99616 | .183 |

AVI MB/min uses decimal megabytes and includes PCM and container overhead.
Host CPU time is the median across three runs of the aggregate FFmpeg
user-plus-system CPU time divided by delivered frames. The null output
excludes audio decoding and presentation. It includes process startup,
demux and frame dispatch. FFmpeg implementation costs on the host give
no StrongARM estimate. The samples are synthetic and encoder defaults can
affect the ranking. The short high-resolution runs contain one second
each, so their average and peak one-second bitrates coincide.
At 640×480 and 15 fps, Cinepak took 12.25 MB/min on motion versus
12.78 for SMC. MS Video 1 remained the smallest graphics AVI at 7.91
MB/min, compared with 12.12 for SMC.

## Reproduce

From the repository root, with Python 3 and FFmpeg 8.0.1:

```sh
python3 benchmark/phase_e.py /tmp/cinema-phase-e --fps 12 15 20 25 > phase-e-320.csv
python3 benchmark/phase_e.py /tmp/cinema-phase-e-480 --size 480x360 --fps 15 --seconds 1 --loops 12 > phase-e-480.csv
python3 benchmark/phase_e.py /tmp/cinema-phase-e-640 --size 640x480 --fps 15 --seconds 1 --loops 12 > phase-e-640.csv
```

[Measured CSV](phase-e-results.csv) contains the host matrix. The benchmark
checks each AVI's FourCC, video packet count, PCM byte count and decoded
frame count. It also checks SMC against the RGB output of palette
quantization before encoding.

A standalone SMC experiment can retain one source index byte per pixel
(75 KiB at 320×240), preserve skipped blocks there and map those indices
through the shared palette renderer. Validate RGB output and palette
changes independently before wiring it into playback. Use longer
photographic footage and the existing 8 kHz netBook playback harness to
compare decode and display times, p95/p99, presented FPS, audio queue
empties, A/V timing and working memory before deciding on app integration.

## netBook playback pilot

The standalone benchmark builds SMC only when enabled with `--smc-probe`.
It reuses the AVI and PCM paths and the shared native palette renderer.
The probe accepts fixed source palettes and keeps a 75 KiB source index
surface at 320×240, plus 3.5 KiB of colour-group tables. That surface allows
repeat and skip commands to use the previous pixels. FFmpeg-generated
streams can reference colour groups written in earlier frames. The write
cursors reset each frame and the table contents persist.
[Format description](https://wiki.multimedia.cx/index.php/Apple_SMC) ·
[FFmpeg reference decoder](https://ffmpeg.org/doxygen/trunk/smc_8c_source.html)

The portable probe matched FFmpeg RGB output across the 12 SMC fixtures in
the host matrix. A focused check exercises a cross-frame colour-group
reference, repeated blocks, skipped blocks, damage tracking and truncation.

```sh
python3 benchmark/deploy-netbook.py --smc-probe \
  --avi /tmp/cinema-phase-e/motion-320x240-15fps-smc.avi --render bayer4-2x
```

Both motion AVIs were transferred via PLP and verified by readback. The
netBook played the three-second, 320×240, 15 fps source with 8 kHz mono
PCM and 640×480 Bayer 4×4 via the Window Server.

| Metric | Cinepak | SMC probe |
|---|---:|---:|
| Frames decoded | 45 | 45 |
| Frames presented / dropped | 19 / 26 | 17 / 28 |
| Presented frames per logged second | 6.20 | 5.49 |
| Decode with native rendering, ms/decoded frame | 16.32 | 24.31 |
| Display presentation, ms/presented frame | 69.90 | 73.53 |
| Maximum presentation lateness against audio clock, ms | 137.4 | 150.4 |
| Audio samples played | 24,000 | 24,000 |
| Audio queue-empty observations | 0 | 0 |
| Logged colour buffers, bytes | 546,864 | 623,664 |

The SMC final prepared-frame checksum was `581188305`, matching the
checksum from FFmpeg's last decoded RGB frame passed through the portable
Bayer renderer. The first SMC device run stopped in playback with an
incomplete log. The replay completed after moving the 512-byte palette key
array into the decoder object and increasing the standalone playback
benchmark stack from 8 KiB to 16 KiB.

Times are averages calculated from aggregate 15.625 ms ticks. Presented
FPS uses the logged elapsed ticks after frame priming. Queue observations
give a sampled indicator of audio availability. Lateness is measured
against the driver clock. The run did not measure per-frame tails,
acoustic A/V offset, or sustained long-clip performance. In this pilot
SMC used less storage but spent about 49% more time decoding and preparing
native pixels. Both codecs fell short of the target presentation rate on
this Window Server path.

[Cinepak device log](../artifacts/netbook/8523edd315091a62/Result-8523edd315091a62.txt) ·
[SMC device log](../artifacts/netbook/a86941a355ea288a/Result-a86941a355ea288a.txt)

## Fast Full netBook comparison

The same 320×240, 15 fps, three-second motion source was tested with
Bayer 4×4 at 640×480 and 8 kHz mono PCM. The standalone benchmark reused
the app's Fast Full path, including the initial Window Server blit and the
LCD verification. It counted successful direct LCD presentations.
Decode time includes rendering changed blocks into the native surface.
These are aggregate timings from the 15.625 ms system clock.

| Codec | Video kb/s | Decode + dither, ms/frame | Presented / decoded | Direct LCD frames | Presented fps |
|---|---:|---:|---:|---:|---:|
| Cinepak | 712.0 | 17.01 | 45 / 45 | 44 | 14.77 |
| MS Video 1 | 635.3 | 16.67 | 31 / 45 | 30 | 10.12 |
| SMC probe | 513.8 | 39.58 | 18 / 45 | 17 | 5.85 |

All runs played 24,000 audio samples with zero audio queue-empty
observations and zero LCD verification failures. Cinepak and SMC finished
with the same native framebuffer checksums as their respective Window
Server runs. MS Video 1 matched the native framebuffer produced by
rendering FFmpeg's last decoded RGB frame. The Cinepak and MS Video 1
decode totals differed by one clock tick across 45 frames. Cinepak
presented 14 more frames, so the aggregate decode mean alone does not
explain the presentation gap. The short run identifies large differences
and supplies a baseline for longer and varied footage.

[Cinepak Fast Full log](../artifacts/netbook/61f3d82288e92915/Result-61f3d82288e92915.txt) ·
[MS Video 1 Fast Full log](../artifacts/netbook/c506c8ca3106daec/Result-c506c8ca3106daec.txt) ·
[SMC Fast Full log](../artifacts/netbook/1c325344377a7798/Result-1c325344377a7798.txt)

## Display-ready tile budget

This host estimate applies the stock EColor256 palette and Bayer 4×4
rendering offline. It models 4×4 index tiles using runs of unchanged blocks,
solids, two-colour masks, literals and optional one-byte references to a
256-entry clip dictionary. Frames start with an independent image every
second. The table counts command and video payload bytes, including the
4 KiB dictionary. AVI and PCM overhead would be additional.

| Native pixels encoded | Scene | Video kb/s, basic tiles | Video kb/s, with dictionary | Dictionary peak 1 s kb/s |
|---|---|---:|---:|---:|
| 320×240 | Motion | 1107.8 | 612.5 | 637.4 |
| 320×240 | Graphics | 1004.4 | 360.9 | 385.7 |
| 640×480 | Motion | 2307.1 | 1247.2 | 1275.5 |
| 640×480 | Graphics | 2828.1 | 752.4 | 778.6 |

At 320×240 the 4 KiB dictionary brings the motion estimate below
Cinepak's 712 kb/s and MS Video 1's 635 kb/s. The native format permits a
decoder built around copying and filling indices, with no RGB conversion
or palette matching during playback. Doubling these 320×240 pixels also
doubles the native Bayer pattern. The 640×480 option preserves the
integrated 2× dither pattern and costs substantially more on motion.
These are byte estimates. Decoder time, visual quality on the screen,
and results on photographic footage remain to be measured.

The [PNT1 probe](native-tile-probe.md) implements the source-resolution
option in a standalone AVI benchmark. It includes a dictionary at each
keyframe and uses the existing Fast Full indexed display path.

```sh
c++ -std=c++11 -O2 -Isrc benchmark/palette_reference.cpp src/palette_render.cpp -o /tmp/palette-reference
python3 benchmark/native_tile_budget.py /tmp/palette-reference /tmp/cinema-phase-e/motion-320x240-15fps.rgb
python3 benchmark/native_tile_budget.py /tmp/palette-reference /tmp/cinema-phase-e/graphics-320x240-15fps.rgb
```
