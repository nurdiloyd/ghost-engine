# A game's UI without BendGUI

**Status:** done (2026-11-08): M1–M8 on master; not exercised on a Mac.

## Problem

BendGUI is the application's GUI (ui-objects.md D8), yet three things a game
ships still draw with it.

**A game's HUD.**
- `IGame::DrawHud` (`IGame.h`) hands the game the Game view after the 3D
  pass, and the game draws with BendGUI there (`GameHost::DrawActiveGameHud`,
  inside `BendGUI::BeginInert` while stopped).
- ui-objects.md D7 kept this "for a game that wants a crisp, code-drawn HUD".
- Sands draws all of its UI this way, about 2,900 lines: the HUD, every menu,
  the counters, the map, the memo slips, the review letter and the admin
  form (`SandsHud.cpp`, `SandsForms.cpp`, `SandsMenus.cpp`, and
  `SandsAdmin.cpp` through the forms).
- It uses a handful of calls: `DrawPanel` (13 lines), `DrawText` (6),
  `Corner` (6), `GetTextWidth` (5), `AddFont`, `UseFont` and
  `GetCenteredTextBaseline` (2 each), `CurrentFontIndex`, and one
  `DrawButton`, which gives a form's line its hover and its click.
- The SDK carries `BendGUI.h` for this (the `BENDGUI_HEADER` the engine's
  CMakeLists hands `copy-project-sdk.cmake`).

**The player.**
- `PlayerMain.cpp` draws the game inside BendGUI's overlay
  (`BeginOverlay`/`EndOverlay`) and publishes BendGUI's text focus to
  `Input`.
- `PlayerSplash.cpp` draws the opening with BendGUI.
- `AgentOverlay.cpp` draws a development export's glow and the agent's
  cursor with BendGUI (`DrawInnerGlow`, `LoadIcon`, `DrawIcon`).
- `AgentServer.cpp` hands an agent's keys, characters and scroll to BendGUI
  (`ProcessKey`, `ProcessChar`, `ProcessScroll` on the base layer).

**The runtime around them.**
- `bend-gui` is linked into the runtime's targets
  (`target_link_libraries(${target} PRIVATE bend-gui glfw)`).
- The editor's theme is in the runtime (`Infrastructure/Theme.h`).
- The text package and `TextureLoader` link the stb_truetype and stb_image
  that BendGUI compiles (ui-objects.md D8).

**What an object cannot draw yet.** Objects are not yet enough for a HUD:
- **Shapes.** A sprite (`kSpriteFragmentShader` in `SceneRenderer.cpp`) is a
  square, an ellipse, a box rounded by a quarter of its shorter side, or a
  picture. It has no arc, no corner of a chosen radius, no outline and no
  soft edge for a shadow or a scrim.
- **Text.** A text is one line in the runtime's one face, with no opacity
  (`TextRendererSpec`). A game cannot measure a line, so it cannot lay text
  out beside other things or wrap it.
- **Order.** Sprites and text are drawn in the see-through pass, with the
  farthest centre first (`distanceSquared`), depth-tested and never
  depth-written. Then the puffs are drawn "over all of it" (`DrawPuffs`),
  and then E38's bloom and shimmer pass over the finished Game view. So, in
  a UI laid in one plane:
  - a part whose centre is farther off the view's axis than what lies
    behind it is drawn first and covered;
  - anything nearer than the UI hides it;
  - dust is drawn over it;
  - the bloom spreads its whites;
  - the shimmer moves the parts that lie over the far ground and the sky.
- **Writes.** A game writes a run object's transform, text and colour by
  handle (`SceneService::WriteTransform`, `WriteText`, `WriteSpriteColor`),
  but not the rest of a sprite or a text: its shape, its font or its
  opacity.

## Goal

BendGUI is the editor's, and nothing a game ships draws with it. A game's
UI is objects, SpriteRenderers and TextRenderers in front of its camera,
listed, picked and inspected like the rest of its world. The Game view draws
them after everything else, in their own order, over everything. A game
module cannot include BendGUI, and a player does not link it.

## Decisions

- **D1 BendGUI is the editor's alone** (user, 2026-11-08). No game module
  calls it, the SDK does not carry it, and neither the player nor the
  runtime links it. This reverses ui-objects.md D7: `IGame::DrawHud` goes,
  and the "No camera" notice becomes the editor's to draw.

