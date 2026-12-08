# Native colour and ordered dithering

Cinema's Display → Colour rendering menu selects Nearest colour, Bayer 2×2 or Bayer 4×4. Nearest colour is the default. The selection applies to the current frame at native size, half size, double size and aspect-fit zoom. The standalone benchmark also exposes bilinear scaling with Bayer 4×4 as an experimental reference. The EPOC AVI entry point accepts sources up to 320×240, so 640×480 playback in this report uses 2× output.

## Palette and rendering

The netBook reports Window Server mode 6, `EColor256`, at 640×480. Its mode probe reported that the palette is fixed. Each bitmap pixel holds one 8-bit index. The dither benchmark enumerated 256 distinct RGB entries from `CPalette::NewDefaultL(EColor256)` on the device. Cinema uses these values to match colours in its EColor256 bitmap. The probe did not measure the panel's physical RGB response. The guarded Fast Full path continues to require matching Window Server and LCD indices before writing the LCD backing memory. [Display mode probe](../artifacts/netbook/screen-mode-baseline-6dmrfhy1/transfer/CinemaScreenMode.txt) · [Device palette as 256 RGB triplets](../artifacts/dither-app/netbook-ecolor256.rgb)

Cinepak converts its luma/chroma vectors to clipped RGB24 and retains a full-colour frame. On book updates, V1 and V4 cache four keys into the shared palette pattern table. The matcher uses weighted squared RGB error with weights 3, 6 and 2. It considers a second palette endpoint, chooses a 16-step mixing ratio and penalizes high endpoint contrast. Bayer 2×2 rounds that mix to four steps. Bayer 4×4 applies its 16 thresholds directly.

The production RGB444 matcher uses a precomputed table when all 256 reported palette entries match. Other palettes use the same matcher through a lazy cache. The existing SDK nearest-colour lookup still supplies the Nearest colour mode. RGB555 is available in the portable reference. The decoder integrates nearest-neighbour scaling and dithering at 1× and 2× by painting each changed vector into the persistent indexed output as it decodes. The GUI retains source colour even in Nearest colour mode so it can rebuild pixels from skipped blocks after a mode, palette or zoom change. The standalone nearest-colour control retains the original indexed-only decoder path. For other ratios the portable renderer resamples from the retained RGB frame before palette matching. Thresholds use output coordinates relative to the image origin, so moving the window or repeating a frame cannot shift the pattern.

The worker uses a locked indexed bitmap for upload, with scanline fallback. Its verified Fast Full path can copy the prepared image to the LCD with the same focus and visibility checks as the original scaler. The benchmark runs below use Window Server. [Shared renderer](../src/palette_render.h) · [Cinepak integration](../src/cinepak.cpp) · [Playback integration](../src/epoc/avi_playback.cpp)

## Quality and cache comparisons

On four synthetic gradients rendered with the device's palette, the table below reports the weighted RGB RMSE of nonoverlapping 4×4 output-cell averages against the original gradients. This metric measures local colour accuracy after averaging the pattern. It does not model texture visibility or LCD response. The software comparison uses a weighted nearest-colour reference for its nearest rows. The device benchmark uses the original SDK nearest-colour lookup.

| Rendering | RGB key | Local colour RMSE |
|---|---|---:|
| Nearest native | RGB444 | 10.79 |
| Bayer 4×4 native | RGB444 | 4.96 |
| Nearest-neighbour 2× | RGB444 | 11.04 |
| Integrated 2×, Bayer 2×2 | RGB444 | 5.86 |
| Integrated 2×, Bayer 4×4 | RGB444 | 5.14 |
| Bilinear 2×, Bayer 4×4 | RGB444 | 5.14 |
| Integrated 2×, Bayer 4×4 | RGB555 | 3.88 |

RGB555 reduces visible bands on these gradients. The full expanded table grows from 84 KiB to 672 KiB. Compact matching uses 16 KiB for RGB444 and 128 KiB for RGB555. The compact and expanded RGB444 table routes yielded byte-identical output on the gradient and Cinepak motion frame. Expanded tiles cache sixteen palette bytes per key and a validity byte. The compact route evaluates Bayer thresholds from a four-byte match. [Software palette comparison](../artifacts/dither-app/netbook-palette-comparison.png)

The compact V1/V4 codebook stores four 16-bit keys per entry, or 4 KiB of rendering keys per fully populated strip. Storing only fully expanded 2× output would use 64 bytes per V1 entry and 16 bytes per V4 entry, or 20 KiB per strip before full-colour reconstruction data. That exceeds the StrongARM's 8 KiB data cache by itself. Shared tile caching keeps vectors small. A fully expanded per-vector implementation was evaluated by size, while the two shared-cache variants were measured. The RGB codebook reservation grows by 144 KiB over Phase B. This is separate from the runtime allocations logged by the device benchmark.

