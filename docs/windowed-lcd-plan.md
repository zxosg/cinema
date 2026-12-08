# Cinema UI and windowed LCD rendering

## UI changes

| Request | Implementation and acceptance |
|---|---|
| System canvas shadow | Apply ER5 `RWindowBase::SetShadowHeight` and `SetShadowDisabled` to the worker’s top-level video window. Show the shadow in windowed zooms, including when the controls are hidden. Clear it in both full-screen modes. Verify a shadow clips at screen edges and disappears with the canvas. |
| Zoom and dithering keys | Move plain **1**, **2**, and **3** to 0.5×, 1×, and 2×. Route through the existing zoom commands and availability checks. **D** cycles nearest colour, Bayer 2×2, and Bayer 4×4 for Cinepak and MS Video 1. PNT1/PNT2 keep their encoded colours. Keep the Colours menu available for direct selection. |
| Playlist navigation | Route plain **N** and **P** through the existing next and previous commands. Keep Ctrl+N and Ctrl+Shift+N. Verify repeats and focus routing with the playlist pane open and with a file picker active. |
| Add file or folder | Split Add into **Add file** and **Add folder**. Reuse the current draft playlist, supported-clip validation, duplicate handling, and capacity checks. Start with immediate folder contents in filename order. Batch the update and report added, duplicate, unsupported, and capacity-limited entries. |
| Slow System shell browsing | Time cold and warm opens of the same directory with recognizer enabled and disabled, then compare app icon and document icon loading separately. The recognizer currently opens every AVI it inspects and performs several synchronous structural reads. Measure call count and time on C: and D: before choosing a change. If recognition dominates, evaluate a bounded header read with a cache keyed by file identity and modification metadata. Preserve opening supported AVIs from the shell and test unsupported and malformed files. |
| Menu key | Pause through a temporary menu hold, keeping user pause state independent. In windowed zooms, show the last frame through Window Server while the menu is open. In full screen, hide the canvas without changing the configured zoom. Resume only if the menu caused the pause and the same playback process is still active. Test cancellation, submenus, focus loss, and commands that open another dialog. |

Cinema 0.3.26 routes the Menu key and pen-opened menus through the
same temporary hold. The worker acknowledges the Window Server
handoff separately from the user's pause setting. The shortcut and
playlist changes are part of the same build.

On the netBook, a standalone pass through `D:\Video` found 18 AVI files.
Directory enumeration took 0–16 ms. Opening and parsing their headers
took 0.80–1.11 s per pass (median 0.86 s) and made 490 positioned reads
in each of nine passes. This isolates file-header cost. The System shell
with and without the recognizer still needs an end-to-end comparison,
including icon loading. [Header timing log](../artifacts/shell-header-0326/transfer/CinemaHeader326.txt)

Cinema 0.3.27 uses extension-only shell recognition and validates the AVI
when opened. An isolated AppArc probe over the same 18 files measured
about 0.81 s per pass for the 0.3.26 recognizer and about 2 ms per pass for
0.3.27. Both recognized all 18 files. The older probe recorded its
timings before panicking during cleanup. The revised recognizer
completed in a separate probe. These are recognizer timings.
[Old recognizer](../artifacts/shell-recognizer-0327/transfer/CinemaRdlV327.txt) ·
[New recognizer](../artifacts/shell-recognizer-0327/transfer/CinemaRdlN327.txt)

## ER5 SDK findings

Sources checked were the installed ER5 `epoc32/include` headers,
`epoc32/release/marm/rel/ws32.lib`, and the SDK HTML reference under
`sysdoc/cpp/wserv`.

| Area | ER5 facilities and limits |
|---|---|
| Physical LCD | `UserSvr::ScreenInfo` in `e32svr.h` supplies an address-valid flag, an address, and screen dimensions. It supplies neither pitch nor window ownership. Cinema’s existing netBook path checks EColor256 and 640×480, then compares a Window Server blit against the assumed 640-byte pitch and 512-byte palette prefix. |
| Geometry | `RWindowBase::Position`, `Size`, and `InquireOffset` are available. The last reports the relative offset between windows. Verify the physical origin against a Window Server test pattern at multiple placements. Read display mode and rotation through `CWsScreenDevice`. |
| Clipping and exposure | `RWindow::GetInvalidRegion` reports pending redraw. `CWindowGc::SetClippingRegion` restricts GC drawing. Window Server handles occlusion for `RBackedUpWindow` and supports region-limited `UpdateScreen`. None of these calls authorizes raw framebuffer writes. `RWsSession::RedrawReady` and `GetRedraw` are redraw notifications. |
| Focus, overlays, mode changes | The SDK declares focus events, window-group list change notifications, `EEventScreenDeviceChanged`, and switch-on, password, and error events. Cinema listens for focus and screen-device changes. A focus check, redraw event or group-list snapshot cannot establish that the canvas is unobscured throughout a raw write. |
| Direct access APIs | No `CDirectScreenAccess` or `RDirectScreenAccess` was found in the SDK headers, Window Server HTML reference, or ARM Window Server import library. The checked APIs provide no documented visible-region grant with synchronous revocation for arbitrary system overlays. |
| Shadows | The SDK documents system shadows for top-level windows. The video canvas is constructed under its own window group, independently of the controls window. Use the per-window APIs and retain the system shadow vector. |

