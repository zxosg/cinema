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
