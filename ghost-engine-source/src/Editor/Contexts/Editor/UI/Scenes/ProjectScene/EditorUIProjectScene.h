#pragma once
#include "Contexts/Editor/AI/AIService.h"
#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/Services/ProjectNodes.h"

#include "Contexts/Editor/UI/ColorField.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>


#include "Contexts/Editor/UI/Scenes/AEditorUIScene.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Services/CommandRegistry.h"

struct GLFWwindow;
class EditorUI;
class UIService;

class EditorUIProjectScene : public AEditorUIScene {
public:
    // The top bar's card: its buttons, Theme::HeightButtonSmall tall, with
    // Theme::CardPadding() above and below them.
    static float TopBarCardHeight()
    {
        return Theme::CardPadding() + Theme::HeightButtonSmall + Theme::CardPadding();
    }
    // The top bar's height, which Home's bar and the window drag strip
    // share: its card, Theme::WindowPadding() in from the window's top and
    // sides (TopBarCardTop), and Theme::PanelGap under it, as far as the
    // cards below stand from it.
    static float TopPanelHeight()
    {
        return TopBarCardTop() + TopBarCardHeight() + Theme::PanelGap;
    }
    // The line the bar's buttons, its title and the window's own buttons are
    // centred on: the card's middle.
    static float TopBarCentre()
    {
        return TopBarCardTop() + (TopBarCardHeight() / 2.0f);
    }
    // How much of the window's top the system's border covers, in window
    // points (BendGUI::WindowTopBorderHeight: Windows 11's edge over the top
    // row of a window that draws its own title bar), handed over by
    // EditorUI::Render each frame before anything is drawn. The bar's card
    // stands that much further down, so it is as far from the window's
    // visible top edge as from its sides.
    static void UseWindowTopBorder(float points) { s_windowTopBorder = points; }
    // The tab strip's row (editor-tabs.md M4, Q1 as proposed): above the top
    // bar, on every screen, as tall as this, 0 for an editor without tabs.
    // The bar's card stands below it, and on Windows the window's own buttons
    // sit at its right end instead of beside the card. Handed over by
    // EditorUI::Render each frame before anything is drawn.
    static void UseTabStrip(float height) { s_tabStripHeight = height; }
    // An editor that is a tab of a shell's window (editor-tabs-shell.md):
    // what it draws begins under the shell's strip, so its bar's card stands
    // Theme::PanelGap below its own top, as it does below a strip, and the
    // window's own buttons are the shell's to draw, not its.
    static void UseUnderStrip(bool isUnderStrip) { s_isUnderStrip = isUnderStrip; }
    static bool IsUnderStrip() { return s_isUnderStrip; }
    // A component field's range as the Inspector and set_component_field say
    // it ("0 to 1", "over 0", "8 at most"), empty for a field with none.
    static std::string RangeText(const ComponentField& field);
    static float TabStripTop() { return s_windowTopBorder; }
    static float TabStripHeight() { return s_tabStripHeight; }
    // How tall a shell's strip is: a tab as tall as a button
    // (Theme::HeightButton), Theme::WindowPadding() above it, as far as the
    // bar's card is from the window's sides, and Theme::CardPadding() below
    // it, a panel's gap and the stroke along the strip's bottom edge, as what
    // a card holds stands from the card's edge. It follows the theme, which
    // Home's settings popup can change, which is why the shell hands it over
    // every frame, ended there on a whole pixel (EditorUI::Render).
    static float ShellTabStripHeight()
    {
        return Theme::WindowPadding() + Theme::HeightButton + Theme::CardPadding();
    }
    // The line the window's own buttons are centred on: the strip's, where
    // there is one, else the bar's.
    static float WindowButtonsCentre()
    {
        return s_tabStripHeight > 0.0f ? s_windowTopBorder + s_tabStripHeight / 2.0f : TopBarCentre();
    }
    // The size of the top bar's text: the view toggle's labels and the title.
    static constexpr float kTopBarTextScale = 0.45f;
    // The window's own buttons — minimise, maximise, close — which the editor
    // draws on Windows, where it has taken the system's title bar off
    // (EditorUI::DrawWindowControls), in the system's own design: square,
    // 46 points wide, in the window's top right corner, from its top edge to
    // the bar's card's bottom. macOS draws its own at the bar's left end.
    static constexpr float kWindowControlWidth = 46.0f;
    static float WindowControlsWidth()
    {
#ifdef _WIN32
        return s_isUnderStrip ? 0.0f : kWindowControlWidth * 3.0f;
#else
        return 0.0f;
#endif
    }
    static float WindowControlsHeight()
    {
        return s_tabStripHeight > 0.0f ? s_windowTopBorder + s_tabStripHeight : TopBarCardBottom();
    }
    // The top bar's card's right edge: Theme::WindowPadding() in from the
    // window's, or from the window's buttons where the editor draws them
    // beside it (no tab strip above it to hold them).
    static float TopBarCardRight(float windowWidth)
    {
        float controls = s_tabStripHeight > 0.0f ? 0.0f : WindowControlsWidth();
        return windowWidth - controls - Theme::WindowPadding();
    }
    // Where the bar's last button ends: the card's padding in from its edge.
    static float TopBarRightEnd(float windowWidth)
    {
        return TopBarCardRight(windowWidth) - Theme::CardPadding();
    }

    // A popup as tall as the window starts below the top bar, Theme's
    // PopupMargin under it, and ends as far above the window's bottom.
    // Home's settings popup sits where Adjust does.
    static float PopupTop() { return TopPanelHeight() + Theme::PopupMargin; }
    static float PopupHeight(float windowHeight)
    {
        return std::max(windowHeight - PopupTop() - Theme::PopupMargin, 0.0f);
    }

    
    EditorUIProjectScene(EditorUI& in_ui);
    // Takes its commands back out of the registry, which outlives it.
    ~EditorUIProjectScene() override;
    void DrawScene(int win_w, int win_h) override;
    void DrawGamePanel(int offsetX, int width, int win_h, int topOffset);
    // The game's frame rate under the Game view's frame, at the window's
    // bottom-right, the mirror of the agent status dot at its bottom-left.
    void DrawGameFramesPerSecond();
    // What SaveGameScreenshot did: the file, its size, and whether the
    // picture is on the clipboard too (and why not).
    struct GameScreenshot
    {
        std::string path;
        int width = 0;
        int height = 0;
        bool isOnClipboard = false;
        std::string clipboardFailure;
    };
    // The Game view's picture as a PNG at `requestedPath`, or at
    // screenshots/game-<date>-<time>.png on the Desktop when it is empty, and
    // on the clipboard when `copiesToClipboard` (save_game_screenshot,
    // Alt+S). False, with why, when there is no picture to save or the file
    // cannot be written; a clipboard that refuses it is told in
    // `outScreenshot` and is no failure, since the file is saved.
    bool SaveGameScreenshot(const std::string& requestedPath, bool copiesToClipboard, GameScreenshot& outScreenshot,
                            std::string& outFailure);
    void DrawMainWorkspace(int offsetX, int width, int win_h, int topOffset);
    // The Scene view's right column, over the viewport: the Hierarchy above,
    // the Inspector below, each on a card with the scene around it. Drawn for
    // every project alike — a game that reports no transform gets the
    // same panel with nothing in it, rather than no panel.
    void DrawSidePanel(int offsetX, int width, int win_h, int topOffset);
    // Everything the running game reports, on a card from `top` as tall as
    // its rows, up to `maxHeight`. The scene graph is flat — there is no parent
    // component — so this list IS the hierarchy, and it is the only way to
    // reach something standing behind something else. Returns the Y just past
    // the card, for whatever is drawn below.
    float DrawHierarchy(int offsetX, int width, float top, float maxHeight);
    // What is selected: the gizmo's tools, its transform and its components,
    // between `top` and `bottom`, on the card DrawSidePanel draws for it.
    void DrawInspector(int offsetX, int width, float top, float bottom);
    void DrawTopBarOnMainWorkspace(int offsetX, int width, int headerHeight, int topOffset);
    void DrawChatOnMainWorkspace(int offsetX, int width, int win_h, int topOffset);
    // The top bar is a card like the side panel's, inset from the window's
    // edges and centred on TopBarCentre(). Where the viewport fills its column
    // it reaches the window's top and the bar floats over it; elsewhere the
    // band around the card is the background. `viewportRight` is where the
    // viewport ends when it reaches under the bar.
    void DrawTopToolbar(int win_w, int topPanelHeight, bool isViewportUnderBar, int viewportRight);
    // Where the top bar's card starts, and where it ends, so the side
    // panel's first card stands as far below it as its cards stand apart.
    static float TopBarCardTop();
    static float TopBarCardBottom();
    // The top bar's card's fill and its buttons' at rest: the bar's colour,
    // or none over the objects' map, whose dots show through it (D47).
    glm::vec4 BarFill() const;
    static inline float s_windowTopBorder = 0.0f;
    static inline float s_tabStripHeight = 0.0f;
    static inline bool s_isUnderStrip = false;
    // The active game's views, as a segmented toggle in the top bar. Draws
    // nothing while there is no game. Returns the X just past the last
    // button so the next item can sit beside it.
    float DrawViewModeToggle(float startX, float buttonY, float buttonHeight);
    // The game's gizmos (sands-engine.md E53), as Unity's Gizmos button, at
    // the bar's right end left of the speaker: one button, as wide as its
    // neighbours and ending at endX, lit while the view shown draws them, a
    // click toggling that view's (toggle_gizmos). Draws nothing while there
    // is no game, and returns the X where it starts, or endX.
    float DrawGizmosToggle(float endX, float buttonY, float buttonWidth, float buttonHeight);
    // Jolt's own drawing of every physics body (toggle_physics_debug), as a
    // button of the same shape ending at endX, left of Gizmos: lit while it is
    // shown. Only in the Scene view, where it is drawn, and only in a build
    // with Jolt's debug renderer; returns the X where it starts, or endX.
    float DrawPhysicsDebugToggle(float endX, float buttonY, float buttonWidth, float buttonHeight);
    // The editable project name, drawn in the top bar. Gives up and draws nothing
    // when maxWidth leaves it no room, rather than colliding with the Play button.
    // The project's title, a field it is renamed in, its text's middle at
    // `centreY` (the bar's middle when below zero) and `fieldWidth` wide at
    // most: on the map's heading since project-flow.md M2 a.
    void DrawProjectTitle(float startX, float maxWidth, float centreY = -1.0f, float textScale = kTopBarTextScale,
                          float fieldHeight = 0.0f, float fieldWidth = 220.0f);
    // Writes the title being typed as the project's, unless it is empty (the
    // field gets `currentTitle` back) or already the title.
    void CommitTitleEdit(const std::string& currentTitle);
    // What the project's code is waiting on, in the top bar between Play and
    // Export: "Building..." while its module is being built, why a build
    // failed, and the question a project asks before code it has not been
    // trusted with is built or run, unless asksTrust is false (Modelling's
    // bar), which leaves that question to the map and the Game view.
    void DrawCodeStatus(float startX, float endX, float buttonY, float buttonHeight, bool asksTrust);
    // One such question and its two answers, right-aligned against `endX`:
    // 1 for yes, -1 for no, 0 while neither was clicked.
    int DrawTrustPrompt(float startX, float endX, float buttonY, float buttonHeight, const std::string& prompt,
                        const char* runLabel);
    // The same, said in the middle of the viewport while it holds no game yet
    // (UnbuiltGame), in either view: an empty Scene view says nothing of why
    // it is empty, and the top bar's question is easy to miss. With the button
    // that answers it — build, ask again, build again — whose area is the
    // card's and not the viewport's. Centred between `left` and `right`.
    void DrawUnbuiltNotice(float left, float right, float top, float height);
    void DrawSeperators(int win_w, int win_h, int topPanelHeight, float gamePanelWidth);
    void PlayClicked();
    // The Export popup's choices and export_project: the Export screen, and
    // the export started on it (EditorUIExportScene::StartProjectBuild); its
    // number, 0 when one is running already. Only a hand's export is shown in
    // Finder. `target` WindowsX64 exports for 64-bit Windows from a Mac
    // (sands-engine.md E11a). `development` makes a development export
    // (drive-exports.md M3); the popup makes the editor's default kind.
    int StartExport(bool revealWhenDone, ProjectBuilder::Target target, bool development);
    // The Export button and show_export_popup: the popup that asks which
    // platform to export for. Which ones this editor can export the project
    // for, and why not, is read here as it opens rather than every frame.
    void OpenExportPopup();

