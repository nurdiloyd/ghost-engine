#pragma once
#include "Infrastructure/ServiceLocator.h"
#include "Contexts/Game/IGameContextUnit.h"
#include "Contexts/Game/EditorCamera.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Game/SceneViewColors.h"

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Forward declared rather than included: this header is read by everything that
// hosts a game, and the overlay's GL types have no business in any of them.
class EditorOverlay;
class GameRenderTarget;

// What dragging a gizmo handle does: where the selection is, how it is turned,
// or how big it is. In the order every editor keys them, W, E and R.
enum class GizmoMode
{
    Move,
    Rotate,
    Scale
};

// Owns the one game that is running, whichever project's module made it: a
// project's SceneGame or a game such as Cities.
//
// Nothing outside asks whether a game is active any more, because in the editor
// one always is. What callers ask for is the game itself — the editor, to know
// what chrome to draw around it and what shape to give the viewport.
//
// It also owns the Scene view: which of the two views is live, and the camera
// that view is looked through. That lives here rather than in the game because
// every game has the same two views and the editor's half of them is the same
// everywhere — a game that had to implement the Scene view would implement it
// differently, and the toggle would mean something different in each.
//
// And it owns THE RUN. A game has two halves: the world it loaded, which is
// fixed, and a runtime loop that happens to that world once something starts
// it. Nothing starts itself — a project opens stopped and stays so until one of
// the two starts below is called. Both of them live here rather than in a flag
// anyone may write, because starting and stopping are each two things at once:
// the loop, and what the world owes the project afterwards. Read apart, those
// two drifted — a Stop whose restore was never reached still counted as a
// Stop.
//
// MAIN THREAD ONLY. Activate/Clear run GL (Load/Unload), so they may only be
// called from inside the frame, which in practice means from the editor UI.
class GameHost : public IGameContextUnit
{
public:
    // Both declared here and defined in the .cpp so that the unique_ptr members
    // below are built and destroyed where their types are complete; the
    // selection outline is only forward declared above. The constructor needs it
    // too: its own cleanup path destroys the members.
    GameHost();
    ~GameHost();

    // Registers what the host answers for every application: list_objects and
    // the `game` part of get_state (GameHostCommands.h).
    void Bind() override;
    void Update() override;
    void Shutdown() override;

    // Unloads whatever was active, then loads this one out of the given
    // project directory, handing it the folder it saves in (IGame::
    // UseSaveDirectory), which is made if it is not there. Passing nullptr is
    // the same as Clear().
    void Activate(std::unique_ptr<IGame> game, const std::string& projectDirectory,
                  const std::string& saveDirectory);
    // Replaces the active game with a fresh one for the same project — the same
    // game, rebuilt — keeping what the editor was doing around it: the view,
    // the Scene camera where it was flown, and the selection while the new game
    // still has that object. The old game is saved and unloaded first, exactly
    // as Clear does, and the new one loads what it saved. Passing nullptr
    // leaves the active game as it is.
    void Reload(std::unique_ptr<IGame> game);
    // Asks the active game to write what changed into the project's directory
    // (IGame::Save), and nothing else: the editor's way of putting an authoring
    // edit on disk the moment it is made, without knowing what the game keeps
    // in its files.
    void SaveActiveGame();
    // Saves the active game back into the directory it was activated with, then
    // unloads it. Saving here rather than at the call sites is what makes
    // quitting the app save as reliably as going Home does.
    void Clear();

    // Null only between Clear() and the next Activate(), which in practice
    // means only while the editor is on a screen with no viewport.
    IGame* ActiveGame() { return activeGame.get(); }
    // The folder the active game saves in; empty with none.
    const std::string& SaveDirectory() const { return activeSaveDirectory; }
    // The target the game's last picture was drawn into, for a player's frame
    // interpolation (photoreal.md M7b); null before the first frame.
    const GameRenderTarget* GameTarget() const { return renderTarget.get(); }

