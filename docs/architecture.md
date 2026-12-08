# Architecture

The benchmark is a standalone E32 executable. Its five measurements call the R5 SDK directly, each in a separately trapped function. A shared file logger records raw counts, ticks and EPOC status codes. Only the benchmark entry point opens the log and coordinates tests.

| Service | R5 interface used | Evidence and remaining choice |
|---|---|---|
| Files | `RFs`, `RFile` in `f32file.h`, `efsrv.lib` | Sequential descriptor reads. The player can wrap these behind a bounded byte source. |
| Display | `RWsSession`, `CWsScreenDevice`, `RBackedUpWindow`, `CWindowGc` and `CWsBitmap` in `w32std.h`. Bitmap scanlines come from `fbs.h`. | R5 Window Server and graphics SDK samples establish the API family. The probe stages RGB565 and reports the native mode. Measure conversion and blit cost on the netBook before choosing the staging format. |
| Sound | `RDevSound` in `d32snd.h` and `d32snd.inl`, using the installed `Sound` logical channel via EUSER | The SDK declares asynchronous 8 kHz A-law playback, cancellation, buffer setup and `BytesPlayed`. The benchmark streams A-law to probe the device path. AVI audio will remain PCM. |
| Timing | `RTimer::After`, `User::TickCount`, `UserHal::TickPeriod` | Measure request completion and tick granularity. Validate long-run clock behaviour before choosing a synchronization strategy. |
| Memory | `UserHal::MemoryInfo`, `User::Heap().Available` | System RAM statistics and the benchmark process's current heap capacity are separate measurements. |

## Player boundaries for later phases

Keep RIFF/AVI parsing, Cinepak state and playback policy in portable C++98. Use explicit buffer lengths and validate sizes, offsets and arithmetic before accessing data. Allocate decode state, codebooks and frame buffers before entering the decode loop. Keep decode and timestamp math integer-only. A platform adapter owns file I/O, display, asynchronous sound, timing and application services. The decoder writes to caller-provided storage.

Consider the audio sample count as the playback clock if the device counter proves monotonic and closely tracks audible output. The renderer can decide when to present or skip based on video timestamps and that clock. Verify timing and buffer ownership before committing to this design. EIKON owns the application lifecycle in the GUI phase.

## Phase 1 AVI interface

`src/avi.h` defines a synchronous, exact-read `AviSource`. The caller owns the source and keeps its size and contents stable during iteration. After `Open` returns `AviOk`, use `Format` for dimensions, PCM layout and stream start/rate/scale fields. Call `Next` until `AviEnd` or an error. Each packet has a file offset and byte count. The caller reads the payload into its own buffer. A zero-byte video packet is retained in stream order so later playback policy can account for the frame position.

The supported input is a single AVI 1.0 RIFF with one Cinepak `cvid` video stream and one mono PCM stream at 8 kHz, with 8- or 16-bit samples. Other stream types and unknown chunks are skipped by bounded offsets. The reader traverses the `movi` list and up to eight levels of `rec ` grouping, validates chunk padding and PCM block alignment, and does not consult the optional `idx1` for sequential playback. Multi-RIFF OpenDML, seeking and codec payload validation are outside this parser. The reader uses fixed storage and no platform APIs.

## Phase 2 Cinepak interface

`src/cinepak.h` binds a caller-owned RGB24 surface with explicit dimensions, stride and byte capacity. Its contents persist between frames so skipped blocks and repeat packets retain the previous image. Allocate the decoder object and surface before playback. The object holds two fixed 256-entry codebooks for each of up to 32 strips. The RGB24 surface needs 225 KiB at 320×240 with tight rows. Both codebook colour conversion and block drawing use integer math, with no allocation in decoding.

The implementation handles the target AVI Cinepak colour profile using full-width horizontal strips, V1 and V4 blocks, full and selective codebook updates, grayscale vectors, inherited strip codebooks and skipped blocks. Width and height must be multiples of four. External video palettes, partial-width strips and Sega container extensions are outside the profile. A malformed packet may leave a partially updated surface. The decoder invalidates the sequence after a decode error. Reset and restart from a frame with sufficient codebook and picture data before displaying further output.

