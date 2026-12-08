# Implementation plan

Target the original 190 MHz StrongARM Psion netBook with EPOC R5. The minimum is sustained 320×240 colour at 12 fps with synchronized 8 kHz mono audio. The stretch goal is 15 fps. The input is Cinepak in standard AVI with PCM audio.

| Phase | Deliverable | Exit evidence |
|---|---|---|
| 0 | SDK inspection and hardware benchmark | Build and hand off a native E32 executable. Review real netBook logs before choosing playback backends or beginning Cinepak work. |
| 1 | Portable AVI parser | Host tests over supported AVI and malformed RIFF sizes, nesting, padding and truncation. Compare stream metadata and packet order with FFmpeg tooling. |
| 2 | Portable Cinepak decoder | Compare reconstructed frames with pinned FFmpeg references. Exercise codebook updates, skipped blocks and malformed chunks. Confirm licensing before importing any implementation. |
| 3 | EPOC display | Measure 320×240 colour upload and presentation costs using the device's actual screen mode. |
| 4 | Asynchronous audio | Validate a stock R5 route for AVI PCM, bounded buffer ownership, cancellation and a usable sample clock. |
| 5 | Playback and A/V synchronization | Exercise startup, end of stream, late video, underruns and audio/video drift. |
| 6 | Device benchmarking and optimization | Measure sustained rate and drift on representative files, first against 12 fps and then 15 fps. Consider ARM assembly only after reviewing Phase 0 results and profiling portable code. |
| 7 | EIKON interface, conversion utility and SIS | Verify the converter, install, launch, playback and uninstall on the original netBook. |

Use a separate branch or PR for each phase and keep main stable. Maintain automated host tests and pinned FFmpeg reference comparisons as the parser and decoder are implemented. The Phase 0 executable measures independent subsystem workloads. The physical run instructions and evidence are in [the validation report](validation-report.md).

The opt-in direct LCD experiment extends Phase 6. Compare Window Server and
fast full screen over the same 60-second fixtures on the netBook before making
a default-mode decision. Check menu, focus, redraw and suspend transitions
alongside frame delivery and audio.

## After display-mode validation

- Add a Loop video toggle. When enabled, restart the current clip on natural
  completion before applying playlist advance. Stop still stops playback.
- Save the last volume, window position and selected zoom across launches.
  Clamp the restored window position to the current work area and apply
  the usual eligibility checks before re-entering fast full screen.
- Apply the [PatiSonic-style UI refinements](ui-plan.md#patisonic-style-ui-refinements)
  and verify the close button, dragging, and F zoom toggle on the netBook.

## Codec expansion

The [Phase E comparison](phase-e-codec-comparison.md) verifies RPZA and SMC
in AVI and compares them with the existing Cinepak and MS Video 1 paths.
SMC is the first candidate for a standalone netBook prototype.