    // Which view the viewport is showing, and the toggle that switches it. A
    // project opens in the Scene view: the editor opens on something to be
    // worked on, not played. A player has no editor and sets Game once at boot.
    GameView ActiveView() const { return activeView; }
    // The camera the Scene view is looked through, for reading where it is.
    const EditorCamera& SceneViewCamera() const { return editorCamera; }
    // Puts it exactly somewhere (EditorCamera::Place): the set_editor_camera
    // command, for a shot that can be taken again.
    void PlaceSceneCamera(const glm::vec3& focusPoint, float yawDegrees, float pitchDegrees, float distance)
    {
        editorCamera.Place(focusPoint, yawDegrees, pitchDegrees, distance);
    }
    // The camera's own turns (EditorCamera::LookTopView and the rest, SetZoom),
    // for the look_from_side and set_scene_zoom commands.
    EditorCamera& SceneViewCameraToMove() { return editorCamera; }
    void SetActiveView(GameView view);

    // What is selected in the Scene view, by name, empty for nothing. Kept here
    // for the same reason the view and the camera are: every game is selected
    // in the same way, and a game that kept its own selection would keep it
    // differently. The editor reads this to draw an inspector around it.
    const std::string& SelectedObject() const { return selectedObject; }

    // Select by name, for the editor's object list: a thing hidden behind
    // another one cannot be clicked in the viewport, and is selectable only
    // from a list. An empty name clears the selection.
    void SelectObject(const std::string& objectName);

    // Bring the Scene camera round to the selection: centred on it and as far
    // back as fits it in, from the angle it is already looked at. Does nothing
    // outside the Scene view, with nothing selected, or when the game cannot
    // say where the selection is; true when the camera moved.
    bool FocusSelection();
    // The same for any object the game lists, by name, leaving the selection
    // as it is: the focus_object command, for looking at something without
    // putting the inspector on it.
    bool FocusObject(const std::string& objectName);
    // Bring the Scene camera round to the world's origin, (0, 0, 0), from the
    // angle and distance it is already at, centred the same way: the
    // focus_world_origin command. False outside the Scene view.
    bool FocusWorldOrigin();

    // A finished gizmo drag, handed over once. The editor asks every frame and
    // turns it into an undo step: the drag is the Scene view's, but what a step
    // of authoring IS belongs to the editor, which is also the only thing that
    // knows how to persist one.
    bool TakeCompletedDrag(std::string& outObjectName, ObjectTransform& outBefore, ObjectTransform& outAfter);

    // What the handles do, and the editor's say over it. Here rather than in the
    // editor because the drag is run here; the editor owns the buttons and the
    // keys that set it.
    GizmoMode ActiveGizmoMode() const { return gizmoMode; }
    void SetGizmoMode(GizmoMode mode) { gizmoMode = mode; }

    // Whether the game's gizmos (IGame::DrawGizmos, sands-engine.md E53) are
    // drawn in a view: on in the Scene view and off in the Game view until
    // asked, as Unity's are. The editor's Gizmos button sets the view shown;
    // set_gizmos either. Kept for the session, across projects.
    bool AreGizmosShown(GameView view) const
    {
        return (view == GameView::Scene) ? areSceneGizmosShown : areGameGizmosShown;
    }
    void ShowGizmos(GameView view, bool isShown);
    // How many lines the game added the last frame its gizmos were drawn, and
    // how many past GameGizmos::MostLines were left out.
    std::size_t LastGizmoLineCount() const { return lastGizmoLines; }
    // How many lines of Jolt's debug drawing the last Scene view frame drew
    // (toggle_physics_debug); 0 while it is off.
    std::size_t LastPhysicsDebugLineCount() const { return lastPhysicsDebugLines; }
    std::size_t LastGizmoDroppedCount() const { return lastGizmoDropped; }

    // The parts of the viewport the editor has drawn panels of its own over, in
    // window points, top-left origin. The pointer over one is the panel's, not
    // the scene's: it neither picks, nor grabs a handle, nor flies the camera,
    // nor dollies it with the wheel. The editor hands over the whole list every
    // frame it draws, so an empty one is a viewport nothing covers.
    struct ViewportCover
    {
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
    };
    void SetViewportCovers(const std::vector<ViewportCover>& covers) { viewportCovers = covers; }

    // Whether the game's runtime loop is live. What the input gate ultimately
    // answers to, and what the editor draws its Play button from.
    bool IsRunning() const { return isRunning; }