    // The Architect's chat, a card of the side panel's kind left of it
    // (architect-agent.md M2, D6 a): the conversation, the turn's steps as they
    // happen and its answer as it streams, and the prompt field with Send, or
    // Stop while a turn runs. toggle_chat (Cmd+L) shows and hides it.
    void DrawChatCard(float cardX, float top, float cardWidth, float bottom);
    // Where the chat popup goes: the middle of the window, below the top bar.
    struct ChatPopupRect
    {
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
    };
    ChatPopupRect PlaceChatPopup(int win_w, int win_h) const;
    void SetChatShown(bool shown);
    bool IsChatShown() const { return isChatCardShown; }
    // The project's map is drawn in place of the viewport (project-flow.md
    // M1 c), or under a workspace growing out of it (M2 c): the game is not
    // played and its view takes no pointer.
    // A map in the viewport's place, the project's or the Game's own: the
    // game is drawn only into a card now and then, and not played there.
    bool IsFlowShown() const { return IsMapDrawn() || IsGameMapDrawn(); }
    // Send and Enter in its field: what ask_architect does. False when a turn
    // is running already or there is nothing to send.
    bool SendChatPrompt(const std::string& prompt);
    // Stop and stop_architect.
    bool StopArchitect();
    // The chat's "Undo this turn" and undo_architect_turn: the project's files
    // as they were before the Architect's latest turn, rebuilt
    // (AIService::UndoLastTurn). False with why; a turn whose files changed
    // since is undone only with `evenIfChanged`.
    bool UndoArchitectTurn(bool evenIfChanged, std::string& outMessage);
    bool CanDragWindow(int win_w) override;
    // The top bar's card, and not the band around it: what is under the band
    // is the viewport or the background, and the card is the bar.
    bool IsOverWindowDragArea(double pointerX, double pointerY, int windowWidth, float stripHeight) override;
    // What a drag of the window's edge settles on (BendGUI::SetWindowResizeSnap):
    // where the Game view's 16:9 frame would fill its column within
    // kWindowSnapDistance of the proposed size, the size at which it fills it
    // exactly, by moving the side the drag moves — the height when both do.
    // Otherwise, and in the Scene view, which fills its column at any size,
    // the proposal is left as it is. Sizes are the window's content, in points.
    void SnapWindowSize(float& width, float& height, bool widthMoved, bool heightMoved) const;
    // A popup of its own, or the editor's command palette over it.
    bool IsModalOpen() const override;

    // Puts the active project's game in the viewport, for Home once it has
    // made a project active. A project the editor builds itself gets an
    // UnbuiltGame and a build, and its game when the build lands
    // (CollectProjectBuild); any other is opened from its module now.
    void OpenProjectGame();

    // Answers the commands that waited for something to take its time — a
    // build, an AI turn, a project's first build — once it is over. Every
    // frame, on whichever screen is up (EditorUI::Render).
    void UpdatePendingCommands();

    // Leave Play mode (if active) and sync the native toolbar icon. Chat
    // switches must not keep a stale simulation running. The edit history goes
    // back to where Play found it, as the world does.
    void StopPlayMode();

private:
    // Park the active project back in the project list and return to the home screen.
    void GoHome();

    // The window's layout, shared by the drawing and by SnapWindowSize: the
    // top bar's height, the viewport column's width for a window width (the
    // whole window, or what the chat column leaves of it), and the shape the
    // active view takes. The Game view's frame stands Theme::WindowPadding()
    // in from its column's sides, and FrameBottomMargin() from its bottom.
    static constexpr float kWindowSnapDistance = 10.0f;
    int GamePanelWidth(int win_w) const;
    ViewportShape ActiveViewportShape() const;
    // How far the Game view's frame stands from the window's bottom: under
    // it the agent status dot's square and its label (EditorUI's
    // DrawAgentStatus), which would otherwise lie over the game's picture;
    // Theme::WindowPadding() in a build that draws no dot.
    static float FrameBottomMargin();

    // The Adjust popup, opened from the button beside Home. Drawn last and
    // over a dimmed window, in a layer that covers it, so nothing behind it
    // answers while it is up (BendGUI::BeginLayer).
    // Closed by its own button, by Escape, or by a click outside it. It holds
    // nothing yet: it is the place settings will go.
    void DrawAdjustPopup(int win_w, int win_h);
    // The Adjust popup's Sky color row at (x, y): the active game's sky as a
    // ColorField, whose picker card holds its hex, kept above `bottom`, and
    // Default. False, and nothing drawn, when the game has no sky to set.
    bool DrawSkyColorSetting(float x, float y, float width, float bottom, float scale);
    // The Adjust popup's Lighting row at (x, y), above the sky's (whose card
    // opens downwards over what is below it): the scene's lighting as a
    // button that steps between raster and path traced (set_lighting's
    // method), and under it whether this machine traces it and why not.
    // The height it took; 0, and nothing drawn, when the game has no lighting
    // to set.
    float DrawLightingSetting(float x, float y, float width, float scale);
    // The Adjust popup's Sky row, under Lighting: the scene's sky as a button
    // that steps between a colour and a physical one (set_sky's method), and
    // under it what that means. The height it took; 0, and nothing drawn, for
    // a game with no sky to choose.
    float DrawSkyModelSetting(float x, float y, float width, float scale);
    // The Inspector's Color field card, after the side panel's clip so it
    // can stand over the viewport, kept between the Inspector's `top` and
    // `bottom`.
    void DrawComponentColorCard(float top, float bottom);

    // The build popup: the Adjust popup's frame, saying what the open
    // project's build is doing — its title, "Compiling 12 of 35 files" and a
    // bar, or the link after them. It comes up on its own once a build has
    // been at its work (ProjectBuilder::IsWorking: compiling, linking, or the
    // project's own build command) for kBuildPopupDelay, so a project whose
    // module is kept never shows it, however long finding the compiler and
    // hashing take, and it goes when the build ends. Cancel leaves the project for Home,
    // which stops the build; Escape only puts the popup away for the rest of
    // that build, and the top bar's "Building 12/35..." says it instead. A
    // click outside it does nothing. The way out of the project and the
    // window stay the user's: Home is drawn again over the dim, and does what
    // Cancel does; the window's own buttons are in a layer above it, and the
    // bar's empty part still drags the window.
    void UpdateBuildPopup();
    void DrawBuildPopup(int win_w, int win_h);
    // The top bar's Home button where the bar last placed it, which the bar
    // draws and the build popup draws again over its dim. Whether it was
    // clicked; the hover goes to `outHovered`.
    bool DrawHomeButton(bool* outHovered);
    float homeButtonX = 0.0f;
    float homeButtonY = 0.0f;
    float homeButtonWidth = 0.0f;
    float homeButtonHeight = 0.0f;

    // The Export popup, opened by the Export button: the build popup's frame,
    // its dim a button as the Adjust popup's is, the project's title, and
    // macOS and Windows as two buttons with what each makes under it. A platform
    // this editor cannot export for is dimmed, takes no click, and says why
    // under it (EditorUIExportScene::PlatformUnavailability). A choice closes
    // it and calls StartExport, as export_project does; Cancel, Escape or a
    // click outside closes it without exporting.
    void DrawExportPopup(int win_w, int win_h);

    // The editor's keys, each a binding to a command (editor-commands.md): Cmd+Z
    // and Cmd+Shift+Z for the history (Ctrl on Windows, where Ctrl+Y is redo
    // too), W, E and R for what the gizmo's handles do, F to frame the
    // selection, Cmd+B to build. Read here rather than in a global handler
    // because this is the only scene where anything is authored, and refused
    // outright while a text field has focus, where the keys are the field's.
    // While a popup is up, `mayRun` is false: the keys are only followed, so a
    // key still held as the popup closes — the Cmd+K that closed the palette —
    // does not count as a new press the frame after.
    void ReadEditorShortcuts(bool mayRun = true);

    // The editor's commands, registered when the scene is made
    // (EditorUIProjectSceneCommands.cpp), and the `editor` part of get_state.
    void RegisterCommands();
    // The modelling pipeline's commands (modelling-pipeline.md M2,
    // EditorUIProjectSceneModelling.cpp), registered through RegisterCommands'
    // own `add`, so they leave with the rest.
    using AddCommand = std::function<void(const CommandSpec&, CommandRegistry::Handler, CommandRegistry::Availability)>;
    void RegisterModellingCommands(const AddCommand& add);
    // The bindings below, and each command's shortcut label from them. A
    // binding to a command nobody registered stops a Debug build at boot.
    void BindKeys();
    // Empty when a project is open in the editor; otherwise why a command
    // that needs one cannot run.
    std::string ProjectUnavailability() const;

    // One key, or chord, and the command it runs. The arguments are JSON
    // text, parsed when the key is pressed.
    struct KeyBinding
    {
        enum class Shift
        {
            Any,
            Held,
            NotHeld
        };
        int key = 0;
        // With the chord key: Command on macOS, Control elsewhere. A binding
        // without it does not fire while it is held.
        bool needsChordKey = false;
        // With Alt (Option on a Mac). A binding without it ignores it.
        bool needsAltKey = false;
        Shift shift = Shift::Any;
        std::string command;
        std::string argumentsJson;
        // As every listing shows it: "W", "Cmd+Shift+Z".
        std::string label;
        // The map's key (M): not while the game is being played, whose key
        // it is then.
        bool isFlowKey = false;
    };
    // A command waiting on something that takes its time (editor-commands.md
    // D2): its reply is kept and given by UpdatePendingCommands.
    struct PendingCommand
    {
        enum class Waits
        {
            // The Architect's turn is still being written.
            ArchitectWriting,
            // It ended this frame; the next one hands its files to the build,
            // if it changed any (AIService::ProcessRequests).
            ArchitectHandingOver,
            // A build: the one the command asked for, or the turn's.
            Build,
            // An export: the one numbered exportRun (EditorUIExportScene::Outcome).
            Export,
            // A run of an export (ExportRunner, drive-exports.md M2), numbered
            // exportRun: until its player listens, or until it has exited.
            ExportRunListening,
            ExportRunExited
        };
        Waits waits = Waits::Build;
        int exportRun = 0;
        // When the command began, for a wait with a limit of its own.
        std::chrono::steady_clock::time_point startedAt = std::chrono::steady_clock::now();
        CommandReply reply;
        // What it was for — "build", "trust", "open", "new", "architect" —
        // which is what the answer says.
        std::string purpose;
        // collectedBuildCount when the command began: a higher one since is a
        // module that came in for it.
        size_t collectedBuildsAtStart = 0;
        // stoppedBuildCount then: a higher one since is the build stopped
        // (stop_build) under it.
        size_t stoppedBuildsAtStart = 0;
        // What the Architect said, once it has.
        std::string architectReply;
    };
    std::vector<PendingCommand> pendingCommands;

