# Editor tabs: one window owned by a shell (a study of Chrome's design)

**Status:** active (2026-12-13): a tab on Home is no process but the shell's own Home (D10, M9), verified on Windows on branch `claude/fast-new-tab` and waiting for the user's word to merge. Next: the Mac (S3, M8); open on Windows are the pace (M3's begin-frame) and a machine without the extension (Q4).

## Goal

Answer the user's question of 2026-11-23: would moving the editor's tabs to
Chrome's design remove the white flash a switch shows, and should they move.
Today ([editor-tabs.md](editor-tabs.md), M0 to M6) a tab is a whole editor
process with a window of its own, one of a group shown, and a switch shows
one window and hides the other. In Chrome's design one process owns the one
window, and every tab's process draws into it.

This plan is the study: what the flash is, how Chrome does it, three ways
this engine could go, each weighed for Windows and for the Mac, what a spike
measured, a recommendation, and the milestones of a shell should the user
choose one. Nothing here is built but the spike.

Not a goal: changing D1 to D3 of editor-tabs.md. A tab stays a process, the
user sees one window, and the tab behind works in full.

## What the flash is

Measured by S1 (below) in a miniature of the handover: two processes, a GL
window each at the same place, the screen read once a composed frame.

- A window with the system's frame (the editor's: `WS_OVERLAPPEDWINDOW`, its
  client area brought up over the caption by `WM_NCCALCSIZE`, BendGUI's
  `UseOwnTitleBar`) that has been shown and has not swapped a frame SINCE is
  drawn white by the compositor, over the old window as well. A frame swapped
  while it was hidden does not count: the system keeps nothing of it.
- It lasts until the first swap after the show lands. With that swap 60 ms
  after the show, 40 of 40 switches were white for about three frames; 14 ms
  after, 5 of 40 for one frame; 3 ms after, 0 of 40. The editor's own
  first frame comes 16.6 to 18.0 ms after its show (editor-tabs.md M0), which
  is on the edge: the user's 12 of 16.
- A bare window (`WS_POPUP`) in the same state is not drawn at all, so the
  white is the framed window's own backdrop, and neither DWM's animations
  (turned off in `11eda300`, no change) nor taking the focus makes it.

So the flash is not what separate windows cost. It is the one frame between
"shown" and "drawn", and anything that keeps a window out of sight until it
has drawn removes it: the cloak does (0 of 40, and 0 of 40 with the first
frame 60 ms late), and so does never showing a new window at all.

## How Chrome does it

What was read, with where. "Could not confirm" is at the end.

