# Cinema layout proposal

[Wireframe](ui-layout-sketch.png) shown at 1:1 video zoom on a 640×480
netBook. The playlist is open in the sketch. It would start closed.

## Screenshot review

The screenshot downloaded from the reconnected netBook shows the small
video canvas to the right of the Cinema panel. The panel already uses a
compact font and shows a percentage in its title strip. The second row
is dedicated to volume buttons, clip properties span two rows, and the
panel shows neither elapsed time nor zoom. PatiSonic's earlier screenshot
shows the aligned time and volume fields used as a reference here.
Static screenshots do not establish keyboard, drag, playback or contrast
behavior on the LCD.

## Proposed behavior

- Keep the 6-point Arial body text and 8-point bold title. Use a roughly
  320-pixel-wide panel so standard AVI properties fit in one row. Show the
  filename on its own row and the playback state and zoom in the title.
- Keep one playback row with Open, Play/Pause/Resume, Stop and Zoom. Make
  the volume meter adjustable by tapping, and show its percentage. Keep
  mute in the Audio menu and reassign its existing Ctrl+M shortcut to Ctrl+U.
- Show a read-only progress bar with elapsed and total time. Use the
  worker's audio sample position for elapsed time so it freezes on pause.
  Use validated AVI timing for total time and show an unknown total when
  duration cannot be determined. Consider seeking separately.
- Drag the title bar to move the panel and canvas together. Snap the
  canvas to the panel's upper-left edge and clamp their combined windowed
  footprint to the EIKON work area. Start at 0.5:1. Keep larger zooms when
  the pair fits, and leave standard and fast full screen in the Zoom menu.
- Ctrl+M zooms in and Ctrl+Shift+M zooms out. Space and Enter pause/resume,
  and Esc stops in the player. Dialogs and the playlist retain their
  usual Enter and Esc handling.
- Open the PatiSonic-style playlist as a separate optional pane. Show the
  selected clip and provide Add, Remove, Prev and Next there. Double-tap or
  Enter launches the selected clip. Advance on natural completion, and
  preserve list order, selection and the last folder between sessions.

## Implementation order

1. Build the compact panel, linked window positioning, and keyboard
   shortcuts on a UI branch. Verify clipping and drag bounds at 0.5:1 and
   1:1, and retain foreground, menu and full-screen handoffs.
2. Publish the playback position and state from the worker over the
   existing shared chunk. Refresh the time and progress fields at a
   modest UI rate. Add the volume meter and verify EPOC driver readback.
3. Build the optional playlist, then exercise file opening, queue advance,
   keyboard focus, pause and Stop, switching apps and suspend/resume on the
   netBook. Re-run the sustained 12/15 fps fixtures with the UI changes.

## PatiSonic-style UI refinements

PatiSonic reads as a single compact window. Its border encloses the
controls, the status sits in a light-blue box, and the red close button
is easy to spot. Cinema’s title bar and meters already work in the same
style, but the body blends into the desktop and the buttons look heavier.
[Side-by-side netBook screenshot](../artifacts/netbook/cinema-0311-ui-az6th6v7/transfer/Screen%202002-01-08%2010-43-20.png)

- **Frame and title bar** — Add a one-pixel dark border around the control
  panel. Put playback state and zoom in a light-blue rectangle next to a
  red close button. Keep the rest of the title bar draggable. Route the
  close button through Cinema’s existing close command.
- **Rows and typography** — Add thin light-gray separators. Align **File:**,
  **Format:**, **Volume:** and **Progress:** in one bold label column, with
  normal-weight values. Keep format details on a single row and truncate
  long filenames within their field.
- **Buttons** — Keep Open, Play/Pause, Stop and Zoom in one row. Use
  PatiSonic’s shallower bevel, tighter spacing, and small Arial labels
  while preserving the tap area.
- **`F` toggle** — The first press should remember the current zoom and
  enter **Fast full screen**. The second should restore that exact zoom,
  including 2:1. Keep the remembered zoom distinct from the temporary
  fallback used for menus and focus changes, so those handoffs don’t
  overwrite it.

The screenshot supports the layout comparison. Close-button hit testing,
title-bar dragging, and the `F` round trip still need on-device
verification after implementation.

## Revised player buttons and playlist editing

Keep the main panel 320 pixels wide. Use a shared, vertically centred
text baseline per row for bold labels and normal-weight values. Put the
zoom ratio in the File row, keep format details on one line, and show
Loop On/Off beside the volume meter. Place elapsed and total time beside
the progress meter.

The main button row is **Play/Pause · Stop · Prev · Next · Zoom · Loop**.
Keep **Open AVI** in the File menu and on Ctrl+O. Prev and Next navigate
the saved playlist. The Loop button and Playback menu share one setting.

The playlist pane's button row is **Add · Remove · Cancel · OK**. Opening
the pane creates an editable copy of the saved queue. Add and Remove
affect that copy. **OK** saves the edited queue and closes the pane.
**Cancel** or Esc closes the pane and discards unsaved edits. Playback
and automatic advance continue to use the saved queue while edits are
pending.

## Background video and canvas gestures

H toggles the main controls while Cinema has focus. Bringing Cinema back
to the foreground shows the controls again. With Always on top enabled,
only the video canvas remains visible when Cinema is in the background.

- A single tap inside the background canvas has no action.
- When only the video canvas is visible, allow it to move anywhere it fits
  on the screen. Hidden controls and playlist windows impose no drag limits.
  Dragging the background canvas leaves keyboard focus with the active app.
- When the controls return or the playlist becomes visible, arrange the
  visible windows to fit on screen. Keep the canvas docked above the
  controls and as close as possible to its last dragged position.
- Double-tapping the canvas brings Cinema to the foreground and shows its
  controls at the new position.
- Keyboard input and pointer events outside the canvas go to the active
  app as usual.
- Keep the playback worker at normal EPOC process priority when Cinema
  loses focus. Always on top changes the canvas stacking order only.
  Verify that the worker stays at normal priority across app switches
  and that playback continues while the other app has focus.

Verify these gestures on the netBook before enabling the background
overlay in a release.

## About dialog

Show the current release and credits as `Cinema [version] | Omega / Patisoners 2026`.
List the EPOC R5 components used by the app and playback worker. Use two
lines for readability on the netBook.

- EIKON, CONE, AppArc, and Window Server (WS32)
- GDI, Font and Bitmap Server (FBSCLI), File Server (EFSRV), EUSER, and RDevSound

End the dialog with `MIT License` to identify Cinema's license.