    // Work a thread hands back to the main thread, run at the top of
    // UpdatePendingCommands: the modelling commands' place_model, whose
    // pipeline runs on a thread of its own and whose object is made on this
    // one (modelling-pipeline.md M2 c). Shared, so a thread that outlives the
    // scene hands its work to a list nobody runs, never to a scene that is gone.
    struct MainThreadWork
    {
        std::mutex lock;
        std::vector<std::function<void()>> waiting;
    };
    std::shared_ptr<MainThreadWork> mainThreadWork = std::make_shared<MainThreadWork>();

    // Answers `reply` once the build the builder is on is over, or at once
    // when it is on none.
    void WaitForBuild(CommandReply reply, const std::string& purpose, const std::string& architectReply = "");
    // Whether that build is over, and if so, gives the answer.
    bool AnswerIfBuildIsOver(PendingCommand& pending);
    // Whether a run_export or stop_export can answer yet, and if so, answers.
    bool AnswerIfExportRunIsReady(PendingCommand& pending);

    // Opening a project for a command, as Home's row or New Project does:
    // stops a run, puts the project's game in the viewport and shows the
    // editor (EditorUIHomeScene::EnterProject).
    void EnterOpenedProject();

    // The modules CollectProjectBuild took, counted, and the last one: how a
    // waiting command learns that its build came in, and how it went.
    size_t collectedBuildCount = 0;
    // The builds stop_build stopped, counted.
    size_t stoppedBuildCount = 0;
    double lastCollectedSeconds = 0.0;
    bool lastCollectedWasCached = false;
    bool lastCollectedOpened = false;

    // What the editor's own actions took, in milliseconds (editor-performance.md
    // M0 f): told in their answers and the log, the last of each kept for
    // get_state's editor.timing; -1 until one is done.
    struct ActionTiming
    {
        // An open_project or new_project: from when it was asked to its game
        // in, to the first frame the project's screen was drawn with it, and
        // to every mesh and texture it asked for in (AssetService).
        std::chrono::steady_clock::time_point openAskedAt;
        bool isOpenTimed = false;
        bool awaitsFirstPicture = false;
        bool awaitsAssets = false;
        double openToLoaded = -1.0;
        double openToFirstPicture = -1.0;
        double openToAssets = -1.0;
        double play = -1.0;
        double stop = -1.0;
        double goHome = -1.0;
        // An edit's save (PersistAuthoredScene), and how many were made.
        double save = -1.0;
        long long saves = 0;
    };
    ActionTiming actionTiming;
    // Notes the first picture and the assets of an open, once a frame.
    void UpdateOpenTiming();

    std::vector<KeyBinding> keyBindings;
    // Whether each binding was down last frame: a binding fires once per press.
    std::vector<bool> wasKeyBindingDown;
    // What RegisterCommands registered, for the destructor to take back out.
    std::vector<std::string> registeredCommands;

    // Cmd+B (Ctrl+B on Windows): builds the active project again — by the editor, or by the
    // manifest's own `build` — and swaps the rebuilt game in once it is ready
    // (CollectProjectBuild). A project whose module the engine carries has
    // nothing to build.
    void RebuildProject();

    // Each frame: a module the builder finished for the active project
    // replaces what the viewport holds — the UnbuiltGame of a first build,
    // which is activated over like a project being opened, or the game it is
    // a rebuild of, which is reloaded in place (GameHost::Reload) so the
    // camera and the selection stay where they were.
    void CollectProjectBuild();
    void UndoAuthoringEdit();
    void RedoAuthoringEdit();

    // An edit session is a field holding focus — later, a gizmo being dragged —
    // so that typing "1", "2", "5" into one field is one step to undo rather
    // than three. Opened when focus arrives, closed when it leaves or the
    // selection changes under it.
    void CloseEditSession();

    // Push one step, and write the scene out. Persisting here rather than on the
    // way Home is what makes an edit survive a crash or a quit, and what puts it
    // in front of the AI before its next turn. Not while a run is on: Stop puts
    // back the scene Play found, so an edit made during a run is the world's
    // for as long as the run lasts and never the project's.
    void CommitTransformEdit(const std::string& objectName, const ObjectTransform& before, const ObjectTransform& after);
    void PersistAuthoredScene();

    // A transform set at once, as a command sets one: written to the object,
    // and what the game made of it one step, as a typed field's edit is. False
    // when the game has no such object; `outLanded` is what it now says, in
    // the world. `isLocal` reads and writes `wanted` as the object's own
    // Transform, in its parent's space; the step is kept in the world's either
    // way.
    bool CommitTransformChange(const std::string& objectName, const ObjectTransform& wanted,
                               ObjectTransform& outLanded, bool isLocal = false);

    // A component step made at once — a switch, a choice, Add, Remove, or a
    // command's edit: `change` is applied to the game, and whatever it changed
    // of the object's components is one step. False when nothing changed.
    bool CommitComponentChange(const std::string& objectName, const std::function<void(IGame&)>& change);

    // The scene's sky as "#RRGGBB", or "" for none: written, and the scene
    // saved, as the Adjust popup's Default does. False when the game has no
    // sky or refused the colour.
    bool SetSkyColor(const std::string& color);
    // How the scene is lit, "raster" or "pathTraced" (path-tracing.md D3):
    // written and the scene saved, as SetSkyColor does; true as well when it
    // was lit that way already. False when the game has no such setting.
    bool SetLighting(const std::string& lighting);
    // The scene's sky, "color" or "physical" (photoreal.md M2a), and the EV100
    // a physical one is seen at: written and the scene saved, as SetLighting
    // does; true as well when it was so already. False when the game has no
    // such setting, or refused the value.
    bool SetSkyModel(const std::string& model);
    bool SetExposureValue(float ev100);
    // Writes any of the camera's fields (autoExposure, exposureCompensation,
    // toneMapping, bloom: photoreal.md M2b) and saves the scene; false when
    // the game has no such fields or refused one.
    bool SetCameraFields(const std::vector<ComponentField>& fields);
    // Reads the environment's field `name` into `outField`; false for none.
    bool ReadEnvironmentField(const std::string& name, ComponentField& outField) const;
    // What the Sky color swatch and the show_sky_color_picker command do:
    // open the Adjust popup if it is not, and the picker card beside the
    // swatch, on the sky as it is (the scene background while it has none).
    // False when the game has no sky to set.
    bool OpenSkyColorPicker();

    // A command that edits closes the edit a field is holding open first, so
    // its step and the field's are two steps in the order they were made.
    void CloseOpenEditSessions();

    // The selection's components below its transform, one section each, with
    // their fields and a Remove on each
    // (components.md D5). Returns the Y just past what it drew.
    float DrawComponentSections(IGame* activeGame, const std::string& selectedObject, int offsetX, int width,
                                float cursorY);

    // The kinds Add Component offers, while it is open: a card of its own
    // over everything — not inside the Inspector, so neither its scroll nor
    // its clip holds it — under the button where the window has room for
    // it, and over the button where it has not.
    void DrawAddComponentMenu(int win_h);

    // What a right click on a Hierarchy row opens at the pointer: what can be
    // done to that object, a card of its own over everything, as Add
    // Component's kinds are. Its Delete does what the Delete key does.
    void DrawObjectMenu(int win_w, int win_h);

    // A component edit is a step like a transform edit: typing into one of its
    // fields is a session, opened when focus arrives and closed when it leaves,
    // and a switch, a choice, an Add or a Remove is a step of its own.
    void CloseComponentSession();
    void CommitComponentEdit(const std::string& objectName, const std::vector<ObjectComponent>& before,
                             const std::vector<ObjectComponent>& after);

    // Makes an object's components what `components` lists: the ones it does
    // not list taken away, the ones it lacks added, and every one written. How
    // an undo or a redo of a component edit is played back.
    void ApplyComponents(const std::string& objectName, const std::vector<ObjectComponent>& components);

    // The inspector's title is the selection's name, and a click on it edits
    // it: Return or a click elsewhere renames the object, as one undo step.
    // The game decides whether a name is free (IGame::RenameObject); one it
    // refuses, or an empty one, leaves the object as it was. The rect is the
    // field's; the name sits Theme::TextInset inside it.
    void DrawObjectName(IGame* activeGame, const std::string& selectedObject, float fieldX, float fieldY,
                        float fieldWidth, float fieldHeight, float nameScale);
    // False when nothing was renamed: an empty name, the same one, or one the
    // game refused.
    bool CommitRename(const std::string& objectName, const std::string& typedName);
    // Renames and keeps the selection and the inspector on the object, for a
    // commit, an undo and a redo alike. False when the game refused.
    bool ApplyRename(const std::string& fromName, const std::string& toName);

    // Deletes an object, as the Delete key does: one step, which an undo takes
    // back by putting the same object where it stood, selected. False when the
    // game keeps the object (IGame::CanDeleteObject) or refused.
    bool CommitDeletion(const std::string& objectName);
    // Deletes and lets go of the selection and the inspector, for a commit and
    // a redo alike. False when the game refused.
    bool ApplyDeletion(const std::string& objectName, std::string& outRestore);

    // Makes an object from one in scene.json's shape (IGame::CreateObject), or
    // copies one (IGame::DuplicateObject), as create_object, duplicate_object,
    // Cmd+D and the Hierarchy menu do: one step, which an undo takes back by
    // deleting what was made, saved, and selected. False, with why in
    // `outProblem`, when the game made nothing; `outName` is the name it got.
    bool CommitCreation(const std::string& objectJson, std::string& outName, std::string& outProblem);
    bool CommitDuplication(const std::string& objectName, std::string& outName, std::string& outProblem);
    // The step both of them push, once the object stands.
    void RecordCreation(const std::string& madeName);

    // Makes an object a child of `parent`, or a root for an empty one, keeping
    // where it is in the world, as set_parent and a Hierarchy row dropped on
    // another do: one step. False, with why, when the game refused or the
    // parent is the one it has.
    bool CommitReparent(const std::string& objectName, const std::string& parent, std::string& outProblem);
    // Sets the parent and then the object's own Transform under it, for an
    // undo and a redo.
    void ApplyReparent(const std::string& objectName, const std::string& parent, const ObjectTransform& local);

    // What create_object and the Hierarchy menu make from nothing: an empty
    // object, a cube, a sphere, a camera, a text and a sprite, each as
    // scene.json writes one, named after itself ("Cube").
    static std::vector<std::string> ObjectPresets();
    static std::string PresetObjectJson(const std::string& preset);

    // The rectangle the hosted game was last drawn into. Carried from the 3D
    // pass to the HUD pass, which happens later in the same function so that the
    // HUD lands on top of the panel mask.
    GameViewport gameViewport;

    // The frame rate the Game view's corner says, and when it was last
    // written (DrawGameFramesPerSecond).
    std::string framesPerSecondText;
    std::chrono::steady_clock::time_point framesPerSecondWritten;
    // What the strip under the Game view says for a while after a
    // screenshot is saved (SaveGameScreenshot), and until when.
    std::string savedScreenshotText;
    std::chrono::steady_clock::time_point savedScreenshotShownUntil;

    // The chat column is parked for now: the viewport takes the whole window and
    // the project title moved into the top bar. Flip this back on to restore it.
    bool isChatPanelVisible = false;