GCC 3.0 ARM disassembly showed conditional `LDRB` and `STRB` in the portable expanded tile loop. The ARMv4 writer loads a contiguous four-row tile with `LDMIA` and uses individual 32-bit stores separated by the output pitch. Its smaller-tile route loads two aligned halfwords and packs them into one word store per row. The writer explicitly checks alignment and retains the portable path for compact caches and unaligned buffers. Define `CINEMA_PORTABLE_PALETTE` to select the C++ writers in a MARM build. A strided screen block cannot use one contiguous `STMIA` for the whole block. Bitmap copies use the SDK's `Mem::Copy`.

## netBook timing

All configurations used the same two-second 320×240, 12 fps Cinepak motion clip and synchronized 8 kHz mono PCM from drive D. The 15.625 ms system clock limits the resolution. Decode and upload are averaged over all decoded frames. Presentation is averaged over frames presented. Upload includes any software scaling still performed during staging. The recorded elapsed time includes scheduling and audio drain but excludes the first decode. The large full-screen staging bitmap and the Window Server transfer remain in the measured path.

The stock lookup let native Bayer 4×4 deliver all 24 frames, up from 22 with lazy palette matching in the first run. Its aggregate decode time fell from 54 to 31 ticks. Each final matrix configuration decoded all 24 frames and played all 16,000 samples with zero audio queue-empty observations. These observations measure the driver queue rather than audible underruns or speaker-to-LCD sync.

| Mode | Presented / 24 | Observed FPS | Decode ms | Upload ms | Present ms | Added buffers |
|---|---:|---:|---:|---:|---:|---:|
| [Nearest native](../artifacts/netbook/0d17e7b4a2560013/0d17e7b4a2560013-nearest-native.txt) | 24 | 11.5 | 5.2 | 7.2 | 16.3 | 0.0 KiB |
| [Bayer 2×2 native, portable](../artifacts/netbook/0d17e7b4a2560013/0d17e7b4a2560013-bayer2-native.txt) | 24 | 11.5 | 20.2 | 2.6 | 15.6 | 534.0 KiB |
| [Bayer 4×4 native, portable](../artifacts/netbook/0d17e7b4a2560013/0d17e7b4a2560013-bayer4-native.txt) | 24 | 11.5 | 20.2 | 2.6 | 16.3 | 534.0 KiB |
| [Bayer 4×4 native, packed ARM](../artifacts/netbook/0d17e7b4a2560014/0d17e7b4a2560014-bayer4-native.txt) | 23 | 11.1 | 19.5 | 2.0 | 19.0 | 534.0 KiB |
| [Nearest-neighbour 2×](../artifacts/netbook/0d17e7b4a2560013/0d17e7b4a2560013-nearest-2x.txt) | 13 | 6.1 | 3.9 | 26.7 | 80.5 | 0.0 KiB |
| [Bayer 2×2 2×, portable](../artifacts/netbook/0d17e7b4a2560013/0d17e7b4a2560013-bayer2-2x.txt) | 8 | 3.8 | 44.9 | 8.5 | 74.2 | 534.0 KiB |
| [Bayer 2×2 2×, packed ARM](../artifacts/netbook/0d17e7b4a2560014/0d17e7b4a2560014-bayer2-2x.txt) | 14 | 6.7 | 20.8 | 9.8 | 71.4 | 534.0 KiB |
| [Bayer 4×4 2×, compact](../artifacts/netbook/0d17e7b4a2560013/0d17e7b4a2560013-bayer4-2x-compact.txt) | 5 | 2.4 | 60.5 | 5.9 | 62.5 | 466.0 KiB |
| [Bayer 4×4 2×, expanded portable](../artifacts/netbook/0d17e7b4a2560013/0d17e7b4a2560013-bayer4-2x.txt) | 11 | 5.1 | 34.5 | 9.1 | 71.0 | 534.0 KiB |
| [Bayer 4×4 2×, expanded packed ARM](../artifacts/netbook/0d17e7b4a2560014/0d17e7b4a2560014-bayer4-2x.txt) | 14 | 6.6 | 17.6 | 11.1 | 68.1 | 534.0 KiB |
| [Bilinear 2×, Bayer 4×4](../artifacts/netbook/0d17e7b4a2560013/0d17e7b4a2560013-bilinear-2x.txt) | 1 | 0.1 | 14.3 | 328.8 | 78.1 | 534.0 KiB |

Added buffers include the cache, prepared indexed frame and incremental RGB frame storage. They exclude the 144 KiB decoder reservation increase and Window Server bitmap memory. Compact mode saved 68 KiB in buffers, with a higher decode cost on this clip. The packed writer reduced the 2× Bayer 4×4 decode interval from 53 to 27 ticks in the short runs. Both packed 2× modes and packed Bayer 4×4 native produced the same final framebuffer checksum as the portable RGB reference. Full-screen playback through Window Server dropped frames in every mode. [ARM disassembly and build log](../artifacts/dither-app/arm-disassembly.log)

### Sustained 2× playback

A second test used a 12-second gradient clip with a synchronized flash and tone every two seconds. Both runs decoded 144 frames and accepted and played all 96,000 audio samples. Frame counts include unchanged pictures that were scheduled for presentation. The display used the normal Window Server path. [Fixture](../artifacts/netbook/dither-steady-0d17e7b4a2560014/Cinema.avi)