- **The browser process owns the window and the UI.** Renderers are other
  processes; the browser's `RenderWidgetHost` stands for each one's picture
  and input.
  [multi-process architecture](https://www.chromium.org/developers/design-documents/multi-process-architecture/)
- **A renderer owns no window and presents nothing.** It sends compositor
  frames: render passes of quads that name GPU resources (a mailbox and a
  sync token over a shared image), which one Viz process aggregates with the
  browser's own UI and draws.
  [how cc works](https://chromium.googlesource.com/chromium/src/+/main/docs/how_cc_works.md),
  [RenderingNG architecture](https://developer.chrome.com/docs/chromium/renderingng-architecture),
  [transferable_resource.h](https://chromium.googlesource.com/chromium/src/+/main/components/viz/common/resources/transferable_resource.h)
- **On Windows the GPU process's output reaches the browser's window through
  a child window across processes.** The GPU process makes a child HWND
  (`WS_CHILDWINDOW | WS_DISABLED | WS_VISIBLE`, with `WS_EX_LAYERED |
  WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP`: it takes no input and has
  no bitmap of its own), the browser parents it under its own window
  (`SetParent`), and DirectComposition draws into it. It is one trusted
  process's window, not one a tab.
  [child_window_win.cc](https://chromium.googlesource.com/chromium/src/+/main/ui/gl/child_window_win.cc),
  [rendering_window_manager.cc](https://chromium.googlesource.com/chromium/src/+/main/ui/gfx/win/rendering_window_manager.cc),
  [dc_layer_tree.cc](https://chromium.googlesource.com/chromium/src/+/main/ui/gl/dc_layer_tree.cc),
  [the change that brought it](https://codereview.chromium.org/1538803004)
- **On macOS the GPU process hands the browser either a CoreAnimation
  context id, shown in a `CALayerHost`, or an IOSurface by mach port, set as
  a layer's contents.** The first is the usual one and is not public API:
  Chromium declares `CAContext` and `CALayerHost` itself.
  [ca_layer_params.h](https://chromium.googlesource.com/chromium/src/+/main/ui/gfx/ca_layer_params.h),
  [display_ca_layer_tree.mm](https://chromium.googlesource.com/chromium/src/+/main/ui/accelerated_widget_mac/display_ca_layer_tree.mm),
  [remote_layer_api.h](https://chromium.googlesource.com/chromium/src/+/main/ui/base/cocoa/remote_layer_api.h)
- **Input arrives in the browser process and is forwarded.** So is the IME
  (the browser holds the TSF connection and is told the composition range
  and caret bounds), the cursor's shape is asked for by the renderer and set
  by the browser, and dialogs are the browser's (the file chooser, and on
  Windows a utility process for the system's dialog). A renderer slow to
  acknowledge input is reported as unresponsive while the browser's UI goes
  on.
  [displaying a web page](https://www.chromium.org/developers/design-documents/displaying-a-web-page-in-chrome/),
  [tsf_text_store.h](https://chromium.googlesource.com/chromium/src/+/main/ui/base/ime/win/tsf_text_store.h),
  [text_input_manager.h](https://chromium.googlesource.com/chromium/src/+/main/content/browser/renderer_host/text_input_manager.h),
  [web_contents_delegate.h](https://chromium.googlesource.com/chromium/src/+/main/content/public/browser/web_contents_delegate.h),
  [render_widget_host_impl.h](https://chromium.googlesource.com/chromium/src/+/main/content/browser/renderer_host/render_widget_host_impl.h)
- **A window that draws its own caption answers the hit test from regions
  the renderer reported** (Electron's `app-region: drag`).
  [custom window interactions](https://www.electronjs.org/docs/latest/tutorial/custom-window-interactions)

Others, for the same problem:

- **Firefox** does what Chrome does on Windows: a disabled, input-refusing
  compositor child window made in another process and parented by the
  parent process.
  [WinCompositorWindowThread.cpp](https://searchfox.org/mozilla-central/source/widget/windows/WinCompositorWindowThread.cpp)
  It also met this plan's flash, at a window's first show, and since
  Firefox 129 cloaks the window until it has drawn.
  [bug 1824053](https://bugzilla.mozilla.org/show_bug.cgi?id=1824053)
- **Godot** runs the game as its own process and embeds its window in the
  editor. On Windows (4.4) the game's window is owned by the editor's and
  placed over it, with the two input queues detached on purpose, since
  otherwise the game waits on the editor's queue; on the Mac (4.5) it is a
  remote layer by the same private `CAContext` API, with every input, the
  cursor and the IME forwarded by the editor, and V-Sync lost in the GL
  renderer.
  [PR 99010](https://github.com/godotengine/godot/pull/99010),
  [PR 105884](https://github.com/godotengine/godot/pull/105884)
- **Spout** (Windows) and **Syphon** (Mac) are the two long-lived libraries
  that pass an OpenGL picture between processes: Direct3D 11 shared textures
  through `WGL_NV_DX_interop`, and IOSurface. Spout tests the extension at
  start because on some machines (Intel, two-GPU laptops) it loads and then
  fails, and falls back to a copy through the CPU.
  [SpoutGL.cpp](https://raw.githubusercontent.com/leadedge/Spout2/master/SPOUTSDK/SpoutGL/SpoutGL.cpp),
  [WGL_NV_DX_interop2](https://registry.khronos.org/OpenGL/extensions/NV/WGL_NV_DX_interop2.txt)
- **A window whose parent or owner is another process's** is legal on
  Windows and hard to live with: the two threads' input queues are attached,
  focus and activation between them become synchronous, and one that stops
  pumping stalls the other.
  [Raymond Chen, 2013-04-12](https://devblogs.microsoft.com/oldnewthing/20130412-00/?p=4683),
  [2013-06-07](https://devblogs.microsoft.com/oldnewthing/20130607-00/?p=4143),
  [2013-06-19](https://devblogs.microsoft.com/oldnewthing/20130619-00/?p=4043)
- **The cloak** (`DWMWA_CLOAK`): a cloaked window is still composed by DWM,
  keeps `WS_VISIBLE` and still paints; the shell uses it for the windows of
  other virtual desktops.
  [DWMWINDOWATTRIBUTE](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute),
  [Raymond Chen, 2020-03-02](https://devblogs.microsoft.com/oldnewthing/20200302-00/?p=103507)

Could not confirm: that macOS has no public way to put one process's window
inside another's (Apple's documents are silent; a Chromium developer and a
vendor say so); what Apple says of `CGLTexImageIOSurface2D`'s texture target
(its page is gone; Mozilla's code uses the rectangle target); whether a
cloaked window is left out of Alt+Tab and the taskbar; AMD's and Intel's own
word on `WGL_NV_DX_interop`.

## What the engine already has

Read from the code at `11eda300`; symbols, since line numbers move.

- **The window is behind one interface.** Everything above `IGLBridge`
  (`Infrastructure/Bridges/IGLBridge.h`) asks it for the window's size, the
  content scale, the pointer, the buttons, the focus, the clipboard, the
  swap and the pixels, and is handed keys, characters and the wheel by
  callbacks. `EditorUI::Render` resolves one pointer a frame from it or from
  the agent server (`remoteMouseX`), and BendGUI is fed, never polls
  (`BendGUI::BeginFrame(..., mouseX, mouseY, leftMouseDown)`, `ProcessKey`,
  `ProcessChar`, `ProcessScroll`).
- **GLFW is touched in few places**: `GLBridge.cpp`, BendGUI's cursor shape,
  clipboard, content scale and size limits (`BendGUI.cpp`, 19 calls), its
  own title bar and window buttons (`BendGUINative.cpp`, `BendGUIMacOS.mm`),
  `TabWindow.cpp`, and three strays (`CommandRegistry.cpp`'s
  `set_window_size`, `RayTracingService.cpp`'s monitor, `NativeWindowMacOS.mm`).
- **Events from outside already drive an editor.** `/input` is queued and
  applied in order at the start of a frame (`AgentServer::ProcessEvents`),
  and `X-Ghost-As-User` takes the user's own path (`userInputHandler`). They
  are GLFW's events: key and action, codepoint, wheel, pointer in points.
- **The frame can be drawn somewhere else.** The runtime's passes keep and
  put back the framebuffer they found (`GameRenderTarget.cpp`,
  `PathTracer.cpp`, `CloudVolume.cpp`'s march); three lines in
  `CloudVolume.cpp` bind 0 outright; BendGUI and the editor bind none. The
  window's own framebuffer has no multisampling and is not sRGB.
- **The Mac's half already speaks IOSurface**: the path tracer hands Metal's
  picture to GL through one (`PathTracerMetal.mm`, `FrameInterpolationMetal.mm`).
- **A hidden editor draws, steps, reads back and is paced by its swap**
  (editor-tabs.md M0), and sleeps when idle (D8, `TabService::IsIdleHidden`).
- **One native dialog**: the folder picker (`LocalDataService::BeginChoosingFolder`,
  `IFileOpenDialog::Show(owner)` on a thread, `NSOpenPanel`). No drop
  callback, no IME code beyond GLFW's characters.
- **A gap in M5 as built**: `TabService::WatchGroup` replaces a front tab
  only when it has ended or is unseen. A front tab that HANGS keeps the
  window, and the strip that would say "not responding" is drawn by the tabs
  behind it, which nobody sees.

## The options

Each must stand on Windows and on the Mac, since M7 is the Mac.

### (a) A shell owns the window; tabs draw into a shared GPU surface

The first process of a group is the shell. It owns the window, draws the tab
strip and the window's buttons with BendGUI, and under them the front tab's
picture, a texture. It opens no project, loads no module and runs no AI:
nothing an agent wrote runs in the process the window lives in. Every tab is
the editor as today with its window never shown: it draws its whole frame
into a framebuffer whose colour is a surface the shell can read, and is
handed the user's input by the shell. A switch is the shell drawing another
tab's texture; no window is shown or hidden, ever.

- The surface. Windows: Direct3D 11 textures made shared, drawn into by the
  tab's OpenGL and read by the shell's through `WGL_NV_DX_interop2`, a chain
  of three so the one being read is never the one being drawn (ANGLE with
  DXGI handles would mean moving the whole engine off desktop GL: set
  aside). Mac: an IOSurface a frame buffer, bound to a GL rectangle texture
  on both sides (`CGLTexImageIOSurface2D`), passed by mach port; all public.
- The input. The shell's GLFW callbacks write the pointer's place and
  buttons, and a queue of keys, characters and wheel, into memory the front
  tab shares; the tab's `IGLBridge` answers from it. The shell keeps the
  strip's own keys (Ctrl+T, Ctrl+W, Ctrl+Tab) for itself.

**Cost in code** (an estimate; M0 to M6 were 5,673 lines):

- `TabBridge`, an `IGLBridge` over `GLBridge` for a tab: the shell's size
  and scale, the forwarded pointer, keys and focus, the swap as publish,
  pixels read from the frame's own framebuffer. No virtual is added, so the
  module ABI stands. About 600 lines.
- `SharedSurface`, a platform half each: about 350 (Windows: D3D11 device,
  textures, interop objects) and 300 (Mac).
- `TabLink`, the shared memory between a tab and the shell (the frame's
  header, the input, a wake), a platform half each: about 500.
- The shell's mode: the strip and its keys moved out of every tab into one
  place, the composite, the questions and notices, starting and watching
  tabs. About 800, much of it `EditorUI::DrawTabStrip` and `TabService`
  moved, and about 600 of `TabService.cpp` and all of `TabWindow.cpp`'s
  handover deleted.
- What a tab asked of its window, now asked of the shell: cursor shape and
  size limits (a host hook in BendGUI, the project-gui submodule, about 60),
  pointer capture, the folder picker, title, minimise, maximise, close.
  About 400.
- Tests and docs. About 500.
- In all about 3,500 lines on Windows and 600 more for the Mac's halves.

**Risks**

- Input latency: an event waits for the tab's next frame, as it does today,
  and that frame then waits for the shell's. S1: from a frame drawn to the
  compositor having it, 14.6 ms for a window of its own; through the shell
  17.7 ms (p95 34.4: a frame more whenever the two processes fall out of
  step, about one frame in sixteen); 1.1 ms (p95 17.6) when the shell waits up to
  6 ms for the tab's frame. So at worst a frame more, and none when the
  shell paces the tab (Chrome's begin-frame), which is M3's to build. The
  pointer itself is the system's and does not lag.
- IME: no worse than today, since the editor takes only GLFW's finished
  characters, and those the shell forwards. A composition window placed at
  the caret would be new work in either design, and here the shell's.
- The cursor: its shape (arrow, hand, I-beam) lags a frame behind the
  pointer, and stays what it was under a hung tab until the shell puts the
  arrow back. Capture for mouse look is the shell's to hold and must be let
  go by the shell itself when a tab stops answering.
- File dialogs: run by the shell at a tab's request. Owned by the shell's
  window from the tab's process they would attach the two processes' input
  queues, and a tab that died with one open could leave the window disabled.
- Drag and drop: none today; a later drop callback is the shell's.
- Focus: the shell's window has the keyboard, and a tab is told whether it
  is in front. Nothing crosses processes. The taskbar, Alt+Tab, snapping
  and virtual desktops see one window that never changes.
- Crashes: a tab that dies leaves its last picture in the shell (S1: no
  flash, the shell at 60 frames a second). The shell dying takes the window;
  the tabs, started free (D9), close in order when they find it gone. That
  is one process whose death ends the session where today any tab can take
  the window (0.33 s, M5); it runs no project's code.
- Hangs: the strip stays alive (S1: 150 frames in 2.5 s under a tab hung
  for 2 s), which the peers cannot do (the gap above).
- The agent server: each tab keeps its own, on its own port. `/screenshot`
  reads the tab's framebuffer, which no longer holds the strip, so a tab's
  points start at its own top again (Play back at y 20; SCENES.md and
  CLAUDE.md). `/input` is unchanged. Window commands (`set_window_size`,
  `get_state`'s `window`) are relayed to the shell. A picture of the whole
  window with its strip is the shell's to give.
- GL contexts: a tab still needs a window for its context on Windows (its
  hidden one, as now) and its swap for pace. The frame is drawn into a
  framebuffer of its own. Machines where the extension is missing or fails
  (Spout: some Intel, two-GPU laptops; this machine's second adapter was not
  tried) need a fallback, a copy through the CPU of about 15 MB a frame at
  2560 by 1440, or the peers.
- Resize: the tab's picture is a frame or two behind the window's edge while
  it is dragged (S1: 50 ms to the first frame of a new size when the
  textures are made anew; less if they are made at the display's size once).
- Every run of S1 had one frame of the shell's of 83 to 117 ms. It fits the
  first time the shell opens another tab's textures (a later open, the
  resize's, cost none), and is not pinned down.

**M0 to M6**: M1 (one data folder) stays whole. M2's records, the D6
open-project record, `Process::StartFree`, the second launch's hand-off and
the channel's `/close`, `/changed` and `/new-tab` stay; `/show` and `/hide`
go. M3's handover goes (placement, foreground, the transitions, the three
second takeover); its hidden loop and idle wait stay, since every tab is now
hidden. M4's strip is drawn once, by the shell, and a tab's top bar returns
to where it stood. M5's watching moves into the shell. M6's `list_targets`
and `attach` stand as they are; "in front" comes from the shell's record.
M0's findings are what a tab's loop still rests on.

**Proved by**: S1 below, then on the real editor
`editor-tabs-flash-measure.py` (0 white frames in 100 switches and 10 new
tabs), `tabs-test.py`'s switch time, a tab's `/screenshot` under the shell
against the same project in an editor alone (`pixels-debug.py diff`, 0
pixels), `game.render`'s frame interval in the front tab with and without
the shell, a tab hung and killed while the shell's own frames are counted,
and a colour mark timed from drawn to on screen both ways.

### (b) A child window across processes

Each tab's window becomes a child (or, Godot's way, an owned popup) of one
host window, on Windows by `SetParent`. The tab still draws and swaps in its
own window, so nothing is copied and its input is its own.

- **Cost in code**: the least on Windows, about 400 lines over what is
  built, plus a host for the strip. But see the hang below: made safe, it is
  Chrome's own shape (a disabled child that takes no input), and then input
  is forwarded as in (a) and only the shared surface is saved.
- **Risks**: the attached input queues tie the host to every tab: a tab
  that hangs stalls the host's input and its focus changes, which is the
  thing a tab a process was for. Godot detaches the queues and lists what
  that leaves: clicks lost just after focus changes, popups that come up
  under the embedded window, system shortcuts that move it. Focus is a
  matter between two processes on every click. IME, cursor, dialogs and drag
  and drop are the tab's own and untouched, which is its one clear gain. A
  hung child's part of the window is not repainted when the host resizes.
  The agent server and the GL context are as today.
- **The Mac**: nothing public. Chrome and Godot do it with `CAContext` and
  `CALayerHost`, which Apple does not publish, and both forward every input
  besides. Godot lost V-Sync in its GL renderer that way.
- **M0 to M6**: M3's handover becomes "raise this child", M5 gains the hang
  above as a new failure.
- **Proved by**: S1: 0 of 40 switches flashed with every child shown and the
  front one raised, 59 ms from the request to the screen. The hang was not
  measured, since it needs the user's real input; it is Microsoft's own
  account.

Set aside: it does not stand on the Mac without private API, and on Windows
it trades the flash for a tab that can freeze the window's input.

### (c) Separate windows, the swap made invisible

What is built, plus the cloak: the target shows itself cloaked, swaps a
frame, and only then lifts the cloak; then the old one hides.

- **Cost in code**: about 100 lines in `TabWindow` and `TabService`, in
  hand in the session that built the tabs.
- **Risks**: input, IME, cursor, dialogs, the agent server and GL are all as
  an editor alone has them, since each tab is one. What stays: every switch
  puts another window behind the taskbar button and in Alt+Tab (the user saw
  nothing wrong there on 2026-11-23); a front tab that hangs freezes the
  window and its strip (the gap above, mendable here: a front whose
  heartbeat is stale is covered by the next tab with "not responding"); a
  folder picker left open in a tab that goes behind was not tried; and
  whether a cloaked window keeps its place in Alt+Tab is not confirmed.
- **The Mac**: there is no cloak, and it may not need one, which only the
  Mac can say. What it does need is listed in M7: one Dock icon and one menu
  bar for several processes, activation handed from one to the next, and
  the system's full screen, where the window is the Space. None is settled.
- **M0 to M6**: unchanged.
- **Proved by**: S1: 0 of 40, and 0 of 40 with the first frame 60 ms late
  (40 of 40 without the cloak); one frame under the cloak was enough. Then
  `editor-tabs-flash-measure.py` on the real editor.

## S1: the spike

[editor-tabs-shell-spike.cpp](editor-tabs-shell-spike.cpp), 2026-11-24,
Windows 11, an RTX 5080 (driver 32.0.16.2124), one 2560 by 1440 display at
59 Hz and 100 %. Nothing of the engine's: Win32, WGL (a 3.3 core context,
as the engine's) and Direct3D 11. A controller starts two or three worker
processes, each drawing its own colour with 3 ms of work a frame, switches
between them every 350 ms, and a thread reads a 16 by 16 patch at the middle
of the rectangle with `BitBlt`, which gives one sample a composed frame (60
a second). A sample that is no tab's colour is a flash. Windows are topmost
and take no focus, 1280 by 751, framed with their own caption unless said.

| Way | Switches with a flash | Request to screen, median / p95 |
| --- | --- | --- |
| peer: a frame hidden, show, swap, the other hides; first swap 3 ms after the show | 0 of 40 | 61 / 66 ms |
| peer, first swap 14 ms after the show | 5 of 40, white | 78 / 99 ms |
| peer, first swap 60 ms after the show | 40 of 40, white, about 3 frames each | 126 / 132 ms |
| peer, bare `WS_POPUP` windows, the old one hidden first | 12 of 12, what is behind | |
| reveal: cloak, show, 1 swap, cloak off | 0 of 40 | 60 / 66 ms |
| reveal, first swap 60 ms after the show | 0 of 40 | 124 / 132 ms |
| cloak: every window shown, all but one cloaked | 0 of 40 | 60 / 67 ms |
| child: `WS_CHILD` of the controller's window, the front raised | 0 of 40 | 59 / 64 ms |
| shell: three tabs' shared textures drawn by one window | 0 of 40 | 17 / 18 ms |

The shell, further:

- `WGL_NV_DX_interop2` worked in both directions between processes: a tab's
  GL drawing into `D3D11_RESOURCE_MISC_SHARED` textures, the shell opening
  them by their handles (`OpenSharedResource`) and reading them with GL.
  Tabs at 59.6 to 60.0 frames a second paced by the swap of a window never
  shown; paced by `DwmFlush` instead, 30.0.
- The shell's frame: 16.69 ms median, 17.33 ms p99; its composite 0.23 ms of
  CPU. Of 855 frames, 54 showed the frame before again and as many skipped
  one: the two processes are not paced by one clock.
- From a frame drawn to the compositor having it (the front tab changes
  colour 40 times): a window of its own 14.2 to 15.1 ms; through the shell
  17.7 ms median, 34.4 p95; with the shell waiting up to 6 ms for the tab's
  frame 1.1 ms median, 17.6 p95.
- A tab hung for 2 s: the shell drew 150 frames in 2.5 s, the longest
  17.9 ms, no flash. A tab killed: 60 frames in the next second, the longest
  19.9 ms, no flash, and on to the next tab.
- A tab's textures made anew at three quarters the size: 50 ms from the
  request to the first frame of the new size, no long frame in the shell.

Not covered: the editor's real frame; another GPU (Intel, AMD, this
machine's second adapter); a scale other than 100 %, two displays, a
maximised window; real input; keyed mutexes or NT handles, which Microsoft
recommends over the handles used here; whether a picture can tear in the
chain of three (only a colour patch was read).

## Recommendation

1. **Take the cloak now, on Windows (c).** It removes the flash for about a
   hundred lines, and S1 says why it works. Moving to a shell is not needed
   for the flash.
2. **Mend the hung front tab in the peers** while there: it is the one thing
   the shell does that the user would meet in ordinary use.
3. **Do not move Windows to a shell for its own sake yet.** What a shell
   adds on Windows is real (a strip that outlives a hung tab, a switch in a
   frame rather than four, one window the system knows) and costs about
   3,500 lines, a frame of latency to be designed away, and a fallback for
   machines without the extension.
4. **Let the Mac decide, by two spikes there before M7 is built** (S2, S3).
   On the Mac the peers have the most against them (several processes behind
   one Dock icon and menu bar, activation handed over, full screen) and no
   cloak, and a shell has the least: everything it needs is public and half
   of it is in the engine already. If the Mac goes to a shell, Windows
   should follow, so there is one design, and S1 says the Windows half is
   sound on this machine.
5. **Never (b)**, and no private API on the Mac.

## Decisions

D1 is the user's; the rest are proposed (Claude, 2026-11-24).

- **D1. No cloak: the tabs move to a shell, Chrome's way** (the user,
  2026-11-24: "cloak istemiyorum. chrome gibi benzer mantıkta yapalım, eğer
  uygunsa"). S1 says it is fit for this machine, so the shell is built on
  Windows now and the handover of editor-tabs.md M3 goes. What was proposed
  before, and is set aside: the cloak now and a shell only if the Mac asks
  for one.
- **D2. The shell is (a).** The shell owns the window and
  draws the strip; a tab draws its whole frame into a shared GPU surface.
  No child window across processes, no private API.
- **D3. The shell runs nothing of a project's.** It is the editor's
  executable in a mode of its own: the window, BendGUI, the strip, the
  group's records. No game, no module, no builder, no AI.
- **D4. The seam is `IGLBridge`.** A tab is given a `TabBridge`; no virtual
  is added and no game module is rebuilt for it.
- **D5. Input crosses as GLFW's events over shared memory**, the level
  BendGUI and `AgentServer::ProcessEvents` already speak, never over HTTP.
- **D6. The surface is a chain of three**: Direct3D 11 shared textures by
  `WGL_NV_DX_interop2` on Windows, IOSurfaces on the Mac, composited by the
  shell's GL.
- **D7. Dialogs, the cursor and pointer capture are the shell's**, asked
  for by a tab.
- **D8. One design a platform at the end.** Where the extension is missing,
  the same shell with a copy through the CPU, not a second kind of tabs.
- **D9. The Mac is settled by spikes there** before either design is built
  for it.
- **D10. A tab on Home is no process: Home is the shell's** (the user,
  2026-12-13: "yedek sekme olayı olmasın, pek sevmedim. bunun yerine, home
  sayfasının görünümü ortak bir yapıyı kullansın, içinde işleme başlanırsa
  (mesela bir proje open edilirse, veya yeni proje yaratılırsa) o zaman
  sekme ayrı sürecini başlatsın"). A new tab cost half a second, nearly all
  of it a process's start (a GL context, 240 to 266 ms; the warm-up's
  contexts, 103 to 137 ms; Log, 2026-12-13); a spare process kept ready was
  tried and set aside by the user. So a tab on Home is an id below zero in
  window.json's order, drawn by the shell itself under the strip
  (`EditorUIHomeScene`, the one Home every such tab shares), and opening or
  making a project there starts that tab's process in its place, which
  opens it; the shell goes on drawing Home ("Opening <title>...") until that
  process has drawn. Two answers of the user's, the same day: going Home
  from a project ENDS the tab's process (saved as close_tab saves) and puts
  a tab on Home in its place; and the port a launch is given is the
  SHELL's, which answers Home's commands, its open_project and new_project
  answering with the tab's pid and port (`followAgentPort`, which the MCP
  tools and `dev.py open --project` follow).

## Questions for the user

- **Q1. Is the flash all that should go on Windows now?** Answered
  (2026-11-24): no cloak, the shell (D1).
- **Q2. May the Mac start with S3**, a day's work, before its halves are
  built? Proposed: yes. S2, the peers on the Mac, falls away with D1.
- **Q3. If the Mac goes to a shell, does Windows follow at once?** Moot:
  Windows goes first (D1).
- **Q4. Which machines must the editor's tabs run on?** S1 ran on one
  NVIDIA card. A shell on Windows needs `WGL_NV_DX_interop2` or the slower
  copy; an Intel or two-GPU laptop to try would settle D8.

## Milestones

- **S1. Windows spike** (done, above).
- **S2. Mac spike: the peers.** Two processes, a GLFW window each, one
  shown; the tabs' processes made accessory (no Dock icon), activation
  handed over (macOS 14's `yieldActivation(to:)`), show then hide. To
  answer: a flash (the same sampler over ScreenCaptureKit), the Dock, the
  menu bar, Mission Control, and the system's full screen.
- **S3. Mac spike: the shell.** The S1 program's shell mode with an
  IOSurface in place of the textures: a child process draws GL into it
  (`CGLTexImageIOSurface2D`), the parent draws it. To answer: how the
  surface crosses (a mach port from parent to child, or the global id
  Syphon still uses), frames a second in a process with no window, the same
  latency marks, a hang and a kill.

Then the shell, chosen on 2026-11-24 (D1):

  **M1 to M4 built (2026-11-24, Windows 11, RTX 5080, build 1218).** As
  built, where it differs from the list below:
  - The seam is a hook in `GLBridge`, not a second bridge: `IRemoteWindow`
    (`Infrastructure/Bridges/IRemoteWindow.h`) is what `GLBridge` asks, once
    `UseRemoteWindow` has given it one, for the window's size, scale,
    pointer, buttons and focus, for the keys that came, and where a finished
    frame goes; a question it answers false stays the bridge's own window's.
    `WindowService::UseRemoteWindow` passes it on. No virtual was added to
    `IGLBridge` and the module ABI stands at 141. `CloudVolume.cpp`'s three
    binds of framebuffer 0 now put back the binding they found.
  - Everything else is the editor's, in `Contexts/Editor/Tabs/`: `TabFrame`
    (the `IRemoteWindow` of a tab: the frame's own framebuffer, RGBA8 with
    depth and stencil, copied into the chain at the swap), `SharedSurface`
    (the chain of three, `Producer` and `Consumer`, Windows by
    `WGL_NV_DX_interop2`, tried with a real texture before it is believed;
    nothing on a Mac yet), `TabLink` (the memory the two map, named for the
    tab's process and its channel's token: the window as a tab is told it,
    a ring of 256 events, the frame's header), `ShellView` (the shell's
    slots, one a tab: link, textures, which one is shown). The runtime and a
    player carry none of it.
  - A tab draws into a framebuffer of its own and COPIES it into the shared
    texture at the swap (one blit), rather than drawing into the texture:
    the frame's target then never changes under the passes that keep it,
    and a tab behind, which hands nothing over, costs no copy. Its hidden
    window's swap is still made, for the pace (M0, S1).
  - The shell is the launched process (`TabService::PrepareWindow`): it sets
    its own `GHOST_AGENT_PORT` to 0 and hands the port the launch was given
    to its first tab, so whoever started the editor reaches an editor on
    that port. It is the editor's executable on a screen of its own
    (`EditorScene::Shell`, `EditorUIShellScene`), with every service bound
    and none of them given a project. Where the extension is missing it
    starts the editor alone (`GHOST_TABS=off`) in its place and ends.
  - `window.json` keeps `front` and `order` and is still changed by whoever
    changes it, a tab or the shell: a switch is `front` rewritten and the
    others told (`/changed`). The shell draws the tab named there once that
    tab has handed over a frame drawn since, at the window's size
    (`ShellView::Draw`), or after 0.5 s what it has. `shell.json` is the
    shell's record: its channel, and `shown`, the tab whose picture is
    drawn, which `select_tab` waits on. `/show` and `/hide` are gone, with
    `TabWindow`'s placement, show, hide and foreground; `/close-window` is
    new (a tab's `close_window` is the shell's to do and to ask about).
  - Input: the shell's resolved pointer (the user's, or an agent's that
    drives the shell) is the tab's while it is over the tab's picture, a
    press belonging to whichever it began on; buttons cross as events where
    the pointer was, one change to a button a frame of the tab's, so a press
    and release inside one frame are both seen; keys, characters and wheel
    cross as GLFW says them, but T, W, Tab and 1 to 9 with the chord key,
    which are the strip's. The cursor is held for the front tab's mouse
    look while that tab is shown and still drawing.
  - A tab's picture begins under the strip (`EditorUIProjectScene::UseUnderStrip`):
    its bar's card stands `Theme::PanelGap` from its own top and it draws no
    window buttons, so its `/screenshot` and its points start at its own top
    (Play at y 20 again, not 52).
  - Verified: the frame's detour alone (`GHOST_OFFSCREEN_FRAME=1`, an editor
    with `GHOST_TABS=off`): the window in the Scene and the Game view and
    each view alone, 0 pixels differ from the frame drawn straight to the
    window (`pixels-debug.py diff`). `editor-tabs-flash-measure.py`: 0 of 100
    switches and 0 of 10 new tabs with a bright frame, eleven tabs open. A
    suite by commands and by input on the shell (to become `tabs-test.py`,
    M7), all passing: 100 switches each shown, command to answer median
    69 ms, p95 103 ms; a tab behind stepped 120 frames to 2.0000001 s and
    gave a picture; a click on the strip, Ctrl+T, Ctrl+Tab, Ctrl+1; a click
    through the shell opened Home's settings in the tab and Escape closed
    it; the window resized to 1100 by 700 and the tab in front and one
    behind followed (1100 by 665); a second launch ended with 0 and its tab
    was in front; the front tab closed and its neighbour shown; the front
    tab killed, replaced in 0.32 to 0.80 s with the shell drawing
    throughout; the front tab suspended, the shell at 60.1 frames a second
    and the tab marked not responding within 7 s, ended by force;
    `close_window` ended the shell and every tab.
  - Found on the way: the shell seemed to hang some seconds after it
    started. It had ended on an uncaught `std::out_of_range`: `get_state`'s
    `editor.screen` looked the screen up in a table with no shell in it, and
    something asks every editor's state every few seconds. The Debug
    runtime's abort dialog is what looked like a hang.
  - Not done then: the cursor's shape, the folder picker asked of the
    shell, `tabs-test.py`, `ghost-mcp.py` and the docs, which followed the
    same day (below); and still open: the pace (M3's begin-frame), the
    fallback copy, a scale other than 100 %, two displays, a maximised
    window, the Mac.

  **M5 to M7 built (2026-11-24, the same machine and build).** As built:
  - The cursor: BendGUI says which one a frame asked for
    (`BendGUI::GetCursorShape`, and `SetCursorShapeElsewhere` for the shape
    shown where a frame would show the arrow; project-gui's branch
    `claude/vigorous-shannon-39919e`, commit `04e6e77`, pushed to its origin
    at the user's word and not yet merged into its master). A tab
    writes it into the link each frame and the shell shows it while the
    pointer is the tab's (`EditorUI::TellTabsTheWindow`).
  - The folder picker is the shell's (D7): `TabService::BeginChoosingFolder`
    and its three fellows are `LocalDataService`'s own but in a tab, where
    they ask the shell through the channel (`/choose-folder`,
    `/stop-choosing-folder`) and the shell sends the answer back
    (`/folder-chosen`). The shell shows it over its window, as an editor
    alone does, and drops it when the tab that asked has ended.
  - The cursor held for mouse look is given back by the shell when the tab
    in front has drawn nothing for a second (`ShellView::FrontWantsPointerCapture`).
    Not played with a game that asks for it yet.
  - Mouse buttons cross as events (type 3 in `TabLink`), one change to a
    button a frame of the tab's and the pointer put where it was when the
    button changed, so a press and its release inside one frame are both
    seen (`TabFrame::TakeEvent`).
  - A switch tells the tab it waits on first (`TellOthersChanged(first)`),
    the shell looks ten times a second whether the tab in front still runs
    (`SyncShell`), `window.json` is written without the flush to the disk,
    and a tab that idles behind the window reads `window.json` and
    `shell.json` once a wake and wakes every two seconds
    (`ApplicationContextController::Run`).
  - `tabs-test.py` is this design's (its checks are its header's);
    `ghost-mcp.py` marks a window's shell in `list_targets` and never takes
    it for the checkout's editor; `dev.py open` takes the window's first tab
    as the editor on its port and `running_tabs` leaves the shell out;
    CLAUDE.md, README, BUILD, SCENES and the `new-editor-window` skill say
    how a window is made (a tab's points begin under the strip).
  - Verified: `tabs-test.py --dialog`, every check passing: 100 switches
    each shown, from the command to its answer median 66 ms, p95 84 ms, most
    117 ms (three tabs); a tab behind stepped 120 frames to 2.0000001 s and
    gave a picture while the shell kept 60.9 frames a second; an idle tab
    behind 0.94 % of a core (0.8 to 3.1 % in other readings, 2.19 % once
    master was merged in, against the peers' 0.4 to 0.6 %: a wake costs
    15 ms of CPU and more now, not yet understood; the wait between wakes
    was doubled for it, and the test asks only that the tab sleeps, under
    5 %, and says the number); a click on
    the strip, Ctrl+T, Ctrl+Tab, Ctrl+1, Ctrl+W; the hand over a button of
    the tab's, a click through the shell and Escape held through it; the
    folder picker shown by the shell (one dialog of the shell's process,
    none of the tab's) and its cancel told to the tab; the window resized
    and both tabs following; a second launch; the front tab killed and
    replaced in 0.17 s, and selected again opening its project again; the
    front tab suspended, the shell at 60.1 frames a second and the tab
    marked and ended; `close_window` asking first and with force ending the
    shell and every tab with exit code 0. `shared-folder-test.py`: 0
    failures. `editor-tabs-flash-measure.py` again: 0 of 100 switches and 0
    of 10 new tabs (eleven tabs; the command's answer median 72 ms, p95
    108 ms). A game played in the tab in front: 59.95 frames a second, the
    shell 59.96, an editor alone 59.94.
  - Home in the strip (2026-11-24, the user, looking at master's editor:
    "home icon'u sekmeler bar'ında olabilir"; branch
    `claude/home-in-tab-strip`). The shell draws it first in the strip, 40
    points wide, before the tabs (`EditorUI::DrawTabStrip`): a click runs
    `send_tab_home` (`TabService::SendTabHome`), which is `go_home` in the
    tab in front, asked through the channel (`/go-home`), and it is drawn
    dimmed with no click while that tab is on Home. A tab's bar draws none
    and begins with the view toggle (`EditorUIProjectScene::DrawTopToolbar`,
    `IsUnderStrip`); an editor with a window of its own keeps Home in its
    bar, and with it the Home lit over a build's dim, which a tab does not
    need since no popup of a tab's covers the strip. Verified: the icon's
    pixels 204 with a project in front and 96 with Home in front
    (`pixels-debug.py sample`), and in `tabs-test.py` a click on it taking
    the tab in front Home, `send_tab_home` refused for a tab on Home and
    taking a tab behind Home.
  - Found by the test on the way: a tab asleep behind the window read the
    window's size only at the end of a frame, so the first frame after a
    sleep, and what `get_state` said then, were the size from before it.
    `IRemoteWindow::FollowWindow` is asked by `GLBridge` once the loop has
    taken its events or waited for one, and `TabFrame` reads the link and
    makes its frame anew there. `tabs-test.py` then passed whole, the tab
    behind at the resized window's size and an idle tab at 0.31 % of a core
    in that run.
  - Settings in the strip (2026-11-25, the user, looking at Home in master's
    editor: "home'daki ayarlar tuşunu da tabs bar'ına al"; branch
    `claude/settings-in-tab-strip`). The shell draws it last in the strip,
    40 points wide, left of the window's own buttons: a click runs
    `show_tab_settings` (`TabService::ShowTabSettings`), which is
    `show_home_settings` in the tab in front, asked through the channel
    (`/show-settings`) and answered with what that tab said. The popup is
    Home's, so the button is drawn dimmed with no click while the tab in
    front has a project open, the mirror of Home beside it. Home in a tab
    draws no Settings button (`EditorUIHomeScene::DrawScene`,
    `IsUnderStrip`); an editor with a window of its own keeps it. Verified:
    the icon's pixels CCCCCC with Home in front and 605F5F with a project in
    front; a click on it opening the popup in the tab in front; the command
    refused for a tab with a project open and for a pid no tab has, and
    opening it in a Home tab behind by pid; `tabs-test.py`, whose click
    through the shell is now on the popup's dim.
  - The strip's height from the theme (2026-11-25, the user: "sekme
    yüksekliği HeightButton olsun. üste uzaklığı windowPadding olsun, alta
    panelGap. bar'ın yüksekliği de bunların toplamı olsun"; branch
    `claude/tab-strip-height`). It was 34 points, a constant, its tabs 30
    tall from `WindowPadding` down to the strip's bottom. A tab is now
    `Theme::HeightButton` tall, `Theme::WindowPadding()` under the strip's
    top, `Theme::PanelGap` over its bottom, and the strip their sum
    (`EditorUIProjectScene::ShellTabStripHeight`, handed over each frame):
    33 points at the defaults, a tab's picture beginning 34 down. A tab's
    close is a square `PanelGap` inside it (20 points, as it was: at 16 its
    cross was cut to an ellipsis). Verified at 100 %: the outline's rows 5
    and 30, three rows of the strip under it, the tab's picture from row
    34; `HeightButton` set to 32 in one tab, the shell's strip and the
    other tab's size followed within seconds (the tab 6 points shorter),
    and back; `tabs-test.py`. Between a tab and its bar's card there are
    now two gaps, the strip's and the tab's own above its card, 6 points.
  - The strip's bottom edge is a stroke (2026-11-25, the user: "tabs bar'ın
    alt kenarı da stroke'lu olsun"; branch `claude/tab-strip-edge`):
    `EditorUI::DrawTabStripEdge`, the bottom side of an unfilled panel as
    large as the strip whose other sides stand outside the window, so it is
    a card's stroke, `Theme::StrokeRegular` in `Theme::Border`, in the
    strip's last row. Drawn after the window's own buttons, whose hover
    fill reaches the strip's bottom. With the edge there, the gap under a
    tab became `Theme::CardPadding()` at the user's word ("sekmenin alt
    gap'i CardPadding olsun"): a panel's gap and the stroke, as what a card
    holds stands from the card's edge. That is 3.5 points by default, so
    the shell ends the strip on a whole pixel (`EditorUI::Render`): at
    100 % a tab on rows 5 to 30, three rows of gap, the stroke on row 34,
    the tab's picture from row 35, its points and pixels equal (716 of a
    751 window).
  - Not tried: the user's own hand and eye on it; a game that takes the
    pointer; a maximised window, two displays, a scale other than 100 %;
    the Release editor; a tab's picture against an editor's alone pixel
    for pixel (their layouts differ by the strip; M1's check of the frame's
    detour stands for it); drawn to on screen in the real editor (S1's
    numbers stand, and the begin-frame is not built).

- **M1. A frame of the editor's own.** A tab draws into a framebuffer it
  owns and shows it by a blit (`GLBridge`, a Debug switch;
  `CloudVolume.cpp`'s three binds of 0 put right). One process still.
  Verified: `/screenshot` and both views equal to the frame drawn straight
  to the window, 0 pixels (`pixels-debug.py diff`), and `game.render`
  unchanged within noise. Useful by itself: it is editor-tabs.md D8's
  fallback for a machine whose hidden window cannot be read back.
- **M2. The shared surface and the link, Windows.** `SharedSurface` and
  `TabLink` (`Infrastructure/`), a real editor started as a tab publishing
  its frames, and S1's shell as the viewer. Verified: 60 frames a second in
  both, the picture equal to M1's, and the fallback copy on the same
  machine with the extension refused.
- **M3. `TabBridge` and the pace.** Size, scale, focus, pointer, keys,
  characters and wheel from the link; the shell's begin-frame so the two
  run on one clock. Verified: a tab driven wholly through the link does
  what the same input does to an editor alone (`tabs-test.py`'s strip and
  key checks, `/objects` after a played run), and drawn to on screen within
  3 ms of a window of its own.
- **M4. The shell.** The editor's shell mode (`main.cpp`,
  `ApplicationContextController`), the strip and its keys out of the tabs
  (`EditorUI::DrawTabStrip`, `ReadTabKeys`, `UseTabStrip`), the composite,
  new, select, close and move as the shell's with the tabs' commands
  relayed, the second launch. `TabWindow`'s handover removed. Verified:
  `tabs-test.py` adapted, 100 switches, and
  `editor-tabs-flash-measure.py` at 0.
- **M5. What a tab asked of its window.** Cursor shape and size limits (a
  host hook in BendGUI), pointer capture with the shell's own release, the
  folder picker, title, minimise, maximise, close, a change of display
  scale, resize with textures at the display's size. Verified by commands
  and by input on each.
- **M6. Crashes and hangs.** A dead tab's picture kept with a notice and a
  way back; a hung tab marked on a live strip and ended from it; the shell
  gone, every tab closing in order. Verified as M5 of editor-tabs.md was,
  with the shell's frames counted throughout.
- **M7. Agents and docs.** A tab's points back at its own top (SCENES.md,
  CLAUDE.md), window commands relayed, the shell as a target of its own for
  a picture of the whole window, `dev.py`, the `new-editor-window` skill.
- **M8. The Mac's halves**, after S3: IOSurface, shared memory, the shell
  as the application (Dock, menu bar, Sparkle), tabs as processes that
  never activate.
- **M9. Home in the shell (D10).** Done 2026-12-13 on Windows:
  `TabService` (`AddHomeTab`, `OpenFromHome`, `OpenFromHomeCommand`,
  `LeaveForHome`, the `/home-in-place` route, `GHOST_TAB_REPLACES`, a tab's
  `opened` mark), `ShellView::Advance` (a tab on Home shown at once, kept
  until the project's tab has drawn), `EditorUI` (the shell's screen Home
  while one is shown, its keys, characters and wheel its own), Home drawn
  from `EditorUIHomeScene::ContentTop`, `ProjectService::MakeProject`,
  `dev.py` and `ghost-mcp.py` (the shell is an editor of the window, "front"
  while Home is shown; `followAgentPort`). Verified by `tabs-test.py`, 49
  checks rewritten for it, and `shared-folder-test.py`, both passing
  (build 1295 of the worktree).
- **Later.** A tab pulled out into a window of its own, which is a second
  window of the shell's; the shell started again taking up the tabs it
  finds; the last session's tabs.

## Acceptance

For this study: the user has the answer to "would Chrome's design fix it"
with numbers, and has said which of Q1 to Q4 hold.

For a shell, if one is built: editor-tabs.md's acceptance, word for word,
on Windows and on the Mac, and besides it: no window shown or hidden by a
switch or a new tab, and none white (`editor-tabs-flash-measure.py`, 100
switches, 10 new tabs); a tab hung by a behaviour that never returns leaves
the strip answering within a frame and is ended from it; a tab's
`/screenshot` equal to an editor's alone; the front tab's frame interval
and its drawn to on screen time within 3 ms of an editor's alone.

## Log

- 2026-11-24: the user, having seen a white flash on every switch and new
  tab (12 of 16 by the first session's screen sampler), asked whether
  Chrome's design would fix it and wanted it studied apart, while that
  session went on with the cloak. This plan was written in the worktree
  `vigorous-shannon-39919e` (branch `claude/vigorous-shannon-39919e`, set
  on `11eda300`, the tabs branch's tip). Chrome's design was read from its
  sources, with Firefox's, Godot's, Spout's and Microsoft's on the cloak
  and on windows across processes (links above). The code was read for the
  seam (`IGLBridge`, BendGUI's input, `AgentServer::ProcessEvents`, the
  framebuffers, the folder picker) and for the hung front tab.
  S1 was written and run: `WGL_NV_DX_interop2` carries a tab's GL picture
  to another process's GL on this machine, the shell switches in one frame
  with no flash and outlives a hung and a killed tab, and the white frame
  was reproduced (40 of 40) and removed by the cloak (0 of 40). The
  miniature did not show the flash at first: bare popup windows are not
  drawn until they swap, and a framed one is white only when its first swap
  after the show is late; a frame of work and a late first frame were added
  to find it. `editor-tabs-flash-measure.py` is the first session's
  sampler, copied here as it was. Nothing of the engine was changed or
  built.
- 2026-11-24: the user answered Q1: no cloak, the shell, "if it is fit".
  The branch was put on the tabs branch's tip (`60f7bb99`) and M1 to M4
  built and verified the same day on Windows (as built, under Milestones):
  the window is the shell's, tabs draw into shared textures and are handed
  the user's input, and the handover of editor-tabs.md M3 is gone. 0 white
  frames in 100 switches and 10 new tabs on the real editor.
- 2026-11-24, later: M5 to M7 the same day: the cursor's shape (a hook in
  BendGUI, on a branch of project-gui, pushed at the user's word), the folder
  picker shown by the shell, buttons as events, `tabs-test.py` for the
  shell, the MCP server, `dev.py` and the docs. Every check passes; an idle
  tab behind costs about twice what it did, which is noted and not yet
  understood.
- 2026-11-24, after the merge: the branch was merged into master at the
  user's word (project-gui `6bf26ca`, project-engine `7094a4ff`, build 1219),
  master having been merged into it and the build, `tabs-test.py` and the
  flash measure run again first. The idle tab's check was loosened to "it
  sleeps" (under 5 %), its cost still open. Then, on the user's look at the
  master editor, Home moved from a tab's bar into the strip.
- 2026-11-24, on the user's next look: an agent's outline round a tab behind
  was drawn unlike the one round the tab in front, and its corners looked
  broken. Not the strip's doing: BendGUI's panel shader mixed a border with
  its fill a channel at a time, so over a fill of no alpha the 0.5 point
  stroke took the fill's black with it, a quarter of its colour along a
  straight edge and a half where a corner's curve leaves the pixel grid,
  while round the front tab's opaque fill it kept a half all the way. The
  shader now weighs each by its own alpha (`MixByAlpha`, project-gui branch
  `claude/tab-stroke`). Measured at 100 %: the tab behind's straight edge
  from 21 % of the stroke's colour to 51 %, its corner pixel for pixel the
  front tab's; seven other screens of the editor byte for byte as before.
  Pushed at the user's word. Then, asked why the outline was not at its full
  colour (0.5 point is half a pixel at 100 %), a trial on the same branch:
  BendGUI draws a stroke in whole physical pixels, never less than one. The
  outline is `FF9F4A` along its edges and a smooth arc at its corners, and
  every 0.5 point border of the editor is its theme colour at 100 % as it is
  on a 2x display. The user looked at the trial's window, set its Border
  to `#31302f` in Home's settings (what a border was at half of `3A3938`
  over the background) and asked for that as the new default: the dark
  palette's `Theme::Border`. The light palette's and `BorderLight` are as
  they were, drawn at their full colour now. And an agent's tab is outlined
  in `Theme::AppSign`, the glow's colour, at the user's word, not in the
  selection's. Merged into master the same night (project-gui `5b3af74`,
  project-engine `d41ba543`, build 1222).
- 2026-11-25: Home's Settings button moved into the strip at the user's
  word, its last button, as Home is its first (as built, under Milestones).
  Merged (project-engine `e1b5808c`, build 1223). Then the strip's height
  was made the theme's: a tab `HeightButton` tall, `WindowPadding` above,
  `PanelGap` below, the strip their sum (merged, project-engine `6060bcee`,
  build 1224), and its bottom edge given a stroke.
- 2026-12-12: the user found typing into the Inspector late, and
  characters lost. A tab asleep between frames (its caret's beat with a
  field focused, or idle) was woken by the shell's key or character, but
  `GLBridge::WaitEvents` took nothing from the link: only `PollEvents`
  did, so the character waited until something else made the tab draw
  without sleeping (an agent's request, the pointer). `WaitEvents` now
  hands the link's events on as `PollEvents` does
  (`GLBridge::TakeRemoteEvents`). Checked in a window of the worktree's
  own (build 1267), characters typed through the shell 2.5 s apart into
  Desert's GroundLayer grainMetres, the shell's picture taken 80 ms after
  each: before, the first showed and the next two did not (they came in
  only with later requests); after, each showed. The tab, idle with the
  field focused, still sleeps (94 ms of CPU in 10 s).
- 2026-12-13: the user found a new tab "aşırı yavaş". Measured with a
  boot trace (`GHOST_BOOT_TRACE=1`, `Infrastructure/BootTrace`: each line
  before the first swap stamped with the milliseconds since the process
  was created), five cold tabs: 505 to 559 ms to the first swap, of which
  the window and its GL context 240 to 266 ms (the driver's: about 100 ms
  a process in a bare ctypes probe, the rest inside nvoglv64 waiting on its
  own thread in wglMakeCurrent, not understood), `GLProgram::BeginWarmUp`'s
  hidden contexts 103 to 137 ms, glfwInit 37, the rest under 20 each. A
  spare tab kept ready showed a new tab in 48 to 74 ms but cost a process
  of 360 MB idle; the user set it aside for D10. Built on branch
  `claude/fast-new-tab` (M9). `tabs-test.py` (40 switches, the folder
  picker): new_tab on Home answers in 18 to 19 ms median (31 to 35 at most)
  where a tab took about 500; a project opened from Home answers once its
  tab's process has opened it, 0.9 to 1.5 s with a built module; a switch
  33 ms median as before; Home in the strip, go_home in a tab and
  send_tab_home each end the tab with exit code 0 and leave a tab on Home
  in its place; an idle tab behind 1.09 % of a core. The test's strip was
  35 points where CLAUDE.md says 34 (two of its checks had failed on the
  spare's build for that); it says 34 now.