    // THE MODELLING PANEL (modelling-pipeline.md M4, D7; drawn in
    // EditorUIProjectSceneModelling.cpp): the modelling pipeline's objects and
    // steps in the Scene view's right column, where the Hierarchy and the
    // Inspector are while it is shut. Its readings are the pipeline's own
    // (`pipeline.py list --json`, `detail <name> --json`), run on
    // threads of their own every few seconds while it is open and copied here
    // on the main thread when one lands; a thread outlives nothing of the
    // scene's but the shared readings it writes.
    struct ModellingReadings;
    // The pictures being read on threads, shared with them as the readings
    // are (EditorUIProjectSceneModellingPictures.cpp).
    struct ModellingPictureLoads;
    struct ModellingPanel
    {
        bool isOpen = false;
        // The project the readings are of: another project opened starts them
        // anew.
        std::string project;
        // The Modelling node it shows (project-flow.md D18): "" the project's
        // first, else one of modelling.json's "nodes", each with its own
        // objects; another chosen starts the readings anew, as another
        // project does. Every pipeline command a node is not given for runs
        // in this one.
        std::string node;
        std::string chosenObject;
        std::string chosenStep;
        float detailScroll = 0.0f;
        // The chosen object's card laid out: its lines, dots and step pills,
        // each from the card's content top, made again only when what they
        // say or the card's width changes (wrapping forty lines of log every
        // frame cost five milliseconds); and how tall they stand.
        struct Line
        {
            enum class Kind
            {
                Text,
                Dot,
                Step,
                // One of the step's pictures, at the card's width (M4 b).
                Picture,
                // A filled rectangle: a code block's ground, a table's rule, a
                // list's bullet.
                Fill,
                // A small button: the grid's, the review's modes, a picture
                // opened over the viewport (its action show_modelling_panel's
                // arguments), or the user's press on the pipeline (M4 c: run,
                // approve, pick, note, a form's).
                Button,
                // A field the user types into: the words with an approval, a
                // note, a form's name, title, size and budget. Its action names
                // the field, and the press Enter makes.
                Input
            };
            // What lies over a picture: the sheet's centimetres, a set's parts'
            // boxes, or the review's sheet and model wiped or blended.
            enum class Overlay
            {
                None,
                Grid,
                Cuts,
                Wipe
            };
            struct Cut
            {
                std::string name;
                glm::vec4 box = glm::vec4(0.0f);
                bool isStrong = false;
            };
            Kind kind = Kind::Text;
            std::string text;
            float x = 0.0f;
            float y = 0.0f;
            float width = 0.0f;
            float height = 0.0f;
            float scale = 0.0f;
            glm::vec4 color = glm::vec4(1.0f);
            std::string condition;
            // A Picture's file: its full path, its path as the object lists it
            // (which show_modelling_panel's picture names), the version the
            // object reads (its time), and its size in pixels (a review's half).
            std::string picturePath;
            std::string pictureRelative;
            std::string pictureVersion;
            int pictureWidth = 0;
            int pictureHeight = 0;
            Overlay overlay = Overlay::None;
            std::vector<Cut> cuts;
            // A Button's: what show_modelling_panel is given when it is pressed.
            nlohmann::json action;
            float radius = 0.0f;
        };
        // A picture as a texture of the editor's, read on a thread and made at
        // most so many pixels on its long side; let go when it has not been
        // drawn for a while.
        struct Picture
        {
            unsigned int texture = 0;
            int width = 0;
            int height = 0;
            size_t bytes = 0;
            bool isQueued = true;
            bool isLoading = false;
            std::string problem;
            double loadSeconds = 0.0;
            std::string path;
            int crop = 0;
            int maxSide = 0;
            std::chrono::steady_clock::time_point lastDrawn;
        };
        std::map<std::string, Picture> pictures;
        std::shared_ptr<ModellingPictureLoads> pictureLoads;
        // Each picture's size from its header, and each text file's words,
        // by path and version: read when the card is laid out.
        std::map<std::string, std::pair<int, int>> pictureSizes;
        std::map<std::string, std::string> texts;
        // How the pictures are shown: the sheet's grid, the review's mode and
        // where its wipe stands, and the picture opened over the viewport.
        bool showsGrid = true;
        std::string reviewMode = "wipe";
        float wipeAt = 0.5f;
        bool isDraggingWipe = false;
        bool hasOpenPicture = false;
        Line openPicture;
        // The sheet's grid (pipeline.py grid), read on a thread for the object
        // and sheet the card shows.
        std::string gridWanted;
        std::string gridKey;
        nlohmann::json grid;
        std::string gridProblem;
        int gridSeen = 0;
        // The pointer this frame, for the card's pictures and buttons.
        bool isLeftDown = false;
        bool isLeftPressed = false;
        // The card's rounded clip while its lines are drawn, to put back after
        // a wipe clips a picture; none over the viewport.
        bool hasCardClip = false;
        glm::vec4 cardClip = glm::vec4(0.0f);
        float cardClipRadius = 0.0f;
        // The user's presses (M4 c): each through the same function as its
        // command (approve_model_step, note_model_step, run_model_step,
        // new_model, new_model_part), answered on a thread; the newest kept,
        // to show a run's state and a refusal.
        struct Press
        {
            std::string object;
            std::string step;
            std::string kind;
            CommandReply reply;
            std::chrono::steady_clock::time_point started;
            double seconds = 0.0;
            bool isSeen = false;
            // Where a place press puts the model, beside the one shown.
            bool hasPlace = false;
            glm::vec3 placedAt = glm::vec3(0.0f);
        };
        std::vector<Press> presses;
        // Why the last press did nothing, until the next succeeds or another
        // step is shown.
        std::string pressProblem;
        int pressVersion = 0;
        // What the user types: the words with an approval or a pick, and a
        // note of what to mend.
        std::string wordsField;
        std::string noteField;
        // A new object, or a part of a set dragged on its look, being made:
        // its form replaces the chosen object's card until made or cancelled.
        enum class Form
        {
            None,
            Object,
            Part
        };
        Form form = Form::None;
        std::string formSet;
        std::string formPicture;
        glm::vec4 formCut = glm::vec4(0.0f);
        std::string formName;
        std::string formTitle;
        std::string formLong;
        std::string formDeep;
        std::string formHigh;
        std::string formBudget = "3000";
        // A box being dragged over a set's look, in the look's pixels.
        bool isDraggingCut = false;
        bool isCutInOpenPicture = false;
        std::string cutPicture;
        glm::vec2 cutStart = glm::vec2(0.0f);
        glm::vec2 cutNow = glm::vec2(0.0f);
        glm::vec2 cutStartPointer = glm::vec2(0.0f);
        // The model the chosen build, bake or place step shows in the Scene
        // view (M4 d), by view_model: its file and version, or empty when
        // none is; the object it was shown for, whose first showing frames
        // the camera; and why the last showing did nothing.
        std::string viewedKey;
        std::string viewedObject;
        std::string viewProblem;
        CommandReply viewReply;
        bool isViewAsked = false;
        // The step card's width as last drawn, in points.
        float drawnPanelWidth = 0.0f;
        std::vector<Line> detailLines;
        std::string detailLayoutKey;
        // Counts readings of the chosen object that said something new: one
        // that reads as the last did lays nothing out again.
        int detailVersion = 0;
        // How many times it was laid out, for get_state.
        int detailLayouts = 0;
        float detailContentHeight = 0.0f;
        // Escape, as last read: it shuts a picture opened over the middle (M5
        // b), and else goes up a level (M6 a).
        bool wasEscapeDown = false;
        // What it drew last frame, for get_state: the objects' map's
        // rectangle, nodes (each object's rectangle, group, state and word),
        // its heading's words, + New, Assets and edges, and the texts it cut
        // (M6 a); the step map's and the step's card's rectangles (M6 c),
        // each step node's step, rectangle, state and word, each edge's
        // colour, and the texts the step map shortened.
        glm::vec4 objectsMapRect = glm::vec4(0.0f);
        nlohmann::json objectsNodes = nlohmann::json::array();
        nlohmann::json objectsExtras = nlohmann::json::object();
        int objectsShortened = 0;
        // Whether the objects' map drew its ground under the top bar this
        // frame (D47), so the bar leaves out its band; the bar reads it and
        // puts it back to false.
        bool isGroundUnderBar = false;
        glm::vec4 mapRect = glm::vec4(0.0f);
        glm::vec4 stepCardRect = glm::vec4(0.0f);
        nlohmann::json mapCards = nlohmann::json::array();
        nlohmann::json mapEdges = nlohmann::json::array();
        // A part's "part of" link (M5 d).
        nlohmann::json mapPartOf = nlohmann::json::object();
        // The step card's buttons and the picture a box is dragged over, as
        // drawn last frame (window points), for get_state (G88 a, M6 c).
        nlohmann::json cardShown = nlohmann::json::array();
        int mapShortened = 0;
        // The model stage (M5 c): the Scene view drawn at the step card's top
        // for a step with a model on view, or over the map, in its place,
        // while it is laid over the map; Escape or its button puts it back.
        // Its rectangle and its button's as last drawn, empty when it was
        // not.
        bool isStageLaidOver = false;
        // Whether the chosen step's card is open (project-flow.md M6 b, c): an
        // object opens on its step map across the window, a step's click
        // opens its card beside its node, and Escape, a click on the step
        // again or outside the card, or step "" shut it. Its model stage
        // stands only while it is open. The card's head and its object's log
        // unfolded (M6 c), as last drawn.
        bool isStepCardOpen = false;
        bool isLogShown = false;
        glm::vec4 cardHeadRect = glm::vec4(0.0f);
        glm::vec4 cardEscapeRect = glm::vec4(0.0f);
        glm::vec4 cardDetailRect = glm::vec4(0.0f);
        std::string cardAnchor;
        // Where a picture opened over the map is drawn, beside the card.
        glm::vec4 pictureAreaRect = glm::vec4(0.0f);
        glm::vec4 stageRect = glm::vec4(0.0f);
        glm::vec4 stageButtonRect = glm::vec4(0.0f);
        // Its width, dragged by its left edge; 0 is its default. The
        // panel's before M5; kept for get_state.
        float width = 0.0f;
        bool isDraggingEdge = false;
        float dragStartX = 0.0f;
        float dragStartWidth = 0.0f;
        bool wasLeftDown = false;
        std::shared_ptr<ModellingReadings> readings;
        // The main thread's copies of the latest readings.
        nlohmann::json objects = nlohmann::json::array();
        // Where the user put the objects' map's boxes (objects-map.json,
        // combined-modelling.md D45), as the list tells them.
        nlohmann::json objectsPlaces = nlohmann::json::object();
        bool hasList = false;
        std::string listProblem;
        double listSeconds = 0.0;
        std::chrono::steady_clock::time_point listReadAt;
        nlohmann::json detail;
        bool hasDetail = false;
        std::string detailProblem;
        double detailSeconds = 0.0;
        std::chrono::steady_clock::time_point detailReadAt;
        int listSeen = 0;
        int detailSeen = 0;
        std::chrono::steady_clock::time_point listStarted;
        std::chrono::steady_clock::time_point detailStarted;
        // Each object's model as it is now, drawn by the engine for its node
        // on the objects' map (modelling-pipeline.md M6), by object: the
        // model's version the picture is of, the picture once it is made,
        // and whether that version could not be drawn, which is not tried
        // again until the model changes.
        struct Render
        {
            std::string version;
            std::string picture;
            bool isChecked = false;
            bool isMade = false;
            bool hasFailed = false;
        };
        std::map<std::string, Render> renders;
        std::chrono::steady_clock::time_point lastRenderAt;
        int rendersDrawn = 0;
        double lastRenderMilliseconds = 0.0;
        std::string lastRenderProblem;
        // What it drew last frame, for get_state: the objects' map's nodes in
        // view and the CPU its drawing took over the last frames.
        size_t drawnRows = 0;
        std::vector<double> drawMilliseconds;
        size_t drawMillisecondsNext = 0;