## Phase 3 indexed display backend

`src/epoc/indexed_display.h` owns the R5 Window Server session, backed-up window, graphics context, native `EColor256` staging bitmap and one reusable scanline. It accepts a caller-owned RGB24 surface with explicit byte length and stride. It validates the complete source span before copying and does not retain the caller's pointer. The backend requires a native 256-colour screen large enough for the requested surface. It uses the SDK's default fixed palette, with four bits per channel indexing a 4 KiB translation table prepared once during construction.

Upload converts and copies each scanline into the staging bitmap. Present blits through the Window Server and flushes commands. The caller owns pacing, focus/lifecycle policy and any decision to skip a frame. The synchronous screen sample is for diagnostics and is outside the normal presentation call.

## Phase 4 audio backend

`src/epoc/pcm_audio.h` owns the stock R5 `RDevSound` channel and one stable 800-byte staging descriptor. It requires an installed active scheduler and an observer on the same thread. `Submit` accepts up to 800 samples of 8 kHz mono unsigned PCM8 or signed little-endian PCM16. It converts into the staging descriptor before returning, so the caller may reuse its input immediately. A second request is rejected while a completion is outstanding. The observer may submit the next buffer from its callback.

The portable `src/pcm_alaw.cpp` converter validates capacity and PCM alignment before writing and uses integer arithmetic. AVI audio remains PCM. A-law is the output encoding accepted by the confirmed R5 driver interface. `BufferComplete` reports driver acceptance. `SamplesPlayed` separately reports the driver's byte counter, which corresponds to samples on this path. `Stop` completes cancellation, flushes queued sound and resets the counter. This backend leaves stream scheduling and A/V drift correction to the playback layer.

## Phase 5 playback integration

`src/epoc/avi_playback.cpp` uses separate AVI cursors for PCM and Cinepak over bounded position reads from one R5 file handle. Each cursor has an 8 KiB structural cache. The player preallocates its decoder state, RGB surface, compressed packet buffer and audio block. Audio refills through the driver's active-object callback. The lower-priority video timer allows that callback to run between video jobs.

The driver's played-sample count controls video time while audio is active. The portable `PlaybackClock` expresses frame deadlines in sample units and carries the rational frame-rate remainder between frames. The player decodes a frame and can upload it before its deadline. It presents at or after the deadline and drops presentation when the next frame is already due. Decoding still updates the reference surface for skipped presentations. When audio has fully drained, the R5 monotonic tick count advances any remaining video from the final audio position.

The original Phase 5 launcher looks for `Cinema.avi` at the root of C:, D: and E:, in that order. This build supports AVI 1.0 files with both stream starts at zero, up to 320×240, 8 kHz mono PCM, and individual compressed video packets up to 256 KiB. File selection, pause, seek and exit controls belong to the later EIKON phase.

## Phase 6 indexed decode and I/O profiling

The portable decoder can also bind an 8-bit surface and borrow the R5 display's RGB444 palette table for the sequence. It converts each codebook entry to palette indices when that entry changes. V1 and V4 drawing then write indices directly. The display backend uploads indexed scanlines without per-pixel conversion. The 320×240 playback surface shrinks from 225 KiB to 75 KiB. RGB24 remains available for reference comparisons and the separate Phase 3 display probe.

Each AVI cursor can reuse payload bytes found in its structural read cache. The player logs actual file-server read calls and ticks separately for each cursor, including startup/header reads. It also reports how many payload bytes the cache supplied. Reads stay positional and bounded by the validated AVI spans.

The diagnostic launcher prefers the drive it was launched from when that drive is C:, D: or E:. It then tries the other fixture paths. Both the launch drive and the actual input drive appear in the report.

## Phase 7 EIKON shell

The EIKON app owns file selection and playback controls. It starts a sibling E32 worker process and passes the selected path as its command line. The worker runs the existing audio-master playback engine on its own active scheduler. The GUI watches process completion, reports the exit result, and can stop the worker. The worker owns its Window Server window and audio channel so these resources have the worker's lifetime.

