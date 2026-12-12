# Screen recording

**Status:** waiting (2026-11-24, on a Mac): M1–M5 are done on Windows (M4, the key, on its branch); the macOS halves of M2 and M3 wait for a Mac to build and try them.

## Goal

A video of what the engine draws, the way `/screenshot` gives a picture of it:
the whole window or the game's picture, in real time, into a file that plays
anywhere (H.264 in an MP4), started and stopped by a command, so an agent, a
script and the user (Cmd+K) reach it alike, in the editor and in a player.

`capture_frames` (path-tracing.md M4) stays: it steps the game by exactly 1/60 s
a frame into PNGs, so a capture repeats and two can be compared pixel by pixel.
A recording holds nothing and repeats nothing; it is for showing.

## Decisions

- **D1** (the user, 2026-11-24): a recording is real time. The game runs at its
  own pace; a frame the encoder cannot keep up with is dropped and counted,
  never waited for. `capture_frames` is kept beside it for the deterministic
  case.
- **D2** (2026-11-24): the system's own encoder, so the engine carries no codec
  and no new third-party notice: Media Foundation's sink writer on Windows
  (the GPU's H.264 encoder where the driver offers one, Microsoft's software
  one otherwise), AVAssetWriter on macOS. `VideoEncoder` is the seam, one file
  a platform.
- **D3** (the user, 2026-11-24): Windows first; on other platforms
  `VideoEncoderNone.cpp` says so and `start_recording` is unavailable with why.
- **D4** (2026-11-24): `view` follows `/screenshot`'s: `"window"` is the whole
  frame (a tab's own frame in a tabbed window, under the strip, as its
  screenshot is), before the overlay unless `overlay` is true; `"game"` and
  `"scene"` are the game's resolved picture, taken only while that view is on
  show, a gap in the video while it is not.
- **D6** (2026-11-24): the sound recorded is the mix as the game sets it,
  caught before the editor's mute, so a recording made in the editor (which
  opens muted) has its game's sound; `audio: false` leaves it out. It is
  caught on the audio thread into a lock-free ring and placed in time by the
  mix's own frames from the video's first, never by the wall clock.
- **D7** (the user, 2026-11-24): while a recording runs, a red frame is
  drawn round what is recorded, with "REC m:ss" in its bottom-right corner,
  steady (no blinking), in the theme's red; in no video, a window recording
  with `overlay: true` included, and in `/screenshot?overlay=1`, which is the
  window as the user sees it.
- **D8** (the user, 2026-11-24): no recording button in the top bar; a key
  is enough.
- **D5** (2026-11-24): the video's size is fixed at its first frame (the
  source's, even, at most `maxWidth` and 4096 x 2304); a source that changes
  size later is letterboxed into it.

## Milestones

- **M1** (done, 2026-11-24): `ScreenRecorder`
  (`src/Runtime/Contexts/Services/ScreenRecorder.{h,cpp}`), a runtime service
  registered in `AppContext` before the agent server, with `start_recording`,
  `stop_recording` and `get_state`'s `recording`; frames taken in
  `AgentServer::ServePendingScreenshot` (window) and after `GameHost`'s present
  (game, scene), blitted into a framebuffer of the video's size, read into
  pixel-pack buffers behind fences and handed to an encoder thread;
  `Infrastructure/VideoEncoder.h`, `VideoEncoderWin32.cpp` (Media Foundation,
  linked `mfplat mfreadwrite mfuuid`) and `VideoEncoderNone.cpp`. Verified in
  this worktree's editor (build 1220), every video read back by Blender's
  ffmpeg: the window on Home, 3.7 s, 214 frames, 0 dropped, 1280 x 716; the
  Game view at 30 fps with a cube turned by `set_transform` during it, the cube
  turned between the first and the last frame; `view: "game"` while the Scene
  view shows fails after 5 s, and a recording of the Scene view skips the
  second the Game view was shown; `overlay: true` shows the glow and the
  agent's pointer; the shell's window resized to 1000 x 896 mid-recording is
  letterboxed into the 1280 x 716 video; refusals (a relative path, not .mp4,
  framesPerSecond 500, stop with nothing recording) answered.