        // THE BUILD'S GRAPH (combined-modelling.md G3, D15; drawn in
        // EditorUIProjectSceneModellingGraph.cpp): the chosen object's
        // recipe.json as boxes and wires across the window, in the step map's
        // place, read only. Its reading is `pipeline.py recipe <object>
        // --json`, every five seconds while it is shown, on a thread as the
        // detail is. The groups shown open, by their node's id, and the node
        // whose card is open ("" none).
        bool isGraphShown = false;
        // The graph asked for before the object's detail was read: shown
        // once it is read and names a recipe, let go when it names none.
        bool isGraphAsked = false;
        nlohmann::json graph;
        bool hasGraph = false;
        std::string graphProblem;
        double graphSeconds = 0.0;
        int graphSeen = 0;
        int graphVersion = 0;
        std::chrono::steady_clock::time_point graphReadAt;
        std::chrono::steady_clock::time_point graphStarted;
        std::vector<std::string> openGroups;
        // A set's part entered from the set's graph (combined-modelling.md
        // D42): the part, the set it was entered from, and how the set's
        // graph was zoomed and moved, put back when Escape leaves the part;
        // and the last press on a part's box, whose second one soon after
        // enters it.
        std::string enteredPart;
        std::string enteredFromSet;
        float enteredZoom = 1.0f;
        float enteredPan = 0.0f;
        float enteredScroll = 0.0f;
        bool isEnteredViewKept = false;
        std::string lastPressedPart;
        std::chrono::steady_clock::time_point lastPressedPartAt;
        // A set's part shown open (combined-modelling.md D38; its node is
        // among openGroups): the nodes of its own recipe stand as its own
        // map lays them, that map's corner this far from the part's box's,
        // in the map's units, kept while the part is open; where that corner
        // stood last frame, which a drag there is reckoned from; and the
        // reading that was asked again for an open part's recipe it lacked.
        std::map<std::string, glm::vec2> graphInnerOffsets;
        std::map<std::string, glm::vec2> graphInnerOrigins;
        int graphInsideAsked = -1;
        std::string graphCard;
        float graphScroll = 0.0f;
        float graphCardScroll = 0.0f;
        // The graph zoomed and moved (combined-modelling.md G5): how large it
        // is drawn over the size that fits its map (1), and how far its boxes
        // are moved across from standing in the map's middle (graphScroll is
        // down): as far as leaves a strip of them in the map (G8). The wheel
        // zooms about the pointer, a drag of the right or the middle button
        // begun on the map moves it (G11: the left button's draws the
        // rectangle that chooses nodes), and show_modelling_panel's graphZoom
        // and graphAt do both.
        // The map's grid, in its units (points at the boxes' own size):
        // every box's corner stands on it, laid out or put there by hand,
        // and every box is as wide as the widest, taken up to it (G7).
        static constexpr float GraphGrid = 16.0f;
        // The objects' map's cell (combined-modelling.md D48): the project
        // map's dots' spacing, which it draws (D46), so every box of it is
        // as wide and as tall as whole cells of the dots it stands on.
        static constexpr float ObjectsGrid = 22.0f;
        static constexpr float GraphZoomLeast = 0.4f;
        static constexpr float GraphZoomMost = 4.0f;
        static constexpr float GraphZoomStep = 1.25f;
        float graphZoom = 1.0f;
        float graphPan = 0.0f;
        bool isGraphDragged = false;
        glm::vec2 graphDragFrom = glm::vec2(0.0f);
        bool wasGraphPanDown = false;
        // A zoom or a place asked for, laid out by the next frame: the point
        // of the boxes (0 to 1 across and down them) that is to stand at a
        // point of the window, or at the map's middle wherever that is.
        bool hasGraphAnchor = false;
        bool isGraphAnchorAtMiddle = false;
        glm::vec2 graphAnchorOf = glm::vec2(0.5f);
        glm::vec2 graphAnchorAt = glm::vec2(0.0f);
        // Where the boxes' corner stood last frame, how large they were and
        // the map's area: what a zoom about a point is reckoned from.
        glm::vec2 graphOrigin = glm::vec2(0.0f);
        glm::vec2 graphContent = glm::vec2(0.0f);
        glm::vec4 graphArea = glm::vec4(0.0f);
        // Where the heading's words and the legend stood last frame (G9):
        // the map is drawn under both, to the card's edges, so each has the
        // card's colour behind it and the boxes under it take no pointer.
        glm::vec4 graphHeadingRect = glm::vec4(0.0f);
        glm::vec4 graphLegendRect = glm::vec4(0.0f);
        // The zoom's three buttons, at the card's bottom right (G10).
        glm::vec4 graphZoomRect = glm::vec4(0.0f);
        // Nodes put where the user wants them (combined-modelling.md G6). A
        // place is a box's corner in the map's units: points at the boxes'
        // own size, from where the laid-out graph's corner is. The reading
        // tells each node's ("at", kept in the object's recipe-map.json); a
        // move made here (move_graph_node, a box's drag let go) is laid over
        // it until the reading holds it: 0 while the pipeline writes it, 1
        // written, 2 refused, set by the command's thread.
        struct GraphMove
        {
            bool isAuto = false;
            glm::vec2 at = glm::vec2(0.0f);
            std::shared_ptr<std::atomic<int>> outcome;
            bool isReadAgain = false;
        };
        std::map<std::string, GraphMove> graphMoves;
        // A box held by the pointer: pressed, and dragged once the pointer
        // has gone a few points from the press; where the pointer was and
        // where the box stood then. Let go without a drag it is a click.
        std::string graphHeldBox;
        glm::vec2 graphHeldFrom = glm::vec2(0.0f);
        glm::vec2 graphHeldAt = glm::vec2(0.0f);
        bool isGraphBoxDragged = false;
        // Nodes chosen together (combined-modelling.md G11): by a rectangle
        // drawn on the map with the left button (the boxes it touches; with
        // Shift, added to those chosen before), a Shift click on a box, or
        // show_modelling_panel's graphSelected. The rectangle while it is
        // drawn: where it was begun, in the window and on the map (points
        // from the boxes' corner at scale 1, so it holds while the map is
        // zoomed or moved), wide once the pointer has gone a few points.
        // A press on a chosen box holds every chosen one, each where it
        // stood, and its drag moves them all.
        std::vector<std::string> graphSelected;
        bool isGraphBandDrawn = false;
        bool isGraphBandWide = false;
        bool isGraphBandAdding = false;
        glm::vec2 graphBandFrom = glm::vec2(0.0f);
        glm::vec2 graphBandFromOnMap = glm::vec2(0.0f);
        std::vector<std::string> graphBandBase;
        std::map<std::string, glm::vec2> graphHeldGroup;
        // What it drew last frame, for get_state: the map's and the card's
        // rectangles, each box with its ports, each wire, the heading's
        // buttons, the scale it was drawn at, and the texts it cut and the
        // boxes that overlap (both 0 when it reads whole).
        glm::vec4 graphRect = glm::vec4(0.0f);
        glm::vec4 graphCardRect = glm::vec4(0.0f);
        nlohmann::json graphBoxes = nlohmann::json::array();
        nlohmann::json graphWires = nlohmann::json::array();
        nlohmann::json graphExtras = nlohmann::json::object();
        int graphShortened = 0;
        int graphOverlaps = 0;
        float graphScale = 1.0f;
        // The node's card laid out: its lines from the card's content top,
        // made again only when the node, the reading or the width changes.
        struct GraphCardLine
        {
            std::string text;
            glm::vec4 color = glm::vec4(1.0f);
            float scale = 0.0f;
            float x = 0.0f;
            float y = 0.0f;
            float height = 0.0f;
        };
        std::vector<GraphCardLine> graphCardLines;
        std::string graphCardKey;
        float graphCardContent = 0.0f;
    };
    ModellingPanel modelling;
    // The build's graph (combined-modelling.md G3): drawn across the map's
    // place, its node's card beside the box it is of, and what get_state
    // says of both.
    // With isSteps, the chosen object's step map, drawn as its build's
    // graph is (combined-modelling.md D43): a box a step, from the detail.
    // The build's graph, the step map drawn as it is (D43) or the objects'
    // map drawn as it is (D45).
    void DrawModellingGraph(float x, float width, float top, float bottom, bool isSteps = false,
                            bool isObjects = false);
    nlohmann::json ModellingStepsGraph() const;
    nlohmann::json ModellingObjectsGraph();
    void ResetModellingGraphView();
    void DrawModellingGraphCard(float leftX, float rightX, float top, float bottom);
    nlohmann::json ModellingGraphState() const;
    // Whether the chosen object's build is a recipe, as its detail reads it:
    // the build step's node then opens the graph.
    bool ModellingObjectHasRecipe() const;
    bool isModellingButtonHovered = false;
    void SetModellingPanelShown(bool shown);
    // The Modelling node the workspace shows (D18): another starts its
    // readings anew, keeping only whether it is open and its width.
    void ShowModellingNode(const std::string& node);
    // The map's id of the node it shows: "modelling", or "modelling:<node>".
    std::string ModellingFlowNode() const;
    static bool IsModellingFlowNode(const std::string& id);
    static std::string ModellingNodeOf(const std::string& id);
    // The project's Modelling nodes and each one's objects (pipeline.py
    // nodes --objects), on the flow's worker: no Python is started for a
    // project whose modelling.json has no "nodes" (the first alone, its
    // objects the panel's list).
    static nlohmann::json ReadModellingNodes(const std::string& projectDirectory);
    // What a click on an object's node does: the object's card is read at
    // once, and shows its next step until another is clicked; "" goes back
    // to the objects' map.
    void ChooseModellingObject(const std::string& name);
    // Starts a reading that is due and takes in one that has landed. Every
    // frame, cheap when nothing is due.
    void UpdateModellingReadings();
    // The Modelling workspace (project-flow.md M5, M6, D13, D15): the
    // objects' map while no object is chosen; the chosen object's step map,
    // the chosen step's card beside its node (M6 c).
    void DrawModellingWorkspace(int win_w, int win_h, int topOffset);
    // What is being changed now, by a command or a press, and an object's word
    // with its colour and state (changing, failed, waiting, placed, next).
    std::vector<std::string> ModellingChangingNow() const;
    std::string ModellingObjectWord(const nlohmann::json& object, const std::vector<std::string>& changing,
                                    glm::vec4& color, std::string& state);
    // What an object of the pipeline's list is, as the map and the list say
    // it: a step on the user's word made and waiting, a step failed, a step
    // passed.
    static bool ModellingWaitsOnUser(const nlohmann::json& object);
    static bool ModellingHasFailedStep(const nlohmann::json& object);
    static bool ModellingHasPassed(const nlohmann::json& object, const std::string& name);
    // What the step's card holds, scrolling inside it; framed as a panel of
    // its own, or bare inside the card that draws its frame.
    void DrawModellingDetail(float x, float width, float top, float bottom, bool isFramed = true);
    void DrawModellingStage(const glm::vec4& rect);
    // The step's card (M6 c) over the map at card: a head with its title, the
    // object's and Esc, the model stage at its top when stage is not empty,
    // then what DrawModellingDetail holds.
    void DrawModellingCard(const glm::vec4& card, const glm::vec4& stage, const std::string& title,
                           const std::string& condition);
    // The chosen object's card laid out into modelling.detailLines, from the
    // card's left and its content's top.
    void LayOutModellingDetail(float textX, float textWidth);
    // What the step shown has to see (M4 b): its pictures, its brief or parts
    // as text, the measure's table; laid out from y on.
    void LayOutModellingStepView(const nlohmann::json& step, float textX, float textWidth, float& y);
    // A brief or a parts breakdown as text: headings, paragraphs, lists,
    // tables, code (the browser app's markdown).
    void LayOutModellingMarkdown(const std::string& text, float textX, float textWidth, float& y);
    // A picture's size in pixels (its header, read once a version), or 0 x 0.
    std::pair<int, int> ModellingPictureSize(const std::string& path, const std::string& version);
    const std::string& ModellingFileText(const std::string& path, const std::string& version);
    // The texture of a picture, asked for while it is drawn: read on a thread
    // the first time, null until it has been.
    const ModellingPanel::Picture* ModellingPictureFor(const std::string& path, const std::string& version, int crop,
                                                       int maxSide);
    // Takes in the pictures read since the last frame, starts the ones asked
    // for, and lets go of those not drawn for a while. Every frame.
    void UpdateModellingPictures();
    void ReleaseModellingPictures();
    void DrawModellingPicture(const ModellingPanel::Line& laid, float x, float y, float width, float height, int maxSide);
    // A picture of the pipeline shown small (project-flow.md M5 b): fitted
    // whole in the box over a plain fill, read on a worker at a size a little
    // over the box's; a review's model half alone when isReviewModel. Answers
    // whether it is drawn (a fill and nothing more while it is read).
    bool DrawModellingThumb(const std::string& path, const std::string& version, bool isReviewModel, float x, float y,
                            float width, float height);
    // The picture a step's card shows, of the chosen object's detail: its
    // path in full and from the worktree's root, its version, and whether it
    // is a review's model half; null when the step has none.
    nlohmann::json ModellingStepPicture(const nlohmann::json& step) const;
    void DrawModellingButtonLine(const ModellingPanel::Line& laid, float x, float y, bool isPointerOverCard);
    void DrawModellingInputLine(const ModellingPanel::Line& laid, float x, float y);
    // The user's press on a button of the panel (M4 c): run, approve, pick,
    // note, a form opened, made or cancelled. Each goes through the function
    // its command runs, as the user's own press.
    void PressModelling(const nlohmann::json& action);
    // Takes in the presses answered since the last frame. Every frame.
    void UpdateModellingPresses();
    // Shows the chosen build, bake or place step's model in the Scene view,
    // and takes it away when another step, object or a form is shown, the
    // panel shuts or the game runs (M4 d). Every frame, cheap.
    void UpdateModellingView();
    // Draws, a few frames apart, one object's model whose picture is not
    // made yet, while the objects' map is open and the game is not running
    // (M6). Every frame, cheap when none is due.
    void UpdateModellingRenders();
    // The picture of an object's model as it is now, for its node; empty
    // while there is none.
    std::string ModellingRenderFor(const std::string& object) const;
    // The model stage's scene, a grey floor under a plain sun and sky, written
    // where it is loaded from (D8): its folder, or empty with why.
    static std::string WriteModelStage(std::string& outProblem);
    // The Scene camera put on focus at distance, keeping its turn: the model
    // stage is a viewport of its own (M5 c), so focus stands in its middle.
    void FrameModellingCamera(const glm::vec3& focus, float distance);
    bool IsModellingObjectBusy(const std::string& object) const;
    std::string& ModellingField(const std::string& field);
    // The form's lines: a new object's, or a part's of the box dragged.
    void LayOutModellingForm(float textX, float textWidth);
    // The picture opened over the viewport, left of the panel.
    void DrawModellingOpenPicture(float left, float top, float right, float bottom);
    nlohmann::json ModellingPicturesState() const;
    // The top bar's cube, left of the gizmos: opens and shuts the panel, as
    // show_modelling_panel does. Answers its left edge.
    float DrawModellingButton(float endX, float buttonY, float buttonWidth, float buttonHeight);
    nlohmann::json ModellingPanelState() const;

