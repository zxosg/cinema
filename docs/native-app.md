# Cinema for the Psion netBook

## Convert a video

Use Python 3 and FFmpeg with the Cinepak encoder and ffprobe available on PATH.

```sh
python3 tools/convert.py input.mp4 output.avi
python3 tools/convert.py --fps 15 input.mp4 output-15fps.avi
```

The default is 12 fps. The converter fits the picture into 320×240, pads the frame, and writes Cinepak video with 8 kHz mono signed 16-bit PCM in a single RIFF AVI. It pads short or missing soundtracks with silence, trims the PCM based on the encoded frame count, and creates a new AVI without replacing an existing file.

## Install and play

For serial deployments, copy future SIS installers to the root of C:.

1. Transfer [Cinema.sis](../artifacts/app/Cinema.sis) and an AVI to the netBook. Open the SIS in System and select an installation drive. The package installs the app, its menu resource and the playback worker under `\System\Apps\Cinema\`.
2. From Extras, open Cinema. If needed, use System to open `Cinema.app` in the installation directory. The app uses the stock EPOC icon. [R5 application information files](https://waghornswood.net.nz/Auda/psion/sysdoc/adk/DevTools/Tool_Guide_aiftool.html)
3. Choose **File → Open AVI** or press **Ctrl+O** and select the clip. The AVI can be on a different drive from the app. **Ctrl+S** stops playback and **Ctrl+E** closes Cinema.
4. For validation, open the 12 fps fixture, check that it plays to the end and observe flash/beep alignment. Play it again, stop partway through and start it again to check that audio and display resources are released. Close Cinema, then remove it through Add/Remove. Reopen Extras to check that the entry is gone.

The standalone benchmark remains available for gathering timing reports. The installed app uses the same indexed playback engine with native EIKON file selection.

## Build

```sh
python3 app/build.py
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -v
```

The build sends source to the existing Synology SDK container via the dedicated SSH account and builds in an isolated temporary directory. It uses GCC 3.0 with the MARM release flags, PETRAN, and the original R5 `rcomp.exe` and `makesis.exe` under Wine. The output under `artifacts/app/` includes the installable SIS, its three component files and the build log. `0x0F9C2B74` is the provisional development UID for this package and app.

## Cinema 0.2.0 controls

The left panel follows the PatiSonic layout pattern of track information above native action buttons. Cinema shows the selected filename, dimensions, codec, frame rate and PCM format. Use Open, Play and Stop to select, start or replay, and stop clips.

- Drag the video with the pen while it is in a windowed zoom mode.
- Choose **0.5:1**, **1:1**, **2:1** or **Full screen** from the Zoom menu. At 320×240, 2:1 and Full screen both fill the netBook's 640×480 LCD. Tap a full-display video to return to the previous smaller zoom.
- **Vol −**, **Vol +** and **Mute** adjust Cinema's volume from 0% to 100%. The already buffered audio can take a moment to reflect the change.

Cinema 0.3.9 installs the AVI recognizer with the main SIS. It registers
the recognizer in `C:\System\Recogs` even when the app is installed on
another drive. Since Cinema 0.3.27, the shell association matches the
`.avi` extension. Cinema checks the container, codecs, PCM audio and
playback profile when the file is opened. If the EPOC installer reports a conflict with
the older standalone recognizer, remove that legacy package from
Add/Remove before installing the bundled version.

## Fast full screen (netBook)

During playback of a 320×240 clip, use **Display → Zoom to → Fast full screen** to
try direct LCD rendering. **F** also toggles Fast Full with the controls hidden.
Tap the video to return to the previous smaller zoom.
Opening the menu pauses playback and suspends direct LCD writes. Windowed
video holds its frame behind the menu through Window Server, while full-screen playback
hides the canvas and keeps its zoom. Closing the menu resumes playback
once Cinema has focus if it was playing before the menu opened. Audio
already queued to the driver can take a moment to finish.
`C:\CinemaWorker.txt` reports `direct_lcd_frames` and
`lcd_verification_failures` after the playback run.

## Cinema 0.3.0 playback controls

- **Play/Pause** or **Ctrl+P** starts, pauses or resumes playback. Pause takes
  effect after buffered audio finishes playing.
- **Audio → Volume down / Volume up** adjusts Cinema's volume. **Mute/Unmute**
  or **Ctrl+M** toggles silence and restores the previous volume.
- Switching apps hides Cinema's video window. Audio keeps playing. Switching
  back from fast full screen restores the picture at the small windowed zoom.

## Cinema 0.3.1 compact layout and driver volume

The control panel uses PatiSonic's 250-pixel width, 6-point Arial text,
8-point bold title and a grid of native EIKON buttons. It shows the clip
information and current volume. Video opens beside the panel at 0.5:1
by default. Larger zooms and full screen are explicit choices. Leaving
fast full screen for a menu or another app returns to 0.5:1.

The Audio menu and volume buttons set the ER5 sound driver level where
supported. Mute also sends A-law silence. The worker reports the
driver's volume capabilities, mode, value and last set status.

## Full-screen black borders

**Display → Black borders** toggles a black background behind full-screen video.
The menu shows the current On or Off state. It starts On each time Cinema
opens. Use **Full screen** with a widescreen clip to see the top and bottom
borders. A clip that fills the screen has no unused area to cover.

## Canvas dragging and keyboard seeking

Drag the video or the Cinema title bar to move the docked pair. While
the player has focus, Up and Down adjust volume by 10 percentage points.
Left and Right seek backward and forward by five seconds. The target is
clamped to the clip boundaries. Seeking while paused updates the target
frame and stays paused. Backward seeks may take longer on long clips
because Cinema rebuilds the Cinepak decoder state from the beginning.

## Playlist

Open **Playlist → Show playlist** or press **Ctrl+L**. The pane starts hidden. Add or remove
Cinepak AVI clips in the draft queue. **OK** saves the edits and closes the
pane. **Cancel** or Esc closes it and discards draft edits. Enter or
double-tap can play an entry already in the saved queue. The player's
**Prev** and **Next** buttons navigate the saved queue, which advances on
natural completion unless looping is enabled. Choosing full screen closes
the pane. The saved queue order, selected row, and last folder are stored
beside the installed app.

## Cinema 0.3.7 controls and credits

Use **Ctrl+I** or **Playlist → Add file** to add an AVI. **Add folder**
takes an absolute path such as `D:\Video` and adds supported AVIs from
that folder in filename order without duplicating playlist entries. Playlist
rows use 8-point Arial. Up and Down move the selection while the
playlist is open. Left and Right still seek, and the Playback menu has
Back and Forward commands for five-second jumps. **N/P** select the next
or previous clip. Ctrl+N and Ctrl+Shift+N also work.

**1/2/3** choose half, native, and double zoom. **D** cycles nearest colour,
Bayer 2×2, and Bayer 4×4 for clips with adjustable colours.
Since 0.3.29, starting a new clip keeps the previous windowed canvas's
top-left position where the new size and layout allow, including when
the controls are hidden.

The Zoom button can select 2:1. If the enlarged canvas cannot fit above
the controls, it is centered on the screen. Tap it to go back to the
smaller zoom. The selected zoom is reused across clips and playlist
advance. **About → About Cinema** shows the ARM build and credits.
The complete MIT text is installed as `LICENSE.txt` beside Cinema.

## Menus

**File** opens clips and closes Cinema. **Playback** contains transport and
five-second seeks. **Playlist** contains queue actions. **Display** contains
Zoom In (Ctrl+M), Zoom Out (Ctrl+Shift+M), the **Zoom to** submenu, and the
black border, controls visibility, and always-on-top settings. **Audio**
contains volume and mute. **About** contains version, credits, EPOC
components and Cinema's license. Press **F** from the player or playlist
to toggle between fast full screen and the previous zoom.

## Cinema app icon

Cinema 0.3.10 installs `Cinema.aif` beside `Cinema.app`. It includes
the supplied clapperboard at 9, 12, 24, 32, and 48 pixels, each paired
with a positive one-bit mask. White mask pixels preserve the icon,
including its white artwork. Black mask pixels make the background
transparent. Regenerate the packed bitmap inputs from the source PNG
with `python3 tools/make-icons.py`, then build with `python3 app/build.py`.

Cinema 0.3.11 reverses the polarity of all five icon masks. The icon
bitmaps are identical to the ones in 0.3.10.

## Background video and logging

Press H or choose **Display → Hide controls** to toggle the controls. Bringing
Cinema back through the task list shows them again. Enable **Display → Always
on top** to keep a windowed video canvas over the active application while
Cinema is in the background. Drag the canvas without leaving that
application. One tap inside the canvas has no action. Double-tap it to
bring Cinema forward and show the controls.

In Cinema 0.3.19, a canvas shown by itself can be dragged to any position
where it fits on screen. When the controls return, the canvas docks above
them and the visible windows fit within the available area. Full-screen
and undocked 2× playback use a temporary half-size canvas in this mode.
The playback worker starts at the SDK's `EPriorityForeground` process
priority and keeps that priority across focus changes.

**About → Debug logs** controls both Cinema log files and defaults to off.
Cinema appends diagnostic output when enabled and preserves existing logs
when turned off. The Always on top and logging settings are saved on exit.

Starting with 0.3.22, each worker trace in `C:\CinemaWorker.txt` starts with
`clip_path`. Backslashes are doubled and non-ASCII characters are escaped as
`\uXXXX` UTF-16 code units. After playback, the worker records the AVI size,
codec, source dimensions, video bit depth, frame count declared in the AVI
header, and PCM sample rate and bit depth. Codec IDs are 1 for Cinepak, 2 for
MS Video 1, 3 for SMC, and 4 for PNT1. Divide `clip_video_rate` by
`clip_video_scale` for the nominal frame rate. The same trace includes video
and audio read times in ticks, call counts, and the presentation summary.