The host converter encodes the video first, reads back its frame count, then muxes that video with an exact PCM sample count. This preserves a single-RIFF AVI and keeps the converter's FFmpeg dependencies on the host.

## Player controls and recognizer

The EIKON shell displays clip metadata through the same bounded AVI parser as playback. It shares aligned settings with its worker through an R5 named chunk. The worker applies zoom on presentation and PCM gain before queuing its next buffer. Dragging uses the worker's Window Server pointer events; the window stays within the screen bounds. The 1:1 path retains the indexed BitBlt. Other modes use Window Server bitmap scaling.

The separately installable R5 recognizer uses the application architecture's file recognizer interface. It checks AVI type and supported stream metadata before returning the Cinema application UID. Opening the file passes its full path to the native app, which selects it and starts the worker.

## Indexed scaling

Windowed half-size samples every other index in both axes. Exact doubling expands each palette byte into a precomputed two-pixel pair and reuses the expanded row for consecutive output rows. Aspect-fit full screen uses precomputed source-coordinate maps when exact doubling does not apply. Each mode stages into a native indexed bitmap sized to its display region. The Window Server receives an unscaled BitBlt in every mode.

The scratch scanline and coordinate maps are allocated before decoding. A mode change may allocate a replacement bitmap, and normal uploads reuse it. The largest staging bitmap uses 300 KiB at 640×480 before metadata and the separate window backup. Colour scaling is nearest-neighbour and preserves the existing palette.

### Direct writes into the doubled staging bitmap

For exact 2:1, the bitmap subclass locks the R5 FBS heap, takes the address of its own indexed staging bitmap, and expands each row directly into the bitmap. It copies that row to the adjacent row, then unlocks before Window Server presentation. The address never escapes the lock. The old scanline path remains available if direct access returns no usable address. Half-size, native-size, and non-integral aspect-fit modes keep their existing upload paths.

### Partial updates for doubled video

The indexed decoder accumulates the left and right changed block bounds for each four-pixel-high band until the player presents the image. Updates from video packets whose presentation was dropped remain in that state. The player merges adjacent equal spans and uses a full blit if the result exceeds 12 rectangles or half the source image area. It also forces a full blit after display initialization or a zoom change.

At exact doubling, the display maps the selected source rectangles to the scaled bitmap, blits those areas, and submits the matching Window Server update region. A frame with no pending visual changes needs no blit. The full frame still enters the staging bitmap, so this optimization primarily reduces presentation cost.

## Experimental netBook LCD presentation

The EIKON UI and playback worker share aligned zoom, volume, foreground-group and
visibility request and acknowledgement through the existing global chunk. **Fast full screen (netBook)**
is an explicit zoom choice. The worker checks keyboard focus before direct
presentation, and uses the ordinary Window Server path when the check fails.
The LCD path is limited to 320×240 indexed input on a 640×480 EColor256 display.
It uses R5 `UserSvr::ScreenInfo` from `euser.lib`. A Window Server reference blit
must match sampled palette indices at the proposed framebuffer address, pitch
and doubled pixel positions before the worker writes there. Scaling writes
straight to the LCD when a frame is due on the audio-derived playback clock.

The EIKON menu hooks request that the worker hide its Window Server window.
The worker stops presenting, hides the window, and acknowledges that exact
request after a Window Server round trip. The UI then redraws before EIKON
shows its menu. Audio continues while video is hidden. A UI timer checks
EIKON menu visibility and Window Server focus, then requests that the worker
show video again. Fast full screen returns to 1:1 unless explicitly selected
again. Focus loss while rendering directly
switches to native zoom. On completion the worker hides its window before
closing the session, and the UI explicitly redraws after the worker exits.
Stop uses the menu handoff before terminating the worker. Keyboard focus does
not guarantee an unobstructed screen. External same-focus overlays and focus
changes during an in-flight copy remain risks on R5.

## Ordered palette rendering

The optional ordered modes share a portable palette renderer. Cinepak retains RGB24 for live rendering changes and caches palette tile keys when codebooks update. At native size and 2× it writes changed vectors directly into a persistent EColor256 surface. See the [rendering design and netBook measurements](ordered-dithering.md).