    // One authored edit, as the two states Undo and Redo apply: two transforms,
    // or — for a component edit — the object's components before and after.
    // Named rather than handled, because every AI reply rebuilds the registry
    // and an entity id would not survive it.
    struct AuthoringEdit
    {
        std::string objectName;
        ObjectTransform before;
        ObjectTransform after;
        bool isComponentEdit = false;
        std::vector<ObjectComponent> componentsBefore;
        std::vector<ObjectComponent> componentsAfter;
        // A rename: objectName is the name before, renamedTo the one after.
        bool isRename = false;
        std::string renamedTo;
        // A delete: objectName is the object, restore what the game handed
        // back to make it again (IGame::DeleteObject), refreshed by each redo.
        bool isDeletion = false;
        std::string restore;
        // A made or copied object: objectName is what was made; an undo
        // deletes it and keeps its restore here, which a redo puts back.
        bool isCreation = false;
        // A new parent (scene-objects.md M1): the parents before and after,
        // empty for none, and in before and after the object's own Transform
        // under each, which undo and redo put back exactly.
        bool isReparent = false;
        std::string parentBefore;
        std::string parentAfter;
    };

    float hierarchyScroll = 0.0f;

    // The Hierarchy as a tree (scene-objects.md M1, M2). Every row with
    // children starts folded, as Unity's does; `expandedObjects` are the ones
    // opened, by name, and the selection's parents open by themselves. The
    // objects are read only when the game's ObjectsVersion moves (or every
    // frame from a game that has none), the rows built only when that or the
    // folding changes, and only the rows the card shows are drawn, so a list
    // of a thousand objects costs a frame what one of twenty does.
    struct HierarchyRow
    {
        std::string name;
        int depth = 0;
        bool hasChildren = false;
        bool isRunObject = false;
    };
    // Reads the game's objects again when its version moved, and the rows
    // again when the objects or the folding did.
    void RefreshHierarchy(IGame* activeGame);
    std::set<std::string> expandedObjects;
    const IGame* hierarchyGame = nullptr;
    unsigned long long hierarchyVersion = 0;
    bool areHierarchyRowsStale = true;
    std::vector<std::string> hierarchyObjects;
    std::vector<std::string> hierarchyRoots;
    std::map<std::string, std::vector<std::string>> hierarchyChildren;
    std::map<std::string, std::string> hierarchyParents;
    std::set<std::string> hierarchyRunObjects;
    std::vector<HierarchyRow> hierarchyRows;
    std::string hierarchyRevealedSelection;
    // Set when the selection changed, so the next frame scrolls its row into
    // the card, as Unity's Hierarchy follows a pick in the Scene view.
    bool shouldScrollToSelection = false;
    // What drawing the Hierarchy cost, in milliseconds of the CPU, over the
    // last 60 frames, and how many rows the last frame drew: get_state's
    // editor.hierarchy.
    std::vector<double> hierarchyMilliseconds;
    size_t hierarchyMillisecondsNext = 0;
    size_t hierarchyDrawnRows = 0;
    // A row being dragged onto another to make it that row's child (or below
    // every row to make it a root). A press on a row is a drag once the
    // pointer has gone four points from it.
    std::string hierarchyPressedObject;
    float hierarchyPressX = 0.0f;
    float hierarchyPressY = 0.0f;
    bool isHierarchyDragging = false;
    bool wasLeftDownForHierarchy = false;
    unsigned int chevronRightIcon = 0;
    unsigned int chevronDownIcon = 0;

    std::vector<AuthoringEdit> undoStack;
    std::vector<AuthoringEdit> redoStack;
    // Both stacks as Play found them. An edit made during a run starts from
    // where the run had moved things, so undoing it after Stop would write that
    // place into the scene; Stop puts these back instead.
    std::vector<AuthoringEdit> undoStackAtPlay;
    std::vector<AuthoringEdit> redoStackAtPlay;

    bool isEditSessionOpen = false;
    std::string editSessionObject;
    ObjectTransform editSessionStart;

    // The inspector's nine fields: position, rotation and scale, three each.
    // They are members rather than locals because BendGUI tracks focus by the
    // buffer's ADDRESS: a buffer rebuilt every frame would lose focus on the
    // first keystroke. Each is refreshed from the game while it is not being
    // typed into.
    static constexpr int kInspectorFieldCount = 9;

    // Each component, the Transform too, is drawn on a card of its own: a
    // rounded rect inset from the column's edges, its rows inset again inside it.
    // A component card sits Theme::CardPadding() in from the Inspector's
    // edges, as a Hierarchy row does from its card. A function, as every
    // length below that follows it is, because Home's settings popup can
    // change it while the editor runs.
    static float ComponentCardInset() { return Theme::CardPadding(); }
    // How far what a card holds — its header's name, its rows' labels, its
    // fields, the gizmo's mode buttons, Remove — sits from its edges, left,
    // right, top and bottom: as far as a Hierarchy row sits from its card's.
    static float ComponentCardRowInset() { return Theme::CardPadding(); }
    // A card's header row, and the boxes on it, which are centred in it: the
    // row starts high enough for those boxes to sit ComponentCardRowInset()
    // below the card's top, and every card's header starts there, so their
    // names are level whether or not a card has boxes on its header.
    // Every box on a component card is this tall: a field, a switch, a
    // choice, the gizmo's mode buttons. A small button, as Add Component and
    // the top bar's are.
    static float ComponentBoxHeight() { return Theme::HeightButtonSmall; }
    // As tall as the boxes on it, so nothing of the header is left under the
    // mode buttons: the gap to the first row is the rows' gap alone.
    static float ComponentHeaderHeight() { return ComponentBoxHeight(); }
    static float ComponentCardHeaderTop()
    {
        return ComponentCardRowInset() - ((ComponentHeaderHeight() - ComponentBoxHeight()) * 0.5f);
    }
    // A component card's corner, and the Add Component and Hierarchy
    // menus', which are drawn as cards: a button's, Theme::RadiusButton. It
    // does not follow the Inspector.
    static float ComponentCardRadius() { return Theme::RadiusButton; }
    // The corner of every box on a component card — a field, a switch, a
    // choice, the gizmo's mode buttons, Remove — of Add Component, of the
    // menus' items and of the object's name typed in place: a small
    // button's, Theme::RadiusButtonSmall, as every text field and every
    // Hierarchy row the editor draws, at a small button's height
    // (ComponentBoxHeight). They do not follow the card.
    static float ComponentBoxRadius() { return Theme::RadiusButtonSmall; }
    // A button on a card's header — the gizmo's modes, Remove — is a square
    // box, ComponentBoxHeight() each way and rounded by ComponentBoxRadius().
    static float ComponentHeaderButtonWidth() { return ComponentBoxHeight(); }
    static void DrawComponentCard(float cardX, float cardY, float cardWidth, float cardHeight);
    // A popup menu's card (Add Component's, a Hierarchy row's): a component
    // card lifted off what it covers by a soft shadow under it.
    static void DrawMenuCard(float cardX, float cardY, float cardWidth, float cardHeight);

    // The Hierarchy and the Inspector are cards on the side panel, inset from
    // its edges by Theme::WindowPadding(), over the scene, rounded by
    // Theme::RadiusPanel as the viewport's frame is, and Theme::PanelGap apart.
    // Text in all of them starts Theme::TextInset in from its own box: a
    // Hierarchy row's name from its row, a component card's from the card.
    // A card is drawn, then what is in it is clipped to its shape just inside
    // its border (BendGUI::BeginRoundedClip), so contents scrolled to an edge
    // follow the corners and leave the border showing; End lifts the clip.
    // Begin also records the card as covering the viewport under it.
    void BeginSidePanelCard(float cardX, float cardY, float cardWidth, float cardHeight);
    static void EndSidePanelCard();
    std::vector<GameHost::ViewportCover> sidePanelCards;
    // A card's header: its component's name. A click
    // anywhere in `clickWidth` from the card's left folds or unfolds it.
    // Folded is by component type, not by object: the inspector keeps its
    // shape as the selection changes, the way Unity's does.
    void DrawComponentHeader(const std::string& type, bool isCollapsed, float cardX, float cardTop, float clickWidth,
                             float headerY, float rowHeight);
    bool IsComponentCollapsed(const std::string& type) const;
    std::set<std::string> collapsedComponents;
    // A card's groups of rows (ComponentField::group, ground-layer-component.md
    // D9): its first group open and the rest folded until clicked, each
    // "<type>.<group>" here turned the other way from that.
    bool IsComponentGroupOpen(const ObjectComponent& component, const std::string& group) const;
    // The rows a card shows unfolded: a row per group and those of its open
    // groups, and every row that has no group.
    size_t ShownComponentRows(const ObjectComponent& component) const;
    std::set<std::string> turnedComponentGroups;
    std::string inspectorFields[kInspectorFieldCount];
    // The object those fields were last filled from, so a changed selection
    // refills them.
    std::string inspectorObject;