| Mode | Presented / 144 | Observed FPS | Decode ms | Upload ms | Present ms | Audio queue-empty observations |
|---|---:|---:|---:|---:|---:|---:|
| [Nearest-neighbour 2×](../artifacts/netbook/dither-steady-0d17e7b4a2560014/0d17e7b4a2560014-long-nearest-2x.txt) | 129 | 10.9 | 1.8 | 23.5 | 7.3 | 0 |
| [Bayer 4×4 2×, expanded packed ARM](../artifacts/netbook/dither-steady-0d17e7b4a2560014/0d17e7b4a2560014-long-bayer4-2x.txt) | 139 | 11.8 | 4.7 | 17.0 | 7.2 | 0 |


### Changed-region bitmap upload

The exact 2× renderer uses the same accumulated source-coordinate rectangles for bitmap upload and Window Server presentation. The bitmap copy expands each rectangle to output coordinates while the bitmap is locked. Clean frames reuse the bitmap, and densely changed frames use a full copy. A zoom or palette change, a stale Window Server bitmap after Fast Full, or failed direct bitmap access falls back to copying the full prepared image. Tight full-width surfaces use a single SDK memory copy. Damage is cleared after presentation, so a dropped or hidden frame cannot lose changes that a later frame needs.

The playback log records the number of partial and skipped uploads and the cumulative prepared pixel bytes copied. These figures describe bitmap staging, separate from the display transfer.

On the same 12-second gradient clip, packed Bayer 4×4 at 640×480 reduced upload from 157 to 13 ticks, about 92% lower. It skipped 124 bitmap uploads, copied changed regions for 6 uploads and staged 3,864,768 pixel bytes in total. The updated player presented 140 of 144 frames, compared with 139 before the change. It played all 96,000 audio samples with zero audio queue-empty observations. The final prepared framebuffer checksum matched the previous build. [Before](../artifacts/netbook/dither-steady-0d17e7b4a2560014/0d17e7b4a2560014-long-bayer4-2x.txt) · [After](../artifacts/netbook/dither-damage-0d17e7b4a2560015/0d17e7b4a2560015-long-bayer4-2x.txt)


### Full-screen controls and diagnostics

Press **1** for nearest colour, **2** for Bayer 2×2, and **3** for Bayer 4×4 during playback. Cinema records shortcut and menu selections as `palette_selected` in the UI debug log. Fast Full can write centered exact 2× prepared frames directly on a 640×480 netBook, including letterboxed video. It first verifies the LCD address and the video rectangle against a Window Server blit. The direct copy stays inside the video rectangle. Window Server handles unsupported layouts and frames that cannot be verified. A netBook probe at 640×352 used one Window Server verification frame and four direct LCD frames. All 1,216 sampled video pixels matched. [Probe log](../artifacts/netbook/letterbox17/Letterbox17.txt)

For failures during playback, `CinemaWorker.txt` reports a `failure` code and the lower-level result in `failure_detail`. Codes 1–3 identify video demux, read and decode. Codes 4–8 identify audio demux, read, submit, request completion and sample clock. A failed video packet logs its file offset and size when available. A clock failure logs the sampled value together with the previously played and queued counts.

A bounded netBook replay of the reported 320×176 AVI used the 640×352 Window
Server path. It decoded 500 frames, presented 455 and performed 123 partial
bitmap uploads. The earlier run stopped with `-20` after 335 decoded frames.
The bounded replay passed that point with no failure, so the earlier error
remains unclassified. [Diagnostic log](../artifacts/netbook/0d17e7b4a2560016/Result-0d17e7b4a2560016.txt)

## Reproduce

The GUI debug trace also records decode ticks, colour-buffer allocations, rebuild time, direct LCD frame counts and audio queue observations. Use the serial script to select a Window Server benchmark mode. Repeat with the same AVI and the other `--render` modes. Add `--compact` to compare cache memory and timing. For steady-state performance and A/V drift, use a longer clip than the short control used here.

```sh
python3 benchmark/deploy-netbook.py --avi artifacts/netbook/8684e36d662b5d12/Cinema.avi --render bayer4-2x
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -v
c++ -std=c++11 -O2 -Isrc benchmark/palette_reference.cpp src/palette_render.cpp -o /tmp/palette-reference
/tmp/palette-reference artifacts/dither-app/netbook-ecolor256.rgb > /tmp/stock_palette.h
cmp /tmp/stock_palette.h src/epoc/stock_palette.h
```

The reference program also accepts raw 320×240 RGB24 input and arguments for palette mode, scale, bits per channel and expanded-cache selection. Modes 0 through 3 are nearest, Bayer 2×2, Bayer 4×4 and bilinear Bayer 4×4. The RGB bit argument is 4 or 5. The final cache argument is 1 for expanded or 0 for compact. Output is a PPM image.

The host suite compares direct indexed rendering with the full-frame reference, verifies both Bayer matrices, exercises odd strides and guards, and checks reuse of old blocks after palette, zoom and rendering changes. Its repeated-frame checks establish bit stability for equal source pixels. On-panel perception and motion-induced texture visibility have yet to be assessed with a viewer.