    // Said by a player: whether its splash lies over the game's picture. The
    // game is told by GameFrame::isCovered, and nothing it plays is heard
    // (AudioService::SetGameCovered).
    void SetCovered(bool covered);

    // Whether the active game is still making its world over frames
    // (IGame::ContinueLoading, game-loads-aside.md D1): neither updated nor
    // drawn meanwhile, its views saying "No view".
    bool IsGameLoading() const { return activeGame != nullptr && isGameLoading; }

    // Where the game was last drawn in the window: the Game view's 16:9 frame
    // while it is shown, the whole column in the Scene view. What an agent
    // turns a point of the game into window points with (get_state's
    // game.viewport, agent-tools.md M3). Empty before the first draw.
    const GameViewport& LastViewport() const { return lastViewport; }

    // The game's last frame as a PNG, as the game drew it in the view shown —
    // without the editor's cards over it — scaled down to at most `maxWidth`
    // pixels across (architect-agent.md M4).
    // False before the first frame. Main thread only.
    bool CaptureGameImage(int maxWidth, std::vector<unsigned char>& outPng, int& outWidth, int& outHeight) const;
    // The same frame's pixels unencoded, RGB rows from the bottom up, for
    // what encodes them off the main thread (/frame). Main thread only.
    bool ReadGameRgb(std::vector<unsigned char>& outRgb, int& outWidth, int& outHeight) const;

    // Whether the Scene view draws the editor's overlay over the world: its
    // grid, the selection's box and gizmo, colliders and cameras outlined,
    // the game's gizmos. Off, the view is the world alone, as a live picture
    // of a model wants it (modelling-pipeline.md M3). Kept for the process,
    // not the object, so the class's size stays as modules know it.
    static void SetEditorOverlayShown(bool shown);
    static bool IsEditorOverlayShown();

    // The project's world drawn with no paint on it, in either view, running
    // or not: one matte grey in the game's own light (RasterDebug's
    // untextured, which says what becomes of glass, glows and the ground),
    // with its normal maps and the ground's ripples and grains or, without
    // the relief, its shapes alone. What set_untextured and the top bar's
    // Untextured button call. Kept for the process and never saved; raster
    // only, so a path traced scene is drawn by it meanwhile. Main thread only.
    static void SetUntextured(bool isUntextured, bool hasRelief);
    static bool IsUntextured();
    static bool HasUntexturedRelief();

    // The modelling panel's stage (modelling-pipeline.md M5, D8): a scene of
    // the editor's own, beside the project's game, that a model is looked at
    // in, never the game's world. OpenModelStage loads it out of a folder
    // holding its scene.json the first time (or when the folder changes) and
    // answers it, the game objects are shown in; ShowModelStage puts it in
    // the Scene view in the game's place, through a camera of its own, the
    // game keeping its own, and takes it away again. While it is shown the
    // game is not drawn, picked or dragged in the Scene view; the Game view
    // and a run are the game's still. Closing the project drops it. Its state
    // is this file's, not the class's, whose size modules know. Main thread.
    IGame* OpenModelStage(const std::string& directory);
    void ShowModelStage(bool shown);
    bool IsModelStageShown() const;
    // How the stage draws what stands on it: its triangles' edges over it,
    // and its parts' own colours and images or one plain grey
    // (RasterDebug's partEdges and plainParts, set for the stage's picture
    // alone). Kept while the editor runs, whatever model is shown.
    void SetModelStageLook(bool hasEdges, bool isPlain);
    // Whether the Scene view draws the model stage in the game's place now:
    // shown, loaded, and the Scene view the one shown. Modelling draws its
    // stage only then, never the game's world (combined-modelling.md D51).
    bool IsModelStageDrawn() const;
    // RenderActiveGame, but always the project's own game, never the stage,
    // through the game's own Scene camera while the stage is shown: a
    // picture that is the game's whatever Modelling shows (the project
    // map's Game node). Main thread.
    void RenderProjectGame(const GameViewport& viewport, const glm::vec4& backgroundColor);

    // Start the loop. What the run changes, it keeps: this is a player's run,
    // the game itself, and what it builds is what Save writes on the way out.
    void StartRun();

    // Start the same loop as a rehearsal. The world as it stands is kept first,
    // so StopRun can put it back and the editor's Play is something to watch
    // rather than something that happens to the project.
    void StartUndoableRun();

