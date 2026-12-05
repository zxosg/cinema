# Decision log

## Phase 0, 4 December 2026

- **Reuse the R5 SDK sample build as the executable template.** MCP reported GCC `3.0-psion-98r2` and built bundled E32 Hello successfully. Its custom source endpoint ran with flags limited to `-march=armv4t -c`, then failed to find the R5 headers. With approval, the benchmark used the dedicated Synology SDK SSH account for compile, link and conversion. The adjacent local PatiSonic folder contained no recipe, so the verified Hello MARM executable recipe provided the startup and UID conventions.
- **Probe the stock Window Server path.** The R5 SDK has backed-up windows and bitmap blits. The benchmark includes scanline upload, colour conversion as needed, and a per-frame server round trip. It avoids direct framebuffer access, ROM modifications and custom drivers.
- **Probe A-law output from the SDK sound channel.** `RDevSound::PlayAlawData` is declared in R5 and the ER5 branch of the archived Frozen Bubble port uses it. Its other mixer variant references `CMdaAudioOutputStream`, whose header was absent at the expected R5 SDK archive include path. Treat that API as unverified for this target. If device tests support A-law and a native PCM route remains unavailable, evaluate conversion from AVI PCM at the platform audio boundary against CPU budget and sound quality.
- **Use existing examples as API evidence.** The Frozen Bubble archive includes GPL-2.0-or-later notices. The benchmark uses original code and SDK declarations. No third-party implementation or decoder source was incorporated.
- **Keep Phase 0 isolated.** The workspace arrived without usable Git metadata, history or a remote. The Phase 0 files are committed to a standalone `phase-0` branch, with a portable Git bundle. No main branch or remote change was made.

## Doom port display review

The local Doom port's native path writes palette indices straight to the LCD framebuffer. It obtains the framebuffer address via `UserSvr::ScreenInfo`, calculates the pitch from the screen width and depth, and assumes a 512-byte palette prefix on 8-bit ER5 StrongARM devices. Its default game mode is 320×200. Its 256-entry colour map translates the game palette to the stock EPOC palette in the per-pixel copy. The emulator uses a Window Server blit to show the emulated framebuffer. See `epoc/src/i_video.cpp` (`BlitImage`, `VID_SetMode`, palette setup) and `epoc/src/video.cpp` (`CGameScreen`, `CreateGameScreenL`). These are source observations without netBook throughput measurements.

Use native `EColor256` staging as the first controlled Window Server comparison. Time palette mapping or bitmap upload, blit, and readback separately. Consider Doom's direct LCD approach only as a separate experiment after checking the actual framebuffer layout, bounds, and behaviour during window overlap, focus changes and suspend/resume. The port's fixed palette prefix is a hardware assumption. The archive includes the GNU GPL and separate game license material. No port code or assets were incorporated.

## Phase 0 display measurements

Use native `EColor256` staging through Window Server as the display baseline for later phases. The original netBook measured 45.90 benchmark iterations/s for indexed staging and 3.29 for RGB565. The indexed workload averaged 21.79 ms per frame, leaving scope to measure the remaining playback costs without adopting direct LCD access. The palette mapping cost for decoded material and concurrent playback performance remain open. See [the validation report](validation-report.md).

## Phase 1 AVI parsing

Use sequential `movi` traversal over a caller-owned random-read source. This preserves packet interleaving and keeps a bounded reader independent of EPOC, decoder buffers and AVI index variations. Retain the AVI stream time bases and starts so playback can later decide how to schedule packets. Format restrictions match the initial conversion and playback target. Codec payload checks will belong to the decoder.

## Phase 2 Cinepak reconstruction

Implement the Cinepak bitstream directly from Tim Ferguson's reverse-engineered AVI/QT format description. Check compatibility against FFmpeg's output. FFmpeg's decoder is LGPL-2.1-or-later and runs here as an external reference executable. No third-party decoder source or code tables are included in Cinema. [Cinepak format description](https://multimedia.cx/mirror/cinepak.txt) · [FFmpeg decoder and license notice](https://www.ffmpeg.org/doxygen/trunk/cinepak_8c_source.html)

Use RGB24 as the portable reference output. Keep native indexed staging in the display backend so palette lookup and display performance can be evaluated separately. Platform integration and on-device performance measurements remain later phases.

## Phase 3 indexed presentation

Keep RGB24 as the decoder boundary and perform palette mapping in the R5 display backend. Use a 4 KiB RGB444-to-system-palette table to avoid calling the palette search for every pixel. The table trades colour precision for a bounded lookup and small fixed storage. Actual colour quality and RGB24-to-indexed timing remain to be checked on the netBook. Use the existing backed-up Window Server path and keep the independent Phase 0 benchmark available for repeat measurements.