    // The title's field, a member for the reason the fields above are, and the
    // object it was focused on: a click on another object in the Hierarchy
    // both changes the selection and ends the edit, and the rename is the
    // first object's.
    std::string objectNameBuffer;
    std::string nameEditObject;
    bool wasNameFieldActive = false;

    // The component fields' buffers, keyed "Type.field". A map, because
    // BendGUI knows a field by its buffer's address and a map's nodes stay put
    // however many are added; a changed selection empties them rather than
    // erasing them, for the same reason.
    std::map<std::string, std::string> componentFieldBuffers;
    // The typed number the game last refused, by object, component and
    // field ("Desert.GroundLayer.dashMetres"), so a row held at it is not
    // written again every frame; empty once a write is taken.
    std::string refusedFieldKey;
    float refusedFieldNumber = 0.0f;
    bool isComponentSessionOpen = false;
    std::string componentSessionObject;
    std::vector<ObjectComponent> componentSessionStart;
    bool isAddComponentMenuOpen = false;
    // Whether the left button was down last frame, for the press that closes
    // the menu when it lands outside it.
    bool wasLeftDownForAddMenu = false;
    // Where Add Component was drawn this frame, in window points, and the
    // kinds it offers: what the popup of kinds is drawn from once the
    // Inspector's card is done. None while there is no Add Component.
    bool hasAddComponentAnchor = false;
    GameHost::ViewportCover addComponentAnchor;
    std::vector<std::string> addComponentTypes;
    // The Hierarchy's right-click menu: whether it is up, the object it is
    // about, and the point it opened at, in window points. The buttons as they
    // were last frame, for the presses that open and close it.
    bool isObjectMenuOpen = false;
    std::string objectMenuObject;
    float objectMenuX = 0.0f;
    float objectMenuY = 0.0f;
    bool wasRightDownForObjectMenu = false;
    bool wasLeftDownForObjectMenu = false;
    bool wasEscapeDownForObjectMenu = false;
    // Set by the press that opened it, which is no press outside it.
    bool isObjectMenuJustOpened = false;
    // The component whose Remove has had its first click, or empty.
    std::string armedRemoveType;

    // The details below the Hierarchy scroll once they outgrow it: the
    // offset, and how tall they were last frame.
    float detailsScroll = 0.0f;
    float detailsContentHeight = 0.0f;

    bool isRenamingTitle = false;
    std::string titleEditBuffer = "";

    bool isTitleHovered = false;

    bool isAdjustPopupOpen = false;

    // BendGUI's curve test card (project-flow.md M1 a, show_curve_test):
    // white curves on black over the project, drawn last; and every curve's
    // points, which the command answers so their pixels can be measured
    // (EditorUIProjectSceneCurveTest.cpp).
    bool isCurveTestShown = false;
    void DrawCurveTest();
    nlohmann::json CurveTestJson() const;