    // End the loop. After StartUndoableRun the world goes back to where the run
    // found it; after StartRun there is nothing kept and this only stops it.
    // The selection survives if the world it leaves still has that object, and
    // any gizmo drag ends. Safe with nothing running and with no game at all,
    // because both of those are exactly the state it is asked for.
    void StopRun();

    // Hold the run still (agent-tools.md M2): the game is drawn and the editor
    // works as ever, but the game is not stepped, so its world and its clock
    // stand where they were. Asked while nothing runs, it is kept for the next
    // start, so a run can begin held and be stepped from its very first step.
    // Stop lets go of it.
    void Pause();
    // Let a held run go on at the frame rate. Steps still owed are dropped.
    void Resume();
    bool IsPaused() const { return isPaused; }

    // Step a running game `count` more times, one a frame, each handed exactly
    // one fixed physics step (World::FixedTimestep), holding it first if it was
    // not held. `onDone(stepsTaken, finished)` is told once: when they have all
    // run, or, with `finished` false, when the run stops, resumes or is stepped
    // anew first. False, and nothing told, when nothing is running.
    bool StepFrames(int count, std::function<void(int stepsTaken, bool finished)> onDone);
    // Steps asked for and not yet taken.
    int StepsOwed() const { return stepsOwed; }
    // The same steps taken at once, in the frame that asks, with no frame
    // drawn between them: what a measurement of the step itself wants, since
    // a window that is covered, minimized or on a sleeping display draws a
    // frame every few seconds and a step a frame then takes minutes
    // (jolt-physics.md M0). Holds the run first, drops steps still owed, and
    // answers how many it took: `count`, or 0 when nothing is running.
    int StepNow(int count);

    // Whether the active game's Update ran in the last frame's game phase, and
    // whether it will in this one: a held run is not stepped unless a step is
    // owed. A host asks before it reads or spends what the game asked for
    // (Input::RequestPointerCapture), which a game that is not stepped cannot
    // ask again (sands-engine.md E1a).
    bool DidUpdateGameLastFrame() const { return didUpdateGame; }
    bool WillUpdateGame() const
    {
        return activeGame != nullptr && !isGameLoading && !(isRunning && isPaused && stepsOwed == 0);
    }
    // Game time the run has been handed since it started, held time not
    // counted: what a stepped run is measured against. 0 with no run.
    double SimulatedSeconds() const { return simulatedSeconds; }

    // The 3D pass. The viewport says where in the WINDOW the game is shown; the
    // game itself draws into a multisampled target of the host's own, the size
    // of that viewport and cleared to `backgroundColor` — what the caller draws
    // behind the viewport, so a game that leaves somewhere undrawn shows what it
    // always showed there. The editor's overlay is drawn into the same target,
    // and the result is resolved and copied into the window at the viewport.
    //
    // The state a 2D pass over the window is drawn in (the window's
    // framebuffer, no scissor, no depth test, blending on by source alpha,
    // full viewport, no program) — the editor's GUI's mid-frame state, and
    // the runtime painter's — is what this leaves behind, whatever the game
    // did inside it.
    void RenderActiveGame(const GameViewport& viewport, const glm::vec4& backgroundColor);

    // The colours the Scene view's overlay is drawn in: the editor's theme,
    // handed over every frame (SceneViewColors).
    void UseSceneViewColors(const SceneViewColors& colors);

    // What the Game view says in words where it has no picture to show
    // (IGame::GameViewNotice, "No camera"), for the editor to draw over it;
    // "No view" in either view while the game is still loading; otherwise
    // empty in the Scene view and when there is a picture. A game draws
    // nothing over its own picture: its screens are objects (game-ui.md D1).
    std::string ActiveGameViewNotice() const;

private:
    // The second half of Activate and Reload: the game becomes the active one
    // and loads the project out of the directory. Assumes nothing is active.
    void LoadGame(std::unique_ptr<IGame> game, const std::string& projectDirectory, const std::string& saveDirectory);

    // What the editor is showing, as the game is handed it. Built in one place
    // so the step and the draw of a frame can never disagree about which view
    // they are in.
    GameFrame CurrentFrame() const;