## Phase 4 asynchronous audio

Use the measured `RDevSound` 8 kHz mono channel through a `CActive` request. Retain the AVI PCM format and convert to G.711 A-law only at the output boundary. Earlier measurements established the stock A-law path on this netBook. A native PCM device path remains unverified. Keep acceptance and playback counters distinct for the later synchronization work. The probe checks the counter during drain and starts another stream after cancellation and reset.

## Phase 5 playback clock

Use the played-sample counter validated by the Phase 4 probe as the master clock, keeping completed writes as a separate count. Use independent sequential packet cursors to avoid holding up PCM refill behind a video deadline. Drop late presentation while maintaining Cinepak reference state. Support zero-based streams in the initial playback profile. Leave offset starts and interactive playback controls outside the standalone bring-up executable. Use the Phase 6 device measurements to evaluate missed deadlines, audible gaps and whether decode-to-indexed optimization is needed.

## Phase 6 optimization

Use direct indexed Cinepak output for the netBook. Moving the existing palette lookup into codebook reconstruction preserves the mapping and avoids walking every RGB24 pixel a second time. Reuse existing file-cache bytes before another file-server read. Keep render scheduling and the audio clock as in Phase 5 so the next device logs can compare the changes against the measured baseline. Timing actual file calls will help distinguish storage costs from decode, upload and presentation.

## Phase 7 application and package

Use a stock EIKON File menu and the SDK file dialog. Run the existing playback scheduler in a sibling process to keep the app scheduler responsive and isolate playback errors. Use the provisional package UID `0x0F9C2B74` and the installed SDK's resource and SIS tools through the PatiSonic Wine build route. The initial package uses the default app icon. [R5 application information files](https://waghornswood.net.nz/Auda/psion/sysdoc/adk/DevTools/Tool_Guide_aiftool.html)

## Opt-in direct display experiment

Use the ER5 framebuffer layout observed in EDOOM as a candidate and check it
against a Cinema frame drawn through Window Server before enabling writes.
Limit this experiment to the original netBook geometry and keep conventional
Window Server presentation available. Opening Cinema's menu returns playback
to 1:1, with audio continuing. Repaint from the decoded frame on fallback so a
saved LCD region cannot overwrite a menu or another window.

## Cinema 0.2.8 window handoff

The 0.2.7 hardware run showed that changing zoom before showing a menu could
leave the worker's foreground window covering the menu. Hide the window and
wait for a Window Server acknowledgement before drawing the menu. Keep the
video hidden until a zoom is explicitly selected so a submenu or dialog
cannot race the worker's next frame. Continue audio and skip presentation
while hidden. Hide and release the worker window on exit, then repaint the
app view from the UI process.

## Cinema 0.3.0 focus and playback controls

Hiding the video window on focus loss applies to both Window Server and
direct LCD presentation. Background audio continues, and regaining focus
after fast full screen returns to 1:1. The stock R5 A-law API has no
stream pause operation. Pause stops submitting new buffers and waits for
queued samples to play. The audio-derived playback clock and stream cursors
stay at that point until Play/Pause is pressed again. Volume remains local
to Cinema, with a quadratic gain curve so the low settings are easier to
distinguish. Menu commands and keyboard shortcuts remain available with
the playback window filling the display.

## Cinema 0.3.1 sound level and compact controls

PatiSonic's netBook log reported volume capability mask 0x1f and a numeric
maximum of 7. PatiSonic set numeric level 4 at 54% with status zero.
Cinema 0.3.0 changed only the PCM level. Use the same capability-led ER5
volume configuration in Cinema and send unattenuated PCM at nonzero
levels when the driver accepts the setting. Use the nearest supported
preset when numeric volume is unavailable or rejected, and software
attenuation when neither setting succeeds. Keep the player compact by
adapting PatiSonic's native grid and font sizing and defaulting to 0.5:1.

## Cinema 0.3.9 menu and recognizer installation

PatiSonic groups file operations, navigation, settings and About under
separate headings and shows shortcuts beside frequent commands. Cinema's
File menu had accumulated playback, seek, playlist and About actions.
Split them into Playback, Playlist, and About while keeping separate Zoom
and Audio headings. Dim commands that cannot run in the current state.

Install the Cinema AVI recognizer on C: through the main package. The
original netBook already had a Cinema recognizer under `C:\System\Recogs`.
Reuse that path for the bundled registration and share the GUI's bounded
header reader with the recognizer. Keeping its format checks avoids
claiming AVI files with other codecs.