## Sequence and qualification

1. Validate the 1:1 EColor256 destination descriptor and copy routine on
   guarded memory. The prototype checks pitch, source length, rectangle
   bounds, format and geometry generation before the first write. It
   covers odd X positions and does not require aligned addresses.
2. Verify physical canvas origin and pitch on the netBook with a
   Window Server test pattern and read-only LCD comparisons. Reading
   matching pixels establishes geometry at that instant.
3. Implement a suspend request and worker acknowledgement separate
   from canvas visibility. Acknowledge only after the current direct
   write has ended. Invalidate the geometry generation before moving,
   resizing, dragging or exposing app UI. Render through Window Server
   during the transition and repaint the full current frame before
   reactivation. A generation detects Cinema’s own geometry changes.
4. Offer an experimental backend independent of zoom, with Window Server
   as the default. ER5 overlays can race LCD writes. Check focus, canvas
   visibility, drag state and sample pixels from the previous presentation
   to detect when Window Server changed the surface. If a probe changes,
   present through Window Server and qualify the new reference frame.
   The chosen zoom determines whether to copy, double or resample.
5. Compare identical Cinepak/PNT1/PNT2 inputs and positions. Record
   average, p95 and p99 rendering time, presented and dropped frames,
   direct frames, fallback reasons, geometry changes, audio underruns
   and memory. Test all edges, odd coordinates, drag, menus, playlists,
   app switching, alarms, dialogs, display changes, suspend/resume and
   natural playback completion. Check pixels outside the video
   rectangle as well as continuity of seek and audio. Compare packed
   C++ and ARMv4 only after these checks pass.

## Experimental backend

Cinema 0.3.25 adds **Display → Experimental LCD**. It starts off each
time Cinema opens. With it enabled, the 0.5×, 1×, 2× and ordinary Full
screen zooms can present directly. The original **Fast full screen**
option remains available independently. Known dialogs and menus use the
existing hide request and worker acknowledgement. Dragging, focus loss,
screen-mode events, and changes to canvas position or size invalidate
the qualified surface. The worker keeps decoded pixels in its own buffers.

At each new position or geometry, a Window Server blit supplies the
read-only reference. The worker checks the LCD address, 640×480 EColor256
layout, screen rectangle and sample pixels before attempting the first
direct frame. Polling sample pixels catches some external overlays but
cannot detect overlays between sample points or between the check and copy.
The portable destination guard limits writes to the validated canvas
inside the netBook's 640-byte pitch and 480 pixel rows.

Build the synthetic hardware check with
`python3 benchmark/build-over-ssh.py --display --windowed-lcd`.
The probe checks three 1× locations and one each at 0.5×, 2×, and
aspect-fit. For each location it compares a Window Server frame in
read-only mode before testing the direct copy and checking pixels outside
the canvas. It writes the results to `C:/CinemaWindowedLcd.txt`.

On the netBook, all six placements matched the expected pixels in the
Window Server reference and the subsequent direct frame. The probe
observed no changed pixels outside the canvas during those direct frames.
The playback worker also recorded 1,122 direct frames out of 1,165
presented across four experimental runs. Those runs changed zoom or
visibility, so they cannot establish parity with Fast Full.
[Geometry probe](../artifacts/windowed-lcd-probe/transfer/CinemaWindowedLcd.txt)

## Matched full-size presentation test

The standalone benchmark replayed the same 783-frame PNT2 motion clip
from D: at 320×240, 15 fps, and 640×480 output. Render configurations
`800t`, `700t`, and `600t` select Window Server, Experimental LCD, and
Fast Full with per-frame tracing. All three completed with zero
audio-empty observations. Presentation percentiles use presented frames
and 15.625 ms system ticks. Window Server upload time is recorded separately.

| Backend | Presented | Dropped | Direct | Present mean / p95 / p99 | Upload + present |
|---|---:|---:|---:|---:|---:|
| Window Server | 239 | 544 | 0 | 61.2 / 78.1 / 78.1 ms | 28.5 s |
| Experimental LCD | 782 | 1 | 781 | 20.2 / 31.3 / 31.3 ms | 15.8 s |
| Fast Full | 774 | 9 | 762 | 17.5 / 31.3 / 93.8 ms | 13.5 s |

[Window Server trace](../artifacts/netbook/lcd-compare-6ad897d03f114b32/window-server.txt) ·
[Experimental LCD trace](../artifacts/netbook/lcd-compare-6ad897d03f114b32/experimental.txt) ·
[Fast Full trace](../artifacts/netbook/lcd-compare-6ad897d03f114b32/fast-full.txt)