    // Turn pointer input over the viewport into camera movement. Only does
    // anything in the Scene view; a game's own view is the game's to navigate.
    void NavigateSceneView();

    // The world ray through a point in the viewport, built from the same camera
    // and projection the Scene view is drawn with. False when the viewport has
    // no area yet, which is true for the frame before the first draw.
    bool ViewportRayAt(double pointerX, double pointerY, SceneRay& outRay) const;

    // Ask the game what is under that point and select it, or select nothing.
    void PickAt(double pointerX, double pointerY);

    // The box around the selection and the gizmo on it, over the game's pass and
    // inside its viewport.
    void DrawEditorOverlay(const GameViewport& viewport);

    // The game's gizmos over its pass, in the view drawn, while they are on
    // for it: asked of the game into `gameGizmos` and drawn in one call,
    // through the editor's camera in the Scene view and the game's own
    // (IGame::ReadDrawnCamera) in the Game view.
    void DrawGameGizmos(const GameViewport& viewport);
    // Jolt's debug drawing of every physics world standing, in the Scene
    // view, while PhysicsRuntime::IsDebugShown (jolt-physics.md M0 d): drawn
    // as the game's gizmos are, against the world's depth.
    void DrawPhysicsDebug(const GameViewport& viewport);

    // The gizmo: grab a handle, drag along its axis, let go. Runs before the
    // camera navigation and takes the pointer away from it, so a drag that
    // started on a handle never also orbits.
    void DragSceneGizmo();

    // Which handle is under the pointer, tested in window points against the
    // axes or rings as drawn — what the user aims at is the picture, not the
    // geometry.
    bool PickGizmoAxis(double pointerX, double pointerY, int& outAxis) const;

    // The direction handle `axis` points along for an object placed like this.
    // A scale handle pulls along the object's OWN axis, since a half-extent is
    // measured along it; a move handle is the world's, and so is a rotate
    // ring's axis.
    glm::vec3 GizmoAxis(GizmoMode mode, int axis, const ObjectTransform& transform) const;

    // A world point in window points, or false when it is behind the camera.
    bool ProjectToViewport(const glm::vec3& worldPoint, glm::vec2& outPoint) const;

    // Where the selection's gizmo sits and how big it is drawn: a constant size
    // on screen, so a handle is as easy to hit up close as far away.
    bool GizmoPlacement(glm::vec3& outOrigin, float& outLength) const;

    // The matrix the Scene view is drawn with, built from the same camera the
    // picking ray is. Only meaningful in that view.
    glm::mat4 SceneViewProjection(const GameViewport& viewport) const;

    // Forget the selection. Whatever is selected refers to a world; this is
    // called wherever that world stops being the one it was selected in.
    void ClearSelection();

    // Takes the stage out of the Scene view and drops it, its objects with
    // it: the project is closing, or the app.
    void DropModelStage();

    std::unique_ptr<IGame> activeGame;
    // The directory the active game was activated with, kept so Clear() can hand
    // it back on the way out.
    std::string activeProjectDirectory;
    std::string activeSaveDirectory;
    // The active game's own commands as registered, "game_" and all
    // (RegisterGameCommands), for Clear() to drop.
    std::vector<std::string> gameCommandNames;
    // Whether Update handed the game its step in the last frame.
    bool didUpdateGame = false;

    GameView activeView = GameView::Scene;
    EditorCamera editorCamera;

    // The selected object's name, empty for none.
    std::string selectedObject;

    // What draws the box around it, and the gizmo. Built on first use because
    // that is the first moment the GL context is certainly current.
    std::unique_ptr<EditorOverlay> editorOverlay;
    SceneViewColors sceneViewColors;

    // The game's gizmos, kept so a frame allocates nothing the last one had.
    GameGizmos gameGizmos;
    bool areSceneGizmosShown = true;
    bool areGameGizmosShown = false;
    std::size_t lastGizmoLines = 0;
    std::vector<GizmoVertex> physicsDebugVertices;
    std::size_t lastPhysicsDebugLines = 0;
    std::size_t lastGizmoDropped = 0;

    // What every game's pass is drawn into. Built on the first render for the
    // same reason, and kept across projects: it depends on the viewport's size,
    // not on what is running in it.
    std::unique_ptr<GameRenderTarget> renderTarget;