    // The project as a flow (project-flow.md, M1): its nodes (four on the
    // project's map, three on the Game's own since D16) and the
    // edges between them, worked out every frame from what the editor
    // already knows (D10), whether the map is shown and which node is in
    // front (show_flow, open_node, M), and the map drawn in place
    // of the viewport and the column while it is shown; get_state's `flow`
    // reads it (EditorUIProjectSceneFlow.cpp).
    struct ProjectFlow
    {
        struct Node
        {
            std::string id;
            std::string name;
            // ready, waiting (on the user), working or failed.
            std::string state = "ready";
            // The few words beside its state dot.
            std::string word;
            nlohmann::json facts = nlohmann::json::object();
            // Something runs there now, whatever its state says first (an
            // object being changed while another waits): its edges run.
            bool isBusy = false;
            // The map it stands on: "" the project's, "game" the Game's own
            // (D16, D17: Assets, Codes, Build and the Scene).
            std::string in;
        };
        struct Edge
        {
            std::string from;
            std::string to;
            std::string label;
            // Something is going along it now.
            bool runs = false;
            // What it carries waits on the user, or failed: drawn in that
            // node's colour.
            std::string state = "ready";
            // The map it is drawn on, as its nodes'.
            std::string in;
        };
        std::vector<Node> nodes;
        std::vector<Edge> edges;
        bool isShown = false;
        // The big node whose workspace fills the window when the map does
        // not (D6): game or modelling.
        std::string workspace = "game";
        // Where the Game workspace stands (D16): "map", its own map of
        // Assets, Codes, Build and the Scene, or "view", the viewport and its
        // column. The Game node opens its map, the Scene node the viewport.
        std::string gameLevel = "map";
        // A small node opened over the map or the workspace: build, export,
        // architect or assets; empty for none. Export and the Architect let
        // go when their popup and the chat close.
        std::string overlay;
        // The small node whose card is open beside it (M2 b): build, export
        // or assets; empty for none. While it is, the overlay is the same
        // node; Export's action gives the card up for today's popup.
        std::string card;
        // Where that card stood when last drawn, and its action's button, in
        // window points; zero while none is drawn.
        glm::vec4 cardRect = glm::vec4(0.0f);
        glm::vec4 cardAction = glm::vec4(0.0f);
        std::string cardActionLabel;
        // Escape held since the last frame, so one press closes one card.
        bool wasEscapeDown = false;
        // A workspace growing out of its node, or going back into it (M2 c):
        // the map is drawn under it until it ends. Each frame it drew is
        // kept, the last run's, for get_state to show it on its curve.
        struct Transition
        {
            struct Frame
            {
                double seconds = 0.0;
                float progress = 0.0f;
                float eased = 0.0f;
                glm::vec4 from = glm::vec4(0.0f);
                glm::vec4 to = glm::vec4(0.0f);
                glm::vec4 rect = glm::vec4(0.0f);
            };
            std::string node;
            // The map it grows out of or goes back into: "project" or
            // "game" (D16); and whether the card's picture grows into the
            // viewport, which it does only when the viewport is what opens
            // or closes.
            std::string map = "project";
            bool hasPicture = false;
            bool isOpening = true;
            bool isRunning = false;
            int run = 0;
            std::chrono::steady_clock::time_point startedAt;
            std::vector<Frame> frames;
            // The map's frames drawn when it ended: an opening's map is
            // drawn no more after it.
            int mapFramesAtEnd = 0;
        };
        Transition transition;
        // What is typed on the map's Architect card, and where its field
        // stood: Enter opens the chat with the words sent.
        std::string architectWords;
        glm::vec4 architectField = glm::vec4(0.0f);
        // Where each card stood when the map was last drawn, in window
        // points, by node, and what the drawing had to shorten to fit.
        std::map<std::string, glm::vec4> cards;
        // The Game's own map (D16) as it was last drawn: where it stood, its
        // cards, rings and edges, its heading's line, what it shortened,
        // and Escape held since the last frame.
        glm::vec4 gameMapRect = glm::vec4(0.0f);
        // Where the Game's map's heading ends: a small node's card opened on
        // that map goes no higher, so it never covers the summary's line.
        float gameMapHeadingBottom = 0.0f;
        std::map<std::string, glm::vec4> gameCards;
        std::map<std::string, std::string> gameDrawnRings;
        nlohmann::json gameDrawnEdges = nlohmann::json::array();
        std::string gameSummary;
        int gameWaiting = 0;
        int gameFailed = 0;
        int gameShortenedTexts = 0;
        int gameDrawnFrames = 0;
        bool wasGameMapEscapeDown = false;
        // What the last frame of the map drew of D5 (M3 a): each ringed
        // node's state, and each edge's colour and where its running dashes
        // stood, for get_state to show they move.
        std::map<std::string, std::string> drawnRings;
        nlohmann::json drawnEdges = nlohmann::json::array();
        // The bar's buttons when it was last drawn, in window points: "map"
        // (the way back) and each node's; and the workspace's name it shows.
        std::map<std::string, glm::vec4> barButtons;
        std::string barName;
        int overlappingCards = 0;
        int shortenedTexts = 0;
        int drawnFrames = 0;
        // The facts are worked out again only when what they are read from
        // changed (factsKey, ProjectFlowKey), while a node works, or a
        // second after they were (the times they say, the readings due),
        // not every frame (editor-performance.md M4 (3)); factsBuilt
        // counts how often, factsAsked how often they were asked for.
        std::string factsKey;
        bool hasFacts = false;
        bool isAnyNodeBusy = false;
        std::chrono::steady_clock::time_point factsBuiltAt;
        long long factsBuilt = 0;
        long long factsAsked = 0;
        static constexpr double FactsKeptSeconds = 1.0;
        // While a node works and no map is drawn: the tab strip's ring and
        // the bar's words, not a node's running count, read them.
        static constexpr double FactsKeptWorkingSeconds = 0.25;
        // The Game node's picture: the game drawn into the card now and then
        // (rather than every frame) and kept as a texture between, copied
        // there on the GPU through its framebuffer; a multisampled window is
        // resolved first through the second pair.
        unsigned int pictureTexture = 0;
        unsigned int pictureFramebuffer = 0;
        unsigned int resolveTexture = 0;
        unsigned int resolveFramebuffer = 0;
        int pictureWidth = 0;
        int pictureHeight = 0;
        std::chrono::steady_clock::time_point pictureTakenAt;
        int pictureTakes = 0;
        double pictureMilliseconds = 0.0;
        bool isPictureWanted = true;
        // The rectangle it was taken for, in points: a card of another size
        // (the project's Game, the Game's Scene) takes it again at once.
        glm::vec2 pictureRectSize = glm::vec2(0.0f);
        // How often it is taken while the map is shown: a running game's
        // every second, a stopped one's every five, for an edit an agent
        // made meanwhile.
        static constexpr double PictureEveryPlaying = 1.0;
        static constexpr double PictureEveryStopped = 5.0;
        // How many things wait on the user, and how many nodes failed, for
        // the map's heading.
        int waiting = 0;
        int failed = 0;
        std::string summary;
        // The manifest's "version", read again every few seconds rather than
        // every frame.
        std::string versionProject;
        std::string version;
        std::chrono::steady_clock::time_point versionReadAt;
        // The project's past exports (M4 a), read with the version, newest
        // last; and what changed since the last one began, looked for on a
        // worker every ChangeReadEvery seconds, stopping at the first file.
        nlohmann::json exportHistory = nlohmann::json::array();
        struct ChangeReading
        {
            std::mutex mutex;
            bool isDone = false;
            std::string file;
        };
        std::shared_ptr<ChangeReading> changeReading;
        std::chrono::steady_clock::time_point changeReadAt;
        // The export the last reading was against (its start), and what it
        // found: "" nothing.
        long long changeSince = 0;
        bool isChangeKnown = false;
        std::string changedFile;
        static constexpr double ChangeReadEvery = 10.0;
        // The project's assets/ folder counted by kind (M4 b), on a worker
        // every AssetsReadEvery seconds: what it found, and for which
        // project, null until the first reading is in.
        struct AssetsReading
        {
            std::mutex mutex;
            bool isDone = false;
            nlohmann::json counts;
            // src/ counted on the same thread (D17).
            nlohmann::json codeCounts;
            // The project's Modelling nodes and their objects (D18).
            nlohmann::json modellingNodes;
        };
        std::shared_ptr<AssetsReading> assetsReading;
        std::string assetsReadingProject;
        std::chrono::steady_clock::time_point assetsReadAt;
        std::string assetsProject;
        nlohmann::json assetCounts;
        nlohmann::json codeCounts;
        nlohmann::json modellingNodes;
        // A new Modelling node being named on the map (D18): its field shown
        // in the + Modelling card, what is typed, and why the last making
        // failed.
        bool isNamingModelling = false;
        std::string modellingName;
        std::string modellingNameProblem;
        bool isMakingModelling = false;
        bool wasNamingEscapeDown = false;
        // + Modelling's card and its field, as last drawn.
        glm::vec4 newModellingRect = glm::vec4(0.0f);
        glm::vec4 newModellingField = glm::vec4(0.0f);
        static constexpr double AssetsReadEvery = 10.0;
        // The game's run as the editor's frames saw it (M4 c): when it began,
        // how long it played (not held), its frames and its slowest; and the
        // last run that ended, kept for each project in the editor's
        // work/runs.json.
        struct RunMeasure
        {
            bool isMeasuring = false;
            long long startedAt = 0;
            std::chrono::steady_clock::time_point startedSteady;
            std::chrono::steady_clock::time_point lastFrame;
            double playedSeconds = 0.0;
            size_t frames = 0;
            double slowestMilliseconds = 0.0;
            // The project it began in, which a run ended by going Home is
            // kept for.
            std::string project;
        };
        RunMeasure run;
        nlohmann::json lastRun;
        std::string lastRunProject;
        // The project's own nodes (M4 d, D12), read from its manifest every
        // few seconds; a run node's command on a worker of its own, one at a
        // time a node; each node's last result, kept in the editor's
        // work/node-runs.json.
        struct OwnRun
        {
            std::mutex mutex;
            bool isDone = false;
            int exitCode = 0;
            // Why it did not run: its code not trusted, or not started.
            std::string refused;
            // The last lines it printed, and how many it printed.
            std::vector<std::string> lines;
            size_t lineCount = 0;
            std::atomic<bool> isStopAsked{false};
        };
        struct OwnNodeState
        {
            std::shared_ptr<OwnRun> running;
            long long startedAt = 0;
            std::chrono::steady_clock::time_point startedSteady;
            nlohmann::json last;
        };
        std::vector<ProjectNodes::Node> ownNodes;
        std::vector<std::string> ownProblems;
        std::string ownNodesProject;
        std::chrono::steady_clock::time_point ownNodesReadAt;
        std::map<std::string, OwnNodeState> ownStates;
        static constexpr size_t OwnLinesKept = 4;
    };
    ProjectFlow flow;
    static const std::vector<std::string>& FlowNodeIds();
    // The map's facts brought up to date: worked out again when due, or
    // whatever the case with isForced (a command, get_state).
    void UpdateProjectFlow(bool isForced = false);
    // What the facts are read from, cheaply, as one key: what changes it
    // changes them.
    std::string ProjectFlowKey() const;
    // Once a frame: the game's run measured, and its line kept when it ends.
    void MeasureGameRun();
    // A project's own node (M4 d): a run node's command started (or, with
    // isStop, asked to stop), an open node's file or address handed to the
    // system. False with the reason when it cannot.
    bool UseOwnNode(const std::string& id, bool isStop, std::string& outSaid);
    bool IsFlowNode(const std::string& id) const;
    nlohmann::json ProjectFlowState() const;
    // What a node's click, its key and open_node do: Game and Modelling take
    // the window, the others open over it (D6). The Game opens its own map,
    // and the Scene the viewport (D16); Assets, Codes and Build, opened from
    // the project's map, open the Game's map with their card.
    void OpenFlowNode(const std::string& node);
    // What open_node with open false does: the small node's card or the chat
    // closed; false for a workspace, which only the map takes the place of.
    bool CloseFlowNode(const std::string& node);
    // The small node's card beside its node (D6, M2 b): on the map beside its
    // card, in a workspace under its dot in the bar. In a layer of its own;
    // Escape or a press outside it closes it.
    void DrawFlowNodeCard(int win_w, int win_h);
    // The map's Architect line: Enter opens the chat with the words sent.
    void SendFlowArchitectWords();
    // A workspace grows out of its node on the map, or goes back into it
    // (M2 c), over Theme::WorkspaceOpeningSeconds on its curve; the map is
    // drawn under it meanwhile.
    void StartFlowTransition(const std::string& node, bool isOpening, const std::string& map, bool hasPicture);
    void DrawFlowTransition(int win_w, int win_h);
    // Whether the project's map is drawn this frame: shown, or under a
    // workspace growing out of it or going back into it.
    bool IsMapDrawn() const
    {
        return flow.isShown || (flow.transition.isRunning && flow.transition.map == "project");
    }
    // The Game's own map (D16): shown in the Game workspace in the
    // viewport's place, and drawn while the viewport grows out of its Scene
    // node or goes back into it.
    bool IsGameMapShown() const
    {
        return !flow.isShown && flow.workspace == "game" && flow.gameLevel == "map" && !modelling.isOpen;
    }
    bool IsGameMapDrawn() const
    {
        return !IsMapDrawn() &&
               (IsGameMapShown() || (flow.transition.isRunning && flow.transition.map == "game"));
    }
    // The Game's map across the window under the bar, in a card as
    // Modelling's objects' map is: its heading, Assets over Codes at the
    // left, Build in the middle, the Scene at the right with the game's
    // picture, and the edges (D17).
    void DrawGameMap(int win_w, int win_h, float top);
    // An edge of a map: a hairline curve from start to end with a dot at
    // each, its word over its middle, coloured and dashed by its state; kept
    // in `drawnEdges` for get_state.
    void DrawFlowEdge(const ProjectFlow::Edge& edge, glm::vec2 start, glm::vec2 end, bool isSoft,
                      nlohmann::json& drawnEdges);
    // The cards of the map drawn now, for what opens beside a node: the
    // project's, the Game's, or none.
    const std::map<std::string, glm::vec4>* ShownFlowCards() const;
    // Over the map a tab has no bar at all, band and card alike (the user,
    // 2026-12-09: "o halde band'ı da kaldırabiliriz"): its Home is the
    // shell's strip's, and what the bar said of the code the Build node
    // says, its trust question included. An editor with a window of its own
    // keeps the bar, for its Home and the band the window is dragged by.
    bool IsBarDropped() const
    {
        return IsMapDrawn() && IsUnderStrip();
    }
    // Where what is under the bar begins: the bar's card's bottom, or where
    // the card would have stood when the bar is dropped.
    float BarBottom() const
    {
        return IsBarDropped() ? TopBarCardTop() : TopBarCardBottom();
    }
    // A project opens on its map (D2).
    void ResetProjectFlow();
    // D9: a command that acts on the game, run while the map is shown, opens
    // the Game first (CommandRegistry::SetBeforeRun).
    void OpenWorkspaceFor(const CommandSpec& spec, const nlohmann::json& args);
    std::string FlowNodeInFront() const;
    void DrawProjectFlow(int win_w, int win_h);
    // Each node's card, at its rectangle; true when it was clicked anywhere
    // but on a button of its own.
    bool DrawFlowCard(const ProjectFlow::Node& node, const glm::vec4& rect);
    // + Modelling under the Modelling nodes (D18): a click names a new one
    // in its field, Enter makes it (new_modelling_node), Escape lets it go.
    void DrawNewModellingCard(const glm::vec4& rect);
    void DrawFlowGamePicture(const glm::vec4& rect);
    void TakeFlowGamePicture(const glm::vec4& rect);
    // Text cut to `maxWidth` with an ellipsis, counted in shortenedTexts.
    void DrawFlowText(const std::string& text, float x, float centreY, float scale, const glm::vec4& color,
                      float maxWidth);
    // A workspace's bar (D7): the project's title, the way back to the map,
    // then the workspace's name (and Modelling's object); answers where it
    // ends. The small flow that stood at its right end, a dot a node, was
    // taken out on 2026-12-08 at the user's word ("bu göstergeyi
    // kaldırabiliriz"): a node opens from the map.
    float DrawFlowBarCrumb(float startX, float buttonY, float buttonHeight, float maxRight);
    // Whether the pointer is over a button of the bar's flow, so a press
    // there does not drag the window.
    bool isFlowBarHovered = false;
    // The modelling objects of the open project a modelling command is
    // changing now (run_model_step, approve_model_step and the rest, the
    // panel's presses among them).
    std::vector<std::string> ModellingObjectsBeingChanged(const std::string& node) const;
    // How many objects any modelling command is changing, every project's.
    size_t ModellingChangesCount() const;
    // The Sky color's swatch and the picker card it opens, with no alpha
    // strip: a sky is "#RRGGBB".
    ColorField skyColorField{"editor.sky-color-picker"};
    // The Inspector's Color fields and their card, by "Type.field" of the
    // selected object; the card is one Inspector edit while it is open.
    ColorField componentColorField{"editor.component-color-picker"};
    bool wasEscapeDown = false;

    // The Export popup's state: whether it is up, why each platform cannot be
    // chosen (empty for one that can), and whether the project is exported
    // by a build command of its own, all read as it opens.
    bool isExportPopupOpen = false;
    std::string macExportWhyNot;
    std::string windowsExportWhyNot;
    bool isExportByOwnBuild = false;

    // The build popup's state, read once a frame by UpdateBuildPopup: whether
    // it is up, whether this build's was hidden, and how long the build has run.
    bool isBuildPopupOpen = false;
    bool isBuildPopupHidden = false;
    bool wasBuildBusy = false;
    bool wasBuildWorking = false;
    std::chrono::steady_clock::time_point buildWorkingSince;

    bool isHomeBtnHovered = false;
    bool isAdjustButtonHovered = false;
    bool isViewToggleHovered = false;
    bool isGizmosToggleHovered = false;
    bool isPhysicsToggleHovered = false;
    bool isPlayBtnHovered = false;
    bool isMuteButtonHovered = false;

    // The chat card: whether it is up, its scroll, what was typed, and what it
    // showed last frame, so new lines scroll it to the bottom.
    bool isChatCardShown = false;
    float chatScroll = 0.0f;
    size_t chatShownSignature = 0;
    // Each item's text wrapped, kept until its text or width changes
    // (editor-performance.md M4 (3)): by the item's id, with the text it
    // was wrapped from, the widest line, and the frame it was last used,
    // so an item gone (a chat cleared) goes too. chatWrapsMade counts the
    // wraps since the start, for get_state.
    struct ChatWrap
    {
        std::string text;
        float width = 0.0f;
        float scale = 0.0f;
        std::vector<std::string> lines;
        float widest = 0.0f;
        long long usedAt = 0;
    };
    std::map<std::string, ChatWrap> chatWraps;
    long long chatFrames = 0;
    long long chatWrapsMade = 0;
    int chatItemsDrawn = 0;
    std::string chatPromptBuffer;
    // Where it stood this frame: the unbuilt notice keeps clear of it.
    // Whether the latest turn can be undone, read from disk now and then
    // rather than every frame, and whether a refused undo is waiting for its
    // second click.
    AIService::UndoableTurn chatUndoable;
    int chatUndoableAge = 1000;
    bool isChatUndoArmed = false;
    bool isTrustPromptHovered = false;
    // The top bar stands on the objects' map's ground this frame (D47).
    bool isBarOnGround = false;
};