- **D2 A game's UI is objects in front of its camera** (user, 2026-11-08,
  the first of the two ways put to them). The second way, a screen-space
  layer, would have reversed ui-objects.md D1, so there is still no canvas
  and no screen space.
  - A game's UI hangs under one root object, a child of the camera.
  - The root sits just past the near plane, at a distance `d`.
  - Its scale makes one unit of its space one point of the Game view:
    `2 · d · tan(fieldOfView / 2) / viewHeightPoints`.
  - Its children are laid out in points, as a HUD is now: x right, y up,
    the origin at the view's middle, a sprite's scale its half-size in
    points.
  - The game writes the root again whenever the view's size or the camera's
    field of view changes.
  - The game writes its camera by handle, and `SceneService::WriteTransform`
    places the camera's children (`PlaceChildrenOf`). A camera written
    straight into the registry, as Sands' `MoveCamera` does now, would leave
    its UI behind.

- **D3 A layer drawn last.** A SpriteRenderer or a TextRenderer may name
  `"layer": "ui"`; the default, `"world"`, is drawn as now. (The plan
  first called it "overlay", a word the editor's own overlay already has.)
  - In the Game view, UI-layer objects are drawn after the whole picture,
    raster or traced: after the see-through pass, the puffs, and the bloom
    and the shimmer.
  - They are drawn in their `"order"`, higher over lower, with no depth
    test and no depth write. Parts of one order are drawn as the world's
    are, the farthest first and an object's text over its own sprite; a
    game that layers its UI gives each part an order of its own.
  - So nothing in the world hides them, no post pass touches them, and a
    panel never covers its own text. This is still the first way
    (D2): the objects stand in the world, in front of the camera, and only
    the order they are drawn in is theirs.
  - In the Scene view they are drawn where they stand, as world objects.
  - They are drawn at the render scale, the trade the user took with the
    first way. Drawing them at the window's resolution is under "Later".

- **D4 Sprite shapes for a UI.** A sprite's new fields are each a share of
  its own size, so that a shape is the same at any scale and under any
  parent:
  - `"cornerRadius"`: a share of the shorter half-side, from 0 (square) to
    1 (fully round); `"rounded"` keeps its 0.5.
  - The shape `"arc"`: a ring inscribed in the quad, swept clockwise as seen
    from its front from `"startDegrees"` to `"endDegrees"` (0 to the right,
    90 down), `"thickness"` of the radius thick, with round ends. A sweep of
    360 or more is a whole ring.
  - `"outlineWidth"` and `"outlineColor"`: an edge drawn inside the shape;
    and `"fill"` (true by default), false for the edge alone, as a form's
    empty box is.
  - `"softness"`: the edge faded in from the outside over that share, for a
    drop shadow or a scrim, so a soft shape still fits its quad.
  - A picture takes `"cornerRadius"` too, its corners rounded.
  The arc's distance is the one written for BendGUI's dropped `DrawArc`,
  moved into the sprite program: within the sweep the distance to the ring,
  past it the distance to the nearer round end.

- **D5 Text for a UI.** A text's new fields:
  - `"font"`: a `.ttf` in the project's assets, or the runtime's own face
    when none is named. There is one glyph atlas per font, as the text
    package allows already (ui-objects.md D8).
  - `"opacity"`.
  - `"layer"` and `"order"`, as in D3.
  A game measures a line with `SceneService::MeasureText(font, text)`: its
  width, and the font's ascent and descent, at a line height of 1. With
  these a game lays its text out and wraps it itself, and a TextRenderer
  stays one line.

- **D6 A run object's renderers are written whole by handle.**
  `SceneService::WriteSpriteRenderer(handle, spec)` and
  `WriteTextRenderer(handle, spec)` join `WriteText` and `WriteSpriteColor`.
  A game that writes its UI every frame compares first and writes only what
  changed.

- **D7 A game keeps the shape of its UI code.**
  - Sands' HUD and forms are immediate-mode code: each frame they say what
    is drawn where. They keep that shape over a small layer of the game's
    own (Sands' `src/Ui/`).
  - Each call takes the next object from a pool under the UI root, writes
    it if it changed, and names it after what it draws, so the Hierarchy
    reads.
  - The end of the frame despawns what was not drawn.
  - Hit testing is the game's own, over the rectangles it laid out, from
    `Input::PointerX`/`PointerY` and `PointerPressed`, behind Input's gate
    as every read is, so a stopped game's buttons are as deaf as before.
  - The layer moves into the runtime only when a second game wants it.

- **D8 What holds D1.**
  - The SDK has no `BendGUI.h`, and no header in it includes one, so a
    module that calls BendGUI does not compile.
  - The runtime does not link `bend-gui`; the editor does.
  - The runtime compiles its own stb_truetype and stb_image, static
    (`STBTT_STATIC`, `STBI_STATIC`), in the text package and
    `TextureLoader`: the route ui-objects.md D8 named for this. The vendored
    headers stay the one copy.
  - The player's opening and the development overlay are drawn by a small
    painter of the runtime's own: rounded quads and arcs by the sprite
    program's distances, and text through `GhostText`. It is the player's
    chrome and is never in the SDK.
  - An agent's input reaches BendGUI through the editor, and the runtime
    feeds only `Input`.

## Milestones

- **M1 Objects that can be a HUD** (engine).
  - SpriteRenderer: `cornerRadius`; `arc` with `startDegrees`,
    `endDegrees` and `thickness`; `outlineWidth`, `outlineColor` and
    `fill`; `softness`.
  - SpriteRenderer and TextRenderer: `layer` and `order`, and the UI
    layer's stage in `SceneRenderer` after E38's pass.
  - TextRenderer: `font` and `opacity`. The fonts are AssetService's
    (`FontForName`, `FontNames`), the runtime's own among them, and the
    renderer keeps a glyph atlas for each.
  - `SceneService::MeasureText`, `WriteSpriteRenderer` and
    `WriteTextRenderer`.
  - The scene contract's sync points, in the same commit:
    - `SceneSpec.h` and `SceneParser`;
    - the inspector's fields;
    - `ProjectTools`' scene check (a font the project does not have, a
      layer that is neither);
    - `kArchitectSystemPrompt` (the fields, the layers, and the "Start"
      button on the UI layer) and the fonts listed with the project's
      assets;
    - the template, whose behaviour README names no field and is
      unchanged.
  - `GHOST_MODULE_ABI_VERSION` 117 → 118. The behaviour ABI stays, since
    `GhostBehaviour.h`'s `SpriteRenderer` and `TextRenderer` copies do not
    change.
  - Verified by numbers on a test scene:
    - an arc's ends and thickness, sampled;
    - a panel's text over it at both orders;
    - a box nearer than the root hiding nothing;
    - the bloom and the shimmer on, and the UI's pixels unchanged.
  - **Verified (2026-11-08, build 1063, Windows).** The worktree's editor
    opened a test project, `ghost-engine-workspace/projects/ui-test/` (the
    worktree's own, untracked). Its Game view was 1262 × 710 pixels, so
    614.9 pixels to a unit at a metre, and its camera stood at the origin
    with a field of view of 60. Its game crossed the module boundary with
    each new call.
    - **The game's calls.** `WriteSpriteRenderer` turned a white square
      into a green half ring on the UI layer. `MeasureText` measured
      "Desert Sweepers 0123" 10.678 lines wide in Courier Prime and 8.899
      in the runtime's face. Ascent minus descent was 1 in both, and the
      baselines were -0.196 and -0.272. A missing font was refused, and a
      spawned text on the UI layer was drawn.
    - **Arcs.** A half ring of thickness 0.3 and radius 0.15 drew its band
      from 271.9 to 299.6 pixels (27.7 against 27.6 worked out). It was
      #FF3030 to the bit. Its round end reached 10 pixels past the sweep
      and not 22.
    - **Order.** Black "ABC" on a panel of a lower order measured a
      minimum of 0. Under a panel of a higher order, that panel's box
      measured 255 throughout.
    - **Text.** White text at an opacity of 0.5 peaked at (143, 145, 147),
      halfway between white and the backdrop (32, 36, 40). The two fonts'
      ink lay inside the widths `MeasureText` gave: 104 to 557 against
      102.8 to 562.4, 760 to 1136 against 756.1 to 1139.1, and 574 to 706
      against 571.1 to 709.1.
    - **Nothing hides the UI layer.** A box half a metre away, nearer than
      the UI, left a UI square on it pure green. A world square at the
      same distance as the UI read the box's own colour.
    - **The bloom leaves the UI alone.** Over an emissive sphere with the
      bloom on, a #808080 UI square read 128 in every pixel of a 33 × 33
      box. The same square on the world layer read 143 to 227.
    - **Shapes.** A soft scrim rose smoothly from the backdrop at its edge
      to 255 at its middle. A circle with its outline and no fill drew a
      gold band about 10 pixels wide, and nothing of its fill when that
      was made red. A pill's corner was backdrop. A rounded box's magenta
      edge ran 10 pixels over a white fill. An arc from 90 to 360 left its
      lower right quarter open.
    - **The Scene view.** Seen from the game camera's place, the Scene
      view hid the UI square behind the box: no pixel within 10 of #00FF00.
    - **The inspector** listed the fields by kind, with no corner radius
      for a circle.
    - **The log** held no error.
  - **Not exercised:**
    - The shimmer (the scene had none). The UI is drawn after the pass
      that draws it, as after the bloom.
    - The puffs (none in the scene). The UI is drawn after them by the
      code's order.
    - A traced frame (no tracer on Windows).
    - The Mac build.
    - Sands. It names nothing whose signature changed (`MeasureText`,
      `AssetService`), so it needs only the rebuild ABI 118 asks for. The
      game worktree's `SandsRozet`, written for the dropped `DrawArc`, does
      not build until M2 redoes it on objects.
- **M2 Sands' Rozet medal on objects** (game, its G28).
  - Sands' UI layer (D7) and the camera's root (D2), with `MoveCamera` and
    `MoveChaseCamera` writing the camera by handle.
  - The medal and its quota's rings.
  - `/objects` lists them under the camera, and their colours are sampled
    against the boards.
- **M3 Every Sands screen on objects** (game, its G32).
  - The screens: the HUD, the forms (their `Line` hit-tested by the game,
    not by `BendGUI::DrawButton`), the menus, the counters, the map, the
    memo slips, the review letter and the admin form.
  - Courier Prime's two faces become fonts by file, not `AddFont`.
  - After it, nothing in the game's `src/` names BendGUI, and `game_menu`
    lists and chooses as before.
- **M4 The SDK without BendGUI** (engine).
  - `copy-project-sdk.cmake` loses `BENDGUI_HEADER`, and the SDK's headers
    lose their BendGUI includes.
  - `IGame::DrawHud`, `GameHost::DrawActiveGameHud` and
    `SceneGame::DrawHud` go, and the editor draws "No camera" itself, from
    what `GameHost` says.
  - The module ABI is bumped.
  - Cities, which does not build already (scene-objects.md, Status), loses
    its last BendGUI calls when it is next brought up to date.
  - **Built (2026-11-08, build 1064, module ABI 119).**
    - `IGame::DrawHud` is replaced by `IGame::GameViewNotice()`: words for
      a Game view with no picture, which `SceneGame` answers "No camera"
      with.
    - `GameHost::DrawActiveGameHud`, its inert scope and its font reset go.
      `GameHost::ActiveGameViewNotice()` answers in the Game view only.
    - `EditorUIProjectScene::DrawGamePanel` draws the notice over the
      panel mask, in the editor's face at the old size and grey.
    - The player draws nothing over its game: both of its calls go, and
      its frame keeps BendGUI only for its own opening and overlay (M5).
    - `copy-project-sdk.cmake` copies no `BendGUI.h`, and the engine's
      CMakeLists hands it none. `ghost-engine-api` no longer lists
      BendGUI's include directory.
    - No SDK header ever included `BendGUI.h`. Eleven runtime headers in
      the SDK still name it in comments (`Theme.h`, `Font.h`,
      `Constants.h`, ...), which M5, taking BendGUI out of the runtime,
      rewrites.
    - CLAUDE.md, SCENES.md, BUILD.md and BendGUI's ARCHITECTURE.md say so.
  - **Verified (2026-11-08, Windows).**
    - The bundle's `Resources/sdk/include` has no `BendGUI.h`.
    - A file of the test project that includes it stops the build:
      `fatal error C1083: Cannot open include file: 'BendGUI.h'`. Without
      it, the project builds.
    - Sands (`e5fecdc`) built against the new SDK in 12.5 s.
    - With the test scene's Main Camera deleted, the Game view showed
      "No camera" in the editor's grey, its ink centred at (639.5, 392.0)
      in a Game view whose middle is (640, 392). Undo brought the picture
      back and the words went.
    - **Not exercised:** a player built on this runtime (an export), and
      the Mac build.
- **M5 A player without BendGUI** (engine).
  - `PlayerMain` runs no BendGUI frame.
  - `PlayerSplash` and `AgentOverlay` draw with the runtime's painter (D8).
  - `AgentServer` hands an agent's input to the editor's hook, not to
    BendGUI.
  - `Theme.h` moves to the editor, all but the scene's background colour.
  - `bend-gui` and its assets go from the runtime's targets and the
    player's bundle.
  - **Built (2026-11-08, build 1066, module ABI 120).**
    - `WindowPainter` (`src/Runtime/Infrastructure/`) is the runtime's
      painter, in window points: a rectangle with round corners, the inner
      glow by BendGUI's own falloff (a square of the depth, measured from
      corners at least 1.5 glow widths round), a picture as a template or
      in its own colours (linear, no mipmaps, as the editor's icons), and a
      line of text through `GhostText` sized by its line height, its
      glyphs' distances read as the world's text reads them. One program, a
      quad a draw. No arcs: nothing it draws has one. `Release` frees its
      GPU objects; the destructor touches no GL.
    - `AgentOverlay` draws with it, each part in a painter frame of its
      own, so the editor's status dot (BendGUI) goes between the glow and
      the pointer. Its colours are handed in (`UseColors`, the editor's
      theme every frame; a player keeps the dark palette's), and the
      glow's corner is `NativeWindow::CornerRadius` (macOS: the window's
      `_cornerRadius`, as BendGUI reads it, drawn a plain circle; elsewhere
      0, as before).
    - `PlayerSplash` draws with it: the ghost and its eyes as templates,
      the name in Gabarito Bold through `GhostText` (the player's build
      copies that one file of the editor's fonts into its
      `assets/splash/`), the studio's logo in its own colours, its size
      read from the decoded picture (`ReadPngSize` went).
    - `PlayerMain` runs no BendGUI frame: the window's background (the dark
      palette's, its own constant) and the game's picture are drawn in a
      painter frame, in the state the editor's GUI frame gave the 3D pass;
      no `BendGUI::Init`, `Shutdown` or `Process*`, and no text-input focus
      or character callback, since nothing in a player is typed into.
    - `AgentServer::SetInterfaceInputHandler`: an agent's key, character
      and wheel go to Input and to the application's handler; the editor
      gives them to BendGUI's base layer. `/input`'s character is decoded
      by `GhostText::TextLayout::DecodeUtf8`.
    - The runtime compiles its own stb_truetype and stb_image, static to
      `Font.cpp` and `TextureLoader.cpp`, from BendGUI's vendored headers
      (`BEND_GUI_STB_DIR`); the editor's BendGUI compiles its own.
    - `Theme` moved whole to the editor (`Contexts/Editor/UI/Theme.h`),
      exported by nothing. Unlike the line above, the runtime kept none of
      its values: the scene's background was already the host's to pass to
      `RenderActiveGame`. The Scene view's overlay is drawn in
      `SceneViewColors` (runtime), which the editor hands to
      `GameHost::UseSceneViewColors` every frame; hex colours are the
      runtime's `HexColor`, which `Theme::ToHex` and `TryParseHex` call.
    - Linking: `bend-gui` is compiled into the editor and nowhere else, with
      GLFW's and glad's import sides (`GLFW_DLL`, `GLAD_GLAPI_EXPORT`) and
      GLFW's include directory only, never its target. GLFW is built with
      `_GLFW_BUILD_DLL` on Windows, so the runtime DLL exports its
      functions (and takes GLFW's empty `DllMain`). The player carries no
      BendGUI assets, and its POST_BUILD removes the ones an older tree
      left. The SDK leaves out `WindowPainter.h` and `AgentOverlay.h`.
    - Every comment in `src/Runtime` and `src/Player` that named BendGUI
      names the editor's GUI or the window's 2D pass instead.
    - The module ABI is bumped: `AgentServer` and `GameHost` changed shape.
  - **Verified (2026-11-08, Windows).**
    - `grep -r BendGUI` finds nothing in `src/Runtime`, `src/Player` or the
      bundle's `Resources/sdk/include`; the SDK has no `WindowPainter.h`,
      `AgentOverlay.h` or `Theme.h`.
    - `dumpbin /exports` of the three runtime DLLs (Debug, Release and the
      development one): no BendGUI export, no "BendGUI" byte in the file,
      129 GLFW exports, and no stb_truetype or stb_image export (the 16
      `stbi_write_*` are stb_image_write's, as before). The players: none
      either. The editor imports 10 GLFW functions from the runtime and
      carries BendGUI.
    - The build had no new warning.
    - The editor's glow over the plain frame, the left edge's blue at x = 0,
      1, 4, 8, 12 and 16: +86, +75, +48, +20, +5 and 0, which is 1 : 0.872
      : 0.558 : 0.233 : 0.058 against BendGUI's falloff's 1 : 0.875 : 0.550
      : 0.234 : 0.051. The right and top edges the same.
    - The agent's pointer: the dot exactly AppSign (63, 156, 178) within 3
      points of the pointer, its shadow taking the ground to 0.70 (33 to
      23), PointerShadow's 0.3.
    - An agent's keys: "focus world" typed by `/input` characters into the
      command palette, and Enter ran `focus_world_origin` from it
      (`[Command] focus_world_origin (palette)`); the palette closed.
    - The Scene view's colours: the gizmo's X handle, 72 pixels in GizmoX's
      #e6525c; with GizmoX set to #00ff00, the same 72 pixels green and none
      of the old; set back, the theme unchanged.
    - An export of the test project (12.7 MB): no file in it holds
      "BendGUI", it has no `bend-gui-source`, and its `assets/splash` has
      Gabarito Bold. Run by `run_export` (2560 × 1441):
      - the engine's card black, the ghost white and upright, its eyes
        black at their places, and "Ghost Engine" inked from x 1171 to
        1388, its middle at 1279.5 for the window's 1280;
      - the studio's card exactly its #20304a, the logo's halves exactly
        their (230, 30, 40) and (20, 200, 60), the red on the left;
      - the game drawn after it, the player's own glow falling off as the
        editor's (0.568 and 0.243 at 4 and 8 points), its dot (63, 156,
        178);
      - `stop_export`: exit 0, not forced; neither log has an error.
    - Sands (`e5fecdc`) built against this SDK in 14.0 s and loaded.
    - **Not exercised:** the Mac build (`NativeWindow::CornerRadius`,
      GLFW's functions exported from the dylib, BendGUI in the editor's
      executable), the Windows cross-build from a Mac, and the splash's
      name against BendGUI's width, for want of an older player to run
      but the b12 release.
- **M6 The text a HUD's labels and counts need** (engine; Sands' G28,
  at the user's "Engine text first", 2026-11-08).
  - The Rozet boards space their labels in capitals (`letter-spacing`
    0.18 em, the medal's word 0.24) and set their numbers in figures of
    one width (`tabular-nums`). Neither could come from the font. Rubik's
    own figures are proportional (a 1 is 428 units, a 0 635), stb_truetype
    applies no OpenType feature, and Rubik maps no thin or hair space.
  - **Built (2026-11-08, build 1068, module ABI 121).**
    - `GhostText::TextSpacing` (TextLayout.h), which `TextLayout::Lay` and
      `Width` take:
      - the room added between two glyphs, in ems of the font
        (`Font::UnitsPerEm`, from the head table). None goes after the
        last glyph, so a centred line is centred on its ink.
      - figures of one width: each of 0 to 9 stands in a cell as wide as
        the face's widest figure, in its middle, and is kerned with
        nothing.
    - A TextRenderer's `letterSpacing` (in ems, 0 by default) and
      `tabularFigures` (false by default). They are carried through:
      - SceneSpec, its edit spec and the component;
      - the parser both ways, written only when not the default;
      - the Inspector, as a number and a switch;
      - the drawn mesh and the outline's measure
        (`SceneRenderer::MeasureText` now takes the component);
      - `SceneService::MeasureText(const TextRendererSpec&, TextMeasure&)`,
        for a game's own layout;
      - the Architect's prompt, which names both.
    - Behaviours see only a text's words and colour, so the behaviour ABI
      stays as it was. The module ABI is bumped, since the spec a game
      writes changed shape.
  - **Verified (2026-11-08, Windows).**
    - ui-test, in the runtime's own face (Google Sans Flex: em 2000, line
      2504; proportional figures, a 1 830 units, a 0 the widest at 1401).
      Four labels 0.07 high were written into its scene. Each outline,
      which is the label's measure, came out exactly as the layout's
      arithmetic says:
      - "HHHH" 0.5 em apart: 0.257971 m (0.174105 without the spacing);
      - "1111" and "0000" of one width: 0.156661 each;
      - "1111" plain: 0.092812.
    - The Inspector: `set_component_field` gave "1111" figures of one width
      (0.156661), then 0.25 em spacing (0.198594). Two undos gave 0.092812
      back. The switch and the number read back as written.
    - Drawn, against Google Sans Flex's outlines and the rule:
      - "HHHH": ink 288 to 439, expected 287.57 to 439.04;
      - "1111" of one width: 321 to 403, expected 320.32 to 403.24;
      - plain "1111": 335 to 389, expected 335.05 to 388.52.
    - Written back: going Home, the editor wrote the scene itself. It kept
      `letterSpacing` 0.5 and `tabularFigures` true where they were set,
      and left both out where they were not.
    - Sands built against it in 14.0 s. Its medal's labels and counts
      inked within a pixel of Rubik's outlines, spaced as its board says
      (Sands' G28).
    - **Not exercised:** a Mac, a player.

- **M7 A text's soft edge** (engine; Sands' G28, at the user's "Motor
  işleri", 2026-11-08).
  - The Rozet boards shadow their text (`.sh`: `text-shadow: 0 1px 2px
    rgba(30,18,8,.5), 0 2px 12px rgba(30,18,8,.32)`). A shadow is a copy
    of the line under it, and the near one's 2-pixel blur needs letters
    whose edges are soft.
  - **Built (2026-11-08, build 1076, module ABI 123).**
    - A TextRenderer's `softness`: how far either side of its letters'
      outlines their edges fade, as a share of the line, 0 by default.
    - The sprite program's glyph mode then takes the edge as a smoothstep
      centred on the outline, a blurred copy's, never narrower than a
      pixel. With none, the edge is drawn exactly as before.
    - The glyphs' field reaches 4 of the bake's 32 pixels a line either
      side of an outline, so the softest edge is 0.125 of the line
      (`GlyphAtlas::MostSoftness`, `FieldPerLine`). The boards' 2-pixel
      blur is within it at their sizes; their 12-pixel one is not, and
      Sands draws it as a soft box round the line's ink.
    - It is carried as M6's fields are: the spec, its edit spec, the
      component, the parser both ways, the Inspector (0 to 0.125) and the
      Architect's prompt.
  - **Verified** with M8 below.

- **M8 A sprite that blurs what is behind it** (engine; the same).
  - The boards' veils (the promotion's and the dossier's) blur what is
    behind them: `backdrop-filter: blur(12px)`, under 66 % and 70 % of a
    dark grey. Without it, the HUD under a veil competed with the screen
    over it, and Sands faded the HUD back instead.
  - **Built (2026-11-08, build 1076, module ABI 123).**
    - A SpriteRenderer's `backdropBlur`: the standard deviation, in world
      units, of a Gaussian blur of what was drawn before it, laid within its
      shape before the sprite. It applies on the UI layer in the Game view
      alone, and is 0 by default.
    - Drawing the UI layer, the renderer takes such a part's blur to the
      target's pixels where the part stands. It then copies the target as
      it stands, one sample a pixel (`BlurBackdrop`,
      `SceneRendererPost.cpp`), and takes it down to half its size, or a
      quarter past 16 pixels, through the bloom's levels and their box of
      four taps.
    - There it blurs the copy by a Gaussian across and then down, for what
      the boxes left of the blur. The sprite program's backdrop mode lays
      the result within the part's shape, before the part is drawn as it
      is.
    - `get_state`'s `game.render.ui.backdropBlurs` counts the parts the
      last raster frame blurred behind.
    - It is carried as M7's field is, the Inspector taking 0 to 10. The
      module ABI is 123.
  - **Verified (2026-11-08, Windows, the rozet worktrees' editor).**
    - Sands built against build 1076 in 14.6 s, with no warning.
    - The dossier's veil carried `backdropBlur` 0.015396: 12 of the board's
      pixels, times 0.78889 points a pixel, times 0.0016263 m a point.
      `backdropBlurs` was 1.
    - **The blur against a Gaussian.** The same held frame was taken with
      the blur and with it set to 0.
      - Under a veil a frame is the picture times 0.3 plus the veil's
        colour times 0.7, so the blurred frame should be a true Gaussian
        (σ 9.467 px) of the sharp one wherever nothing is drawn over the
        veil.
      - Over 49,591 pixels of the view's bottom middle (the HUD's keys and
        the vehicle behind the veil), the blurred frame missed that
        Gaussian by 0.25 of 255 on average and 1.60 at most. The blur
        itself moved those pixels by 3.54 on average.
    - **Its cost** was under the GPU time's noise: 6.9 ms a frame with the
      blur, 7.5 without (medians of a second, one frame in 32 timed).
    - **The promotion's veil.** 0.3 s in, the veil stood at 0.6846 of its
      way down (opacity 0.452) and its blur at 0.010541, that share of
      0.015396.
    - **A text's shadow.** "Credits" had softness 0.05626: 2 of the board's
      pixels over its 28.05-point line.
    - The log had no error.
    - **Not exercised:** a Mac, a player, a traced frame.

## Acceptance

- `grep -r BendGUI` finds nothing in Sands' `src/`, in the SDK
  (`Resources/sdk/include`), or in `src/Runtime` and `src/Player`.
- A module that includes `BendGUI.h` does not compile.
- The runtime's and the player's binaries carry no BendGUI symbol (`nm` on
  macOS, `dumpbin /symbols` on Windows).
- Sands' screens are drawn as they were, by numbers:
  - the medal's and the rings' colours, sampled;
  - a line of text within a point of BendGUI's width at the same size;
  - the UI unhidden beside a wall and in the chase camera;
  - the UI's white unchanged with the bloom on.
- `game_menu` lists and chooses the items it did.
- The UI's cost is measured in `game.render` before and after, in a Game
  view of 1600 × 900 points.

## Later

- The overlay drawn at the window's resolution, after the stretch, so a
  render scale under 1 does not soften small text. The overlay needs no
  depth, so it can be drawn after the copy.
- The UI layer (D7) in the runtime, when a second game wants it.
- Text that wraps by itself (`"maxWidth"`), for the Architect's labels.

## Log

### Status until 2026-11-15

> **Status: M1 to M5 done (2026-11-08): built, verified and on master, the
> engine's and Sands', pushed at the user's "commit ve push master". M6,
> the text a HUD's labels and counts need, was built and verified on branch
> `rozet` (build 1068, module ABI 121) and is on master with it, merged at
> build 1074, where the module ABI is 122: master's mute of the game
> (`6a4443b0`) had taken 121 meanwhile. M7 and M8, a text's soft edge and a
> sprite that blurs what is behind it, the last two things the Rozet boards
> asked of the engine, were built and verified on branch `rozet` at build
> 1076, module ABI 123.** Not exercised on a Mac.
> - M1, the objects' new fields, is `23f392d3` (build 1063, module ABI 118).
> - M4, the SDK without BendGUI and no `IGame::DrawHud`, is `1f014da5`
>   (build 1064, module ABI 119), its numbers under M4 below.
> - M5, a runtime and a player without BendGUI, is `40948430` (build 1066,
>   module ABI 120), its numbers under M5 below.
> - M2, the Rozet medal on objects, is Sands' `77f0919`, its numbers in
>   its G28.
> - M3, every Sands screen on objects, is Sands' `e5fecdc`, its numbers in
>   its G32. Nothing in Sands' `src/` names BendGUI.
> - They were worked on branches `rozet` in both repositories, each merged
>   with origin's master before it went there. Both sides of each had
>   taken the same numbers: the engine's E40 is the heightfield's brink and
>   this plan is its E41; Sands' D162 and G29 are the dunes' brinks, and
>   its decision and milestone for this are D166 and G32 (D162 and G29 in
>   the branch's own commits).
>
> This was decided at the user's "A
> olsun, fakat BendGUI oyunda asla kullanılmasın, bir çözüm üretelim.
> BendGUI sadece editor için kalmalı": a game's UI is objects in front of
> its camera, and BendGUI is the editor's alone. M1 was started at "M1'e
> başla".
>
> It came out of Sands' G28 (Rozet), whose rings were first drawn with an
> arc added to BendGUI (`DrawArc`, module ABI 118). That change was dropped
> before it was committed; its patch is kept outside the repository, and its
> arc's distance is reused in D4. The plan is worked on branch `rozet`
> (`../project-engine-rozet`).