    GizmoMode gizmoMode = GizmoMode::Move;

    // The gizmo drag. -1 for no handle held; 0, 1, 2 for X, Y, Z.
    int heldGizmoAxis = -1;
    bool wasGizmoPointerDown = false;
    // Where the object was when the drag started, and where along the axis the
    // pointer first met it. Both fixed for the drag: measuring against a moving
    // object is how a drag runs away from the pointer.
    ObjectTransform gizmoDragStart;
    float gizmoDragStartParam = 0.0f;
    // How long the handle was when it was grabbed. A scale drag measures against
    // it — pulling a handle out by its own length doubles that axis — and it
    // must not change as the object grows under the pointer.
    float gizmoDragLength = 1.0f;
    std::string gizmoDragObject;
    // What the grabbed handle does, fixed for the drag: a key pressed halfway
    // through changes the next drag, not this one.
    GizmoMode gizmoDragMode = GizmoMode::Move;
    // A ring drag: where the pointer first met the ring's plane, from the
    // gizmo's centre. The turn is the angle from here to where it meets it now.
    glm::vec3 gizmoDragStartVector = glm::vec3(1.0f, 0.0f, 0.0f);

    // One finished drag, waiting for the editor to ask.
    bool hasCompletedDrag = false;
    std::string completedDragObject;
    ObjectTransform completedDragBefore;
    ObjectTransform completedDragAfter;

    // Both starts, which differ only in what they keep.
    void BeginRun(bool canBeUndone);

    // The load the game goes on with over frames (IGame::ContinueLoading):
    // its next piece asked for, and what follows once it is done (its
    // commands registered). FinishLoading asks until it is, for what must
    // meet a loaded game now: Clear, a run.
    void ContinueLoading();
    void FinishLoading();
    void OnGameLoaded();
    bool isGameLoading = false;
    int loadAsks = 0;
    std::chrono::steady_clock::time_point loadStartedAt;

    // The run. `runCanBeUndone` is what a stop owes the world, remembered from
    // the start rather than asked of the game, so a game whose Restore does not
    // guard itself is never handed a snapshot nobody took.
    bool isRunning = false;
    // A player's splash over the game's picture (SetCovered).
    bool isCovered = false;
    bool runCanBeUndone = false;

    // Which navigation a held pointer button is performing, decided once when
    // the drag starts so that letting go of a modifier mid-drag does not switch
    // it.
    enum class ViewportDrag
    {
        None,
        Orbit,
        Pan
    };

    ViewportDrag activeViewportDrag = ViewportDrag::None;
    bool wasViewportPointerDown = false;
    double lastViewportPointerX = 0.0;
    double lastViewportPointerY = 0.0;

    // A click is a press and a release in the same place: selecting on any
    // release would select at the end of every orbit. The press point is kept
    // so the distance is measured against where the drag began rather than
    // against the previous frame, which never moves much.
    bool isClickCandidate = false;
    double pressPointerX = 0.0;
    double pressPointerY = 0.0;

    // The rectangle the game was last drawn into. Update runs before Render, so
    // reading the pointer against the panel needs the rectangle from the frame
    // before; it only differs on the frame the window is resized.
    GameViewport lastViewport;

    // Whether the pointer is on the scene: inside lastViewport and under none
    // of the editor's covers.
    bool IsPointerOverViewport(double pointerX, double pointerY) const;
    // The middle, in window points, of the part of lastViewport the covers
    // beside it leave: where a framed selection is put.
    float UncoveredViewportCenterX() const;
    // Pans the Scene camera so its focus point sits in the middle of what the
    // side panel leaves of the viewport, rather than of the whole viewport.
    void CenterFocusInUncoveredViewport();
    std::vector<ViewportCover> viewportCovers;

    // The held run and its steps (Pause, StepFrames). Last in the class, so
    // nothing laid out before them moves.
    bool isPaused = false;
    int stepsOwed = 0;
    int stepsTaken = 0;
    std::function<void(int, bool)> onStepsDone;
    double simulatedSeconds = 0.0;
    // Tells whoever asked for steps how many ran, and forgets them.
    void EndSteps(bool finished);
};