- **M2** (written, not built, 2026-11-24): the macOS half,
  `VideoEncoderMacOS.mm` on AVAssetWriter (VideoToolbox's H.264): BGRA frames
  through a pixel-buffer adaptor's pool, copied row by row, presented at
  their microseconds, a real-time input waited on for at most 2 s a frame,
  the session ended at the last frame's end; compiled under ARC, linked
  `AVFoundation` and `CoreMedia`, taken in by the `.mm` glob, and
  `VideoEncoderNone.cpp` left to a platform with neither half. Written on
  Windows, where the Windows build still passes. To verify on a Mac:
  `export-debug.sh`, then in its editor the same checks as M1 (the window,
  the Game view with an object turned, the Scene view's gap, the overlay, a
  resize letterboxed; a Retina window recorded at its pixels), each video
  opened in QuickTime and its frame count and size read back.
- **M3** (done on Windows, written for macOS, 2026-11-24): the game's sound.
  `Infrastructure/Audio/AudioCapture.{h,cpp}`: a single-producer,
  single-consumer ring of 256 blocks of up to 1024 stereo float frames, filled
  by AudioService's `MeasureOutput` on the audio thread before `ApplyMute`,
  each block tagged with its session and its first frame's place; a block
  with no room is dropped and counted, the frames after it keeping their
  place. `AudioService.h` is untouched, so no module ABI changes.
  `ScreenRecorder` begins a session with the video's first frame (when the
  device runs and `audio` is not false), its encoder thread drains the ring
  every 20 ms and once more before it finishes, and `get_state`'s
  `recording` and `stop_recording` say `audio`, `audioSeconds`,
  `audioFramesDropped` and `audioUnavailable`. `VideoEncoder` takes a rate and
  channels and `WriteAudio`: on Windows an AAC stream at 192 kbit/s from
  16-bit PCM, the video written alone when no AAC encoder opens (an N
  edition), and on macOS an AAC `AVAssetWriterInput` fed float sample
  buffers. Verified on Windows (build 1220): a project whose `Game.cpp` loops
  a one-second clip beeping for its first tenth at 880 Hz, recorded for 5.8 s
  in the Game view with the editor muted: the MP4 decoded by Blender's `aud`
  is 44.1 kHz stereo, 5.85 s against the video's 5.84, peak 0.502 against
  the clip's 0.5, beeps at 0.08, 1.08 … 5.08 s, every interval 1.000 s, no
  frame dropped; `audio: false` writes no sound stream.
- **M4** (done, 2026-11-24): a key, no button (the user's word, D8):
  `toggle_recording`, the ScreenRecorder's, starts a window recording with
  start_recording's defaults or stops the one that runs, and
  `EditorUIProjectScene::BindKeys` binds it to Cmd+Shift+R (Ctrl+Shift+R on
  Windows; Shift so bare R stays the scale gizmo's). Verified in this
  worktree's editor: the chord sent through `/input` twice started a
  recording and then finished it (2.6 s, 153 frames, none dropped), the log
  naming both `[Command] toggle_recording (key Ctrl+Shift+R)`.
- **M5** (done on Windows, 2026-11-24): the indicator. `WindowPainter::StrokeRect`
  (a line along the inside of a rounded rectangle's edge, its inner corner
  rounded by what is left of the radius; mode 5 of its program).
  `ScreenRecorder::DrawIndicator`, drawn by
  `AgentServer::ServePendingScreenshot(true)` after the overlay recording's
  frame and before the overlay screenshot, so in the editor and a player
  alike: a 2-point frame 2 points inside the window's edge for a window
  recording (its corners the window's less that), or on the game's panel
  (`GameHost::LastViewport`) while the recorded view was presented this frame
  or the last, its corners the panel's as the editor drew them
  (`NoteGamePanelCornerRadius`, from `DrawGamePanel`) or the window's where
  the game fills it; a dark pill with a red dot and "REC m:ss" in the world's
  font 10 points in from its bottom-right corner; hidden while the file is
  finishing. The editor hands it `Theme::StatusDown` (`UseIndicatorColor`).
  Verified in this worktree's editor (build 1220): recording the window with
  `overlay: true`, the edge at (2, 360) is rgb(158, 70, 63) in
  `/screenshot?overlay=1` and rgb(34, 32, 31) in the plain screenshot, and the
  video's frame there is rgb(26, 24, 23), no red; recording the Game view, the
  frame follows the panel's rounded corners (rgb(158, 70, 63) at its top
  edge) with "REC 0:02" in its corner, and with the Scene view shown it is
  gone (the edge the agent's teal glow, rgb(45, 78, 85)).

## Acceptance

`start_recording`, play, `stop_recording` gives an MP4 that plays in the
system's player, of the window or the game's picture at the size it states,
with the frames it says it wrote, on Windows and on macOS.

## Log

- 2026-11-24: asked for by the user beside the screenshots; M1 built and
  verified on Windows, merged into master (5c0009be).
- 2026-11-24: M2 written on Windows at the user's word; it waits for a Mac
  to build and try it. Merged into master at the user's word (203f54fd),
  unbuilt on a Mac.
- 2026-11-24: M3 at the user's word; verified on Windows, the macOS half
  written beside M2's and as unbuilt. Merged into master (96bd44db).
- 2026-11-24: M5, the red frame, at the user's word (D7); verified on
  Windows.
