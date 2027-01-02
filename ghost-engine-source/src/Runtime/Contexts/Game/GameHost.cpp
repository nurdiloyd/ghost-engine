#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Game/GameHostCommands.h"
#include "Contexts/Contexts.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/EditorOverlay.h"
#include "Contexts/Game/FrameCapture.h"
#include "Contexts/Game/GameRenderTarget.h"
#include "Contexts/Game/PictureCompleteness.h"
#include "Contexts/Game/RasterDebug.h"
#include "Contexts/Game/RenderTiming.h"
#include "Contexts/Game/SceneGame.h"
#include "Infrastructure/Audio/AudioService.h"
#include "Infrastructure/Voice/VoiceService.h"
#include "Contexts/Services/FrameTiming.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/ScreenRecorder.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Bridges/IGLBridge.h"
#include "Infrastructure/GLKeep.h"
#include "Contexts/Game/PlayMode.h"
#include "Contexts/Game/PhysicsWorld.h"
#include "Contexts/Game/WorldConstants.h"
#include "Infrastructure/ShrunkPng.h"
#include "Infrastructure/Input.h"
#include "Infrastructure/Time.h"

#include <glad/glad.h>

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace
{
    // The Scene view's opening shot, taken again once the meshes it was
    // framed without are in: AssetService reads them off the main thread, so
    // the boxes Framing reads just after Load are their objects' scales until
    // then. Not if the camera has been moved since, which is the user's. A
    // file's state rather than a member of GameHost, whose header game
    // modules compile against.
    struct PendingFraming
    {
        bool isWaiting = false;
        glm::vec3 focusPoint = glm::vec3(0.0f);
        float yawDegrees = 0.0f;
        float pitchDegrees = 0.0f;
        float distance = 0.0f;
    };
    PendingFraming pendingFraming;

    // The modelling panel's stage (modelling-pipeline.md M5, D8): an engine
    // scene of its own beside the project's game, which a model is looked at
    // in. Its camera is the game's Scene camera's other half: while the stage
    // is shown the host's camera is the stage's and this one holds the game's,
    // and the two are swapped back when it goes, so every camera command and
    // the navigation turn whichever world is shown. A file's state, as
    // pendingFraming is.
    struct ModelStage
    {
        std::unique_ptr<SceneGame> game;
        std::string directory;
        bool isShown = false;
        bool hasCamera = false;
        EditorCamera otherCamera;
        // Its sky, behind its floor: the Scene view draws no sky of a
        // scene's, only the host's clear, so the stage's is the clear.
        bool hasBackground = false;
        glm::vec4 background = glm::vec4(0.0f);
        // How it is drawn (SetModelStageLook).
        bool hasEdges = false;
        bool isPlain = false;
    };

    // "#RRGGBB" as the clear's encoded colour; false for anything else.
    bool ReadHexColor(const std::string& text, glm::vec4& outColor)
    {
        if (text.size() != 7 || text[0] != '#')
        {
            return false;
        }
        unsigned int value = 0;
        for (size_t index = 1; index < text.size(); ++index)
        {
            char digit = text[index];
            unsigned int nibble = 0;
            if (digit >= '0' && digit <= '9')
            {
                nibble = static_cast<unsigned int>(digit - '0');
            }
            else if (digit >= 'a' && digit <= 'f')
            {
                nibble = static_cast<unsigned int>(digit - 'a' + 10);
            }
            else if (digit >= 'A' && digit <= 'F')
            {
                nibble = static_cast<unsigned int>(digit - 'A' + 10);
            }
            else
            {
                return false;
            }
            value = (value << 4) | nibble;
        }
        outColor = glm::vec4(((value >> 16) & 0xFF) / 255.0f, ((value >> 8) & 0xFF) / 255.0f, (value & 0xFF) / 255.0f,
                             1.0f);
        return true;
    }
    ModelStage modelStage;
    // Set for the length of a RenderProjectGame: the project's game is drawn
    // though the stage is shown in the Scene view.
    bool isProjectGameForced = false;

    // The Scene camera a frame is handed, as the camera it is looked through.
    void UseSceneCamera(GameFrame& frame, const EditorCamera& camera)
    {
        frame.sceneCamera.eyePosition = camera.EyePosition();
        frame.sceneCamera.focusPoint = camera.FocusPoint();
        frame.sceneCamera.upDirection = camera.UpDirection();
        frame.sceneCamera.nearPlane = camera.NearPlane();
        frame.sceneCamera.farPlane = camera.FarPlane();
    }

    bool IsWhereFramed(const EditorCamera& camera)
    {
        return camera.FocusPoint() == pendingFraming.focusPoint && camera.YawDegrees() == pendingFraming.yawDegrees &&
               camera.PitchDegrees() == pendingFraming.pitchDegrees && camera.Distance() == pendingFraming.distance;
    }

    // The three axes, in the order the gizmo draws and reports them, with the
    // colours the grid already uses for X and Z so the handles read as the same
    // axes the floor does.
    const glm::vec3 kGizmoAxes[3] = {
        glm::vec3(1.0f, 0.0f, 0.0f),
        glm::vec3(0.0f, 1.0f, 0.0f),
        glm::vec3(0.0f, 0.0f, 1.0f),
    };

    // Asked at every draw, so a colour changed from Home's settings popup is
    // drawn at once.
    glm::vec4 GizmoColor(const SceneViewColors& colors, int axis)
    {
        const glm::vec4* axisColors[3] = {&colors.gizmoX, &colors.gizmoY, &colors.gizmoZ};
        return *axisColors[axis];
    }

    // How long a handle is drawn, as a fraction of its distance from the eye.
    // A fraction rather than a length is what keeps it the same size on screen.
    constexpr float kGizmoLengthPerDistance = 0.16f;

    // How close the pointer has to come to a handle, in window points.
    constexpr float kGizmoGrabRadiusPoints = 12.0f;

    // Heads: small for a move handle, bigger for a scale one, so the two modes
    // are told apart at a glance the way every other editor tells them apart.
    constexpr float kMoveHeadSize = 0.045f;
    constexpr float kScaleHeadSize = 0.085f;

    // A camera's outline in the Scene view: the pyramid it sees through, cut
    // off this far in front of it, with a triangle over the far edge on the
    // side its +Y is, so which way is up on screen reads at a glance. Its
    // corners are on the rays through the Game view's corners.
    constexpr float kCameraOutlineDepth = 3.0f;
    // The triangle's half-width and its gap above the edge, as fractions of the
    // edge's half-width.
    constexpr float kCameraUpMarkHalfWidth = 0.3f;
    constexpr float kCameraUpMarkGap = 0.08f;

    void DrawCameraOutline(EditorOverlay& overlay, const glm::mat4& viewProjection, const ObjectCamera& camera,
                           const glm::vec4& color)
    {
        float halfHeight = kCameraOutlineDepth * std::tan(glm::radians(camera.verticalFovDegrees) * 0.5f);
        float halfWidth = halfHeight * GameViewAspectWidth / GameViewAspectHeight;
        auto toWorld = [&](float x, float y)
        {
            return camera.position + camera.rotation * glm::vec3(x, y, -kCameraOutlineDepth);
        };

        glm::vec3 corners[4] = {toWorld(-halfWidth, -halfHeight), toWorld(halfWidth, -halfHeight),
                                toWorld(halfWidth, halfHeight), toWorld(-halfWidth, halfHeight)};
        for (int corner = 0; corner < 4; ++corner)
        {
            overlay.DrawLine(viewProjection, camera.position, corners[corner], color);
            overlay.DrawLine(viewProjection, corners[corner], corners[(corner + 1) % 4], color);
        }

        float markBase = halfHeight + halfWidth * kCameraUpMarkGap;
        float markHalfWidth = halfWidth * kCameraUpMarkHalfWidth;
        glm::vec3 markLeft = toWorld(-markHalfWidth, markBase);
        glm::vec3 markRight = toWorld(markHalfWidth, markBase);
        glm::vec3 markTip = toWorld(0.0f, markBase + markHalfWidth);
        overlay.DrawLine(viewProjection, markLeft, markRight, color);
        overlay.DrawLine(viewProjection, markRight, markTip, color);
        overlay.DrawLine(viewProjection, markTip, markLeft, color);
    }

    // No axis may be scaled to nothing: a zero half-extent is an object that
    // cannot be seen, picked or scaled back up.
    constexpr float kMinimumScale = 0.01f;

    // A ring seen so nearly edge-on that the pointer's ray runs along its plane
    // (the cosine of the angle between ray and axis below this) says nothing
    // trustworthy about an angle; the drag holds still until it does.
    constexpr float kGrazingRing = 0.05f;

    // What a turn made with Shift held comes in steps of.
    constexpr float kRotateSnapDegrees = 15.0f;

    // Where the ray meets the plane through `origin` square to `axis`, as a
    // direction from the origin. False when the ray runs too nearly along the
    // plane, or meets it at the origin itself, where there is no direction.
    bool RingVectorAt(const SceneRay& ray, const glm::vec3& origin, const glm::vec3& axis, glm::vec3& outVector)
    {
        float along = glm::dot(ray.direction, axis);
        if (std::abs(along) < kGrazingRing)
        {
            return false;
        }

        float distance = glm::dot(origin - ray.origin, axis) / along;
        glm::vec3 fromOrigin = (ray.origin + ray.direction * distance) - origin;
        if (glm::dot(fromOrigin, fromOrigin) < 1e-12f)
        {
            return false;
        }

        outVector = fromOrigin;
        return true;
    }

    // The angle in degrees that turns `from` onto `to` about `axis`, both lying
    // square to it: positive counter-clockwise looking back down the axis, the
    // sense a turn about that axis has everywhere else in the engine.
    float DegreesAboutAxis(const glm::vec3& from, const glm::vec3& to, const glm::vec3& axis)
    {
        return glm::degrees(std::atan2(glm::dot(glm::cross(from, to), axis), glm::dot(from, to)));
    }

    // GLFW's codes for the two Shift keys, named here as the editor names its
    // shortcuts: Input.h keeps GLFW out of the headers.
    bool IsShiftDown()
    {
        const int leftShiftKey = 340;
        const int rightShiftKey = 344;
        return Input::Editor::IsKeyDown(leftShiftKey) || Input::Editor::IsKeyDown(rightShiftKey);
    }

    // How far along `axis` from `origin` the ray comes closest. False when the
    // two are parallel, where there is no single closest point to speak of.
    bool ClosestParamOnAxis(const SceneRay& ray, const glm::vec3& origin, const glm::vec3& axis, float& outParam)
    {
        glm::vec3 toOrigin = origin - ray.origin;
        float axisDotRay = glm::dot(axis, ray.direction);
        float denominator = 1.0f - (axisDotRay * axisDotRay);
        if (std::abs(denominator) < 1e-5f)
        {
            return false;
        }

        float axisDotToOrigin = glm::dot(axis, toOrigin);
        float rayDotToOrigin = glm::dot(ray.direction, toOrigin);
        outParam = ((axisDotRay * rayDotToOrigin) - axisDotToOrigin) / denominator;
        return true;
    }

    // Distance from a point to a segment, both in window points.
    float DistanceToSegment(const glm::vec2& point, const glm::vec2& from, const glm::vec2& to)
    {
        glm::vec2 along = to - from;
        float lengthSquared = glm::dot(along, along);
        if (lengthSquared <= 0.0f)
        {
            return glm::length(point - from);
        }

        float travelled = glm::clamp(glm::dot(point - from, along) / lengthSquared, 0.0f, 1.0f);
        return glm::length(point - (from + along * travelled));
    }
}

// The flag itself. Its home is here because the run is this host's: StartRun,
// StartUndoableRun and StopRun are its only writers, and everything that wants
// to know asks IsRunning() instead. The one exception is the input facade,
// which reads the flag because it deliberately includes no game header to ask
// any other way.
std::atomic<bool> g_isPlaying{false};

GameHost::GameHost() = default;
GameHost::~GameHost() = default;

void GameHost::Activate(std::unique_ptr<IGame> game, const std::string& projectDirectory,
                        const std::string& saveDirectory)
{
    Clear();

    if (game == nullptr)
    {
        return;
    }

    LoadGame(std::move(game), projectDirectory, saveDirectory);

    // A new project deserves a fresh viewpoint: where the camera was flown for
    // the last one says nothing about this one's world. After Load, so a game
    // that sizes itself from what it read is framed as it ended up, not as it
    // started.
    SceneFraming framing = activeGame->Framing();
    editorCamera.Reset(framing.focusPoint, framing.radius);
    pendingFraming.isWaiting = isGameLoading || Contexts::Get<AssetService>()->MeshesLoading() > 0;
    pendingFraming.focusPoint = editorCamera.FocusPoint();
    pendingFraming.yawDegrees = editorCamera.YawDegrees();
    pendingFraming.pitchDegrees = editorCamera.PitchDegrees();
    pendingFraming.distance = editorCamera.Distance();
}

void GameHost::Reload(std::unique_ptr<IGame> game)
{
    if (game == nullptr)
    {
        return;
    }

    std::string projectDirectory = activeProjectDirectory;
    std::string saveDirectory = activeSaveDirectory;
    std::string keptSelection = selectedObject;
    Clear();
    LoadGame(std::move(game), projectDirectory, saveDirectory);

    // By name, as Stop keeps it: the rebuilt game made its objects anew.
    ObjectTransform transform;
    if (!keptSelection.empty() && activeGame->ReadTransform(keptSelection, transform))
    {
        SelectObject(keptSelection);
    }
}

void GameHost::LoadGame(std::unique_ptr<IGame> game, const std::string& projectDirectory,
                        const std::string& saveDirectory)
{
    activeGame = std::move(game);
    activeProjectDirectory = projectDirectory;
    activeSaveDirectory = saveDirectory;
    if (!activeSaveDirectory.empty())
    {
        std::error_code createError;
        std::filesystem::create_directories(std::filesystem::u8path(activeSaveDirectory), createError);
        activeGame->UseSaveDirectory(activeSaveDirectory);
    }

    // The project's files first: Load applies a scene, and a scene names meshes.
    Contexts::Get<AssetService>()->OpenProject(activeProjectDirectory);

    LogService::Log(std::string("[GameHost] Loading game: ") + activeGame->Name());
    activeGame->Load(activeProjectDirectory);

    // What does not fit in this frame goes on over the next ones
    // (game-loads-aside.md D1); a game made in one frame is done here.
    isGameLoading = true;
    loadAsks = 0;
    loadStartedAt = std::chrono::steady_clock::now();
    ContinueLoading();
}

void GameHost::ContinueLoading()
{
    if (activeGame == nullptr || !isGameLoading)
    {
        return;
    }

    bool isLoaded = false;
    {
        FrameTiming::Section loadingSection("game: loading");
        isLoaded = activeGame->ContinueLoading();
    }
    ++loadAsks;
    if (isLoaded)
    {
        isGameLoading = false;
        OnGameLoaded();
    }
}

void GameHost::FinishLoading()
{
    // A game waiting on a thread of its own answers false at once until
    // that is done: asked again a millisecond later, not in a spin.
    while (activeGame != nullptr && isGameLoading)
    {
        ContinueLoading();
        if (isGameLoading)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

void GameHost::OnGameLoaded()
{
    // Its own commands once it has loaded, so it can offer what it built,
    // and none of them can reach a world half made.
    gameCommandNames = RegisterGameCommands(*this);
    if (loadAsks > 1)
    {
        std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - loadStartedAt;
        LogService::Log(std::string("[GameHost] ") + activeGame->Name() + " loaded " +
                        std::to_string(static_cast<long long>(took.count())) + " ms after its Load, asked " +
                        std::to_string(loadAsks) + " times.");
    }
}

void GameHost::SaveActiveGame()
{
    if (activeGame != nullptr)
    {
        activeGame->Save(activeProjectDirectory);
    }
}

void GameHost::Clear()
{
    if (activeGame == nullptr)
    {
        return;
    }

    // A load still going on is finished first, so Save and Unload meet a
    // game that has loaded (IGame::ContinueLoading).
    FinishLoading();

    // Its commands first: from here on nothing may reach a game on its way out.
    UnregisterGameCommands(gameCommandNames);
    gameCommandNames.clear();

    // A game is never torn down mid-run. Ending the run here is what makes
    // leaving a project the same as pressing Stop and then leaving: the editor
    // saves the world as it was authored, not as it was played. A player's run
    // kept nothing to go back to, so the same call leaves its world exactly as
    // it was built, which is what gets saved on the line below.
    StopRun();

    ClearSelection();
    DropModelStage();
    RenderTiming::CancelMeasurement("The game was closed before the measurement was over.");
    FrameCapture::Abort("the game was closed");

    pendingFraming.isWaiting = false;
    LogService::Log(std::string("[GameHost] Unloading game: ") + activeGame->Name());
    activeGame->Save(activeProjectDirectory);
    activeGame->Unload();
    // Whatever it left playing ends with it (sands-engine.md E8).
    Contexts::Get<AudioService>()->StopAll();
    // And a microphone it left open is not heard on by nobody's word.
    Contexts::Get<VoiceService>()->CloseMicrophone();
    activeGame.reset();

    // After the game, which may have been drawing them until now.
    Contexts::Get<AssetService>()->CloseProject();
    activeProjectDirectory.clear();
    activeSaveDirectory.clear();
}

void GameHost::SetActiveView(GameView view)
{
    if (view == activeView)
    {
        return;
    }

    activeView = view;
    FrameCapture::Abort("the view was switched");

    // A drag left unfinished when the view was switched away must not resume
    // when it is switched back.
    activeViewportDrag = ViewportDrag::None;
    wasViewportPointerDown = false;
}

void GameHost::Bind()
{
    RegisterGameHostCommands(*this);
}

void GameHost::Update()
{
    didUpdateGame = false;
    // A renderer's targets kept for the next game's are let go once no game
    // has taken them (a project closed for Home).
    GLKeep::LetGoOfStale();
    if (activeGame == nullptr)
    {
        return;
    }

    // Not while the stage is shown: the camera then is the stage's.
    if (pendingFraming.isWaiting && !isGameLoading && !modelStage.isShown &&
        Contexts::Get<AssetService>()->MeshesLoading() == 0)
    {
        pendingFraming.isWaiting = false;
        if (IsWhereFramed(editorCamera))
        {
            SceneFraming framing = activeGame->Framing();
            editorCamera.Reset(framing.focusPoint, framing.radius);
        }
    }

    // Promote the frame's latched keyboard edges before the game reads them, and
    // keep them for a game that reads them in substeps instead
    // (Input::BeginBehaviourStep).
    Input::BeginGameFrame();

    // Before the navigation, which stands down while a handle is held: a drag
    // that started on the gizmo must not also fly the camera.
    DragSceneGizmo();
    NavigateSceneView();

    // The stage is stepped as an editor's scene is, never run, whatever the
    // game does: it only stands there to be looked at.
    if (modelStage.isShown && modelStage.game != nullptr)
    {
        GameFrame stageFrame = CurrentFrame();
        stageFrame.isPlaying = false;
        modelStage.game->Update(Time::DeltaTime(), stageFrame);
    }

    // A game still loading is asked for its load's next piece and nothing
    // else: it is neither stepped nor drawn until that is done.
    if (isGameLoading)
    {
        ContinueLoading();
        if (isGameLoading)
        {
            return;
        }
    }

    // A held run is not stepped at all, unless a step is owed: then it is
    // handed exactly one physics step, so a stepped run is the same numbers
    // however fast the frames come.
    float deltaTime = Time::DeltaTime();
    bool isStepping = false;
    if (isRunning && isPaused)
    {
        if (stepsOwed == 0)
        {
            return;
        }
        deltaTime = World::FixedTimestep;
        isStepping = true;
    }

    // The game is handed its own Scene camera while the stage has the
    // host's: what it streams or draws about the camera stays where its
    // world is looked at from.
    GameFrame gameFrame = CurrentFrame();
    if (modelStage.isShown)
    {
        UseSceneCamera(gameFrame, modelStage.otherCamera);
    }
    activeGame->Update(deltaTime, gameFrame);
    activeGame->LateUpdate();
    didUpdateGame = true;

    if (isRunning)
    {
        simulatedSeconds += deltaTime;
    }
    else if (activeGame->PreviewObject((activeView == GameView::Scene) ? selectedObject : std::string(), deltaTime))
    {
        // The stopped Scene view's selected particles, moving.
        WindowService::KeepDrawing();
    }
    if (isStepping)
    {
        --stepsOwed;
        ++stepsTaken;
        if (stepsOwed == 0)
        {
            EndSteps(true);
        }
    }
}

void GameHost::Pause()
{
    isPaused = true;
}

void GameHost::Resume()
{
    isPaused = false;
    EndSteps(false);
}

bool GameHost::StepFrames(int count, std::function<void(int stepsTaken, bool finished)> onDone)
{
    if (activeGame == nullptr || !isRunning || count <= 0)
    {
        return false;
    }

    // One asking at a time: a second request takes the place of the first,
    // which is told how far it got.
    EndSteps(false);
    isPaused = true;
    stepsOwed = count;
    stepsTaken = 0;
    onStepsDone = std::move(onDone);
    return true;
}

int GameHost::StepNow(int count)
{
    if (activeGame == nullptr || !isRunning || count <= 0)
    {
        return 0;
    }

    EndSteps(false);
    isPaused = true;
    for (int step = 0; step < count; ++step)
    {
        Input::BeginGameFrame();
        GameFrame gameFrame = CurrentFrame();
        if (modelStage.isShown)
        {
            UseSceneCamera(gameFrame, modelStage.otherCamera);
        }
        activeGame->Update(World::FixedTimestep, gameFrame);
        activeGame->LateUpdate();
        simulatedSeconds += World::FixedTimestep;
    }
    didUpdateGame = true;
    return count;
}

void GameHost::EndSteps(bool finished)
{
    // Taken out first: what it is told may ask for steps again.
    std::function<void(int, bool)> onDone = std::move(onStepsDone);
    onStepsDone = nullptr;
    int taken = stepsTaken;
    stepsOwed = 0;
    stepsTaken = 0;
    if (onDone)
    {
        onDone(taken, finished);
    }
}

void GameHost::StartRun()
{
    BeginRun(false);
}

void GameHost::StartUndoableRun()
{
    BeginRun(true);
}

void GameHost::BeginRun(bool canBeUndone)
{
    if (activeGame == nullptr || isRunning)
    {
        return;
    }

    // A run meets a game that has loaded: one asked for mid-load (a player
    // starts its run right after Activate) waits for the rest of it.
    FinishLoading();

    // Before the flag, so the world a rehearsal will be measured against is the
    // one nothing has touched yet.
    if (canBeUndone)
    {
        activeGame->Snapshot();
    }

    runCanBeUndone = canBeUndone;
    isRunning = true;
    g_isPlaying.store(true);
    // A pause asked for before the start stays: the run begins held.
    simulatedSeconds = 0.0;

    // Starting a run also shows the run: whatever was being worked on in the
    // Scene view, what a run is worth watching in is the game's own view.
    SetActiveView(GameView::Game);
}

void GameHost::StopRun()
{
    // Decided before anything is cleared, and the flag comes down either way:
    // a game torn down mid-run must not leave the next one thinking it is
    // already running.
    bool owesTheWorldBack = isRunning && runCanBeUndone && activeGame != nullptr;
    if (isRunning)
    {
        FrameCapture::Abort("the run was stopped");
    }

    isRunning = false;
    runCanBeUndone = false;
    g_isPlaying.store(false);
    // Stop lets go of a hold, and of steps nobody will now take; the game time
    // was the run's, and no run is left to have had it.
    isPaused = false;
    EndSteps(false);
    simulatedSeconds = 0.0;

    if (owesTheWorldBack)
    {
        activeGame->Restore();
    }

    // A drag belongs to the world it was made in. One still held, or finished
    // and not yet collected, would be written into the world Stop left, with a
    // starting point the run had moved things to.
    heldGizmoAxis = -1;
    hasCompletedDrag = false;

    // A run can build and destroy: a city lays roads, a restore puts entities
    // back. The selection is a NAME, and a restore puts objects back under the
    // names they were authored with, so a name the world still answers to is
    // the object that was selected; anything the run made is gone, and so is
    // its selection.
    ObjectTransform stillThere;
    if (activeGame == nullptr || !activeGame->ReadTransform(selectedObject, stillThere))
    {
        ClearSelection();
    }
}

void GameHost::SelectObject(const std::string& objectName)
{
    if (objectName == selectedObject)
    {
        return;
    }

    if (objectName.empty())
    {
        ClearSelection();
        return;
    }

    selectedObject = objectName;
    LogService::Log("[GameHost] Selected: " + selectedObject);
}

bool GameHost::FocusSelection()
{
    return FocusObject(selectedObject);
}

bool GameHost::FocusObject(const std::string& objectName)
{
    if (activeView != GameView::Scene || objectName.empty() || activeGame == nullptr)
    {
        return false;
    }

    // The box an object is outlined with when selected, so F frames what the user sees
    // selected. Its corner is as far from the centre as anything of it gets,
    // however it is turned. An object the game draws no box for is framed by
    // its transform, whose scale is the same half-extent.
    glm::vec3 center;
    glm::vec3 halfExtents;
    ObjectBounds bounds;
    ObjectTransform transform;
    if (activeGame->ReadBounds(objectName, bounds))
    {
        center = bounds.center;
        halfExtents = bounds.halfExtents;
    }
    else if (activeGame->ReadTransform(objectName, transform))
    {
        center = transform.position;
        halfExtents = transform.scale;
    }
    else
    {
        return false;
    }

    editorCamera.Frame(center, glm::length(halfExtents));
    CenterFocusInUncoveredViewport();

    LogService::Log("[GameHost] Focused: " + objectName);
    return true;
}

bool GameHost::FocusWorldOrigin()
{
    if (activeView != GameView::Scene)
    {
        return false;
    }

    editorCamera.FocusWorldOrigin();
    CenterFocusInUncoveredViewport();

    LogService::Log("[GameHost] Focused: the world's origin");
    return true;
}

void GameHost::CenterFocusInUncoveredViewport()
{
    // The camera looks at the middle of the whole viewport, but the side panel
    // floats over its right. Sliding the scene by how far the middle of what
    // the covers leave is from the viewport's puts the focus there instead
    // of half under a card. A pan moves the scene exactly as far on screen as
    // it is asked to, so it is the same arithmetic a drag uses.
    float viewportCenterX = lastViewport.panelX + (lastViewport.panelWidth * 0.5f);
    editorCamera.Pan(UncoveredViewportCenterX() - viewportCenterX, 0.0f, lastViewport.panelHeight);
}

float GameHost::UncoveredViewportCenterX() const
{
    float viewportLeft = lastViewport.panelX;
    float viewportRight = lastViewport.panelX + lastViewport.panelWidth;
    float viewportTop = lastViewport.panelY;
    float viewportBottom = lastViewport.panelY + lastViewport.panelHeight;
    float viewportCenterX = (viewportLeft + viewportRight) * 0.5f;

    // A cover wholly on one side of the middle takes that side's edge in to
    // where it starts. One across the middle — a button in front of the scene
    // rather than a panel beside it — takes nothing, since there is no side of
    // it to move away to.
    float uncoveredLeft = viewportLeft;
    float uncoveredRight = viewportRight;
    for (const ViewportCover& cover : viewportCovers)
    {
        bool overlapsVertically = cover.y < viewportBottom && cover.y + cover.height > viewportTop;
        if (!overlapsVertically)
        {
            continue;
        }

        if (cover.x >= viewportCenterX)
        {
            uncoveredRight = std::min(uncoveredRight, cover.x);
        }
        else if (cover.x + cover.width <= viewportCenterX)
        {
            uncoveredLeft = std::max(uncoveredLeft, cover.x + cover.width);
        }
    }

    return (uncoveredLeft + uncoveredRight) * 0.5f;
}

void GameHost::ClearSelection()
{
    if (selectedObject.empty())
    {
        return;
    }

    selectedObject.clear();
    LogService::Log("[GameHost] Selection cleared.");
}

glm::mat4 GameHost::SceneViewProjection(const GameViewport& viewport) const
{
    SceneCamera camera = CurrentFrame().sceneCamera;
    float aspect = (viewport.framebufferHeight > 0)
        ? (float)viewport.framebufferWidth / (float)viewport.framebufferHeight
        : 1.0f;

    glm::mat4 projection = DepthRange::Perspective(glm::radians(camera.verticalFovDegrees), aspect,
                                                   camera.nearPlane, camera.farPlane);
    glm::mat4 view = glm::lookAt(camera.eyePosition, camera.focusPoint, camera.upDirection);
    return projection * view;
}

namespace
{
    // A collider as the shape the physics holds: a box by its edges, a ball
    // by three rings, a capsule by the rings of its two ends and the four
    // lines between them.
    void DrawColliderOutline(EditorOverlay& overlay, const glm::mat4& viewProjection, const ObjectBounds& bounds,
                             const glm::vec4& color)
    {
        const glm::vec3 axisX = bounds.rotation * glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 axisY = bounds.rotation * glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec3 axisZ = bounds.rotation * glm::vec3(0.0f, 0.0f, 1.0f);
        if (bounds.shape == ObjectBounds::Shape::Sphere)
        {
            float radius = std::max(bounds.halfExtents.x, std::max(bounds.halfExtents.y, bounds.halfExtents.z));
            overlay.DrawRing(viewProjection, bounds.center, axisX, radius, color);
            overlay.DrawRing(viewProjection, bounds.center, axisY, radius, color);
            overlay.DrawRing(viewProjection, bounds.center, axisZ, radius, color);
            return;
        }
        if (bounds.shape == ObjectBounds::Shape::Capsule)
        {
            float radius = std::max(bounds.halfExtents.x, bounds.halfExtents.z);
            float halfHeight = std::max(bounds.halfExtents.y - radius, 0.0f);
            const glm::vec3 top = bounds.center + axisY * halfHeight;
            const glm::vec3 bottom = bounds.center - axisY * halfHeight;
            for (const glm::vec3& end : {top, bottom})
            {
                overlay.DrawRing(viewProjection, end, axisX, radius, color);
                overlay.DrawRing(viewProjection, end, axisY, radius, color);
                overlay.DrawRing(viewProjection, end, axisZ, radius, color);
            }
            for (const glm::vec3& side : {axisX, -axisX, axisZ, -axisZ})
            {
                overlay.DrawLine(viewProjection, top + side * radius, bottom + side * radius, color);
            }
            return;
        }
        if (bounds.shape == ObjectBounds::Shape::Cylinder)
        {
            float radius = std::max(bounds.halfExtents.x, bounds.halfExtents.z);
            const glm::vec3 top = bounds.center + axisY * bounds.halfExtents.y;
            const glm::vec3 bottom = bounds.center - axisY * bounds.halfExtents.y;
            overlay.DrawRing(viewProjection, top, axisY, radius, color);
            overlay.DrawRing(viewProjection, bottom, axisY, radius, color);
            for (const glm::vec3& side : {axisX, -axisX, axisZ, -axisZ})
            {
                overlay.DrawLine(viewProjection, top + side * radius, bottom + side * radius, color);
            }
            return;
        }
        overlay.DrawBox(viewProjection, bounds.center, bounds.halfExtents, bounds.rotation, color);
    }
}

void GameHost::UseSceneViewColors(const SceneViewColors& colors)
{
    sceneViewColors = colors;
}

namespace
{
    // The objects that are cameras, as the overlay last listed them: read
    // again when the game's ObjectsVersion moves (a camera given or taken
    // moves it too), for another game, for a game that has no version, and
    // a second after the last reading, rather than every object asked every
    // frame (editor-performance.md M4 (4), C7).
    struct OverlayCameras
    {
        const IGame* game = nullptr;
        unsigned long long version = 0;
        std::chrono::steady_clock::time_point readAt;
        std::vector<std::string> names;
    };
    OverlayCameras g_overlayCameras;
}

void GameHost::DrawEditorOverlay(const GameViewport& viewport)
{
    // The Scene view only: the Game view is what a player sees, and a player has
    // no grid, no selection and no colliders to look at.
    if (activeView != GameView::Scene)
    {
        return;
    }

    if (editorOverlay == nullptr)
    {
        editorOverlay = std::make_unique<EditorOverlay>();
    }

    glm::mat4 viewProjection = SceneViewProjection(viewport);

    // First, and for every game alike: the floor's ruler is the editor's, like
    // the selection, so a native game's Scene view is ruled the way the AI
    // scene's is. Depth-tested against the world the game just drew, which is
    // why it comes before the outlines that ignore depth.
    SceneCamera camera = CurrentFrame().sceneCamera;
    editorOverlay->DrawGrid(viewProjection, camera.eyePosition, camera.focusPoint, camera.farPlane, sceneViewColors);

    // Every camera, selected or not: it has nothing of its own to draw, and an
    // object that cannot be seen is one that cannot be found and aimed.
    unsigned long long objectsVersion = activeGame->ObjectsVersion();
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (g_overlayCameras.game != activeGame.get() || objectsVersion == 0 ||
        objectsVersion != g_overlayCameras.version || now - g_overlayCameras.readAt >= std::chrono::seconds(1))
    {
        g_overlayCameras.game = activeGame.get();
        g_overlayCameras.version = objectsVersion;
        g_overlayCameras.readAt = now;
        g_overlayCameras.names.clear();
        std::vector<std::string> objectNames;
        activeGame->ListObjects(objectNames);
        for (const std::string& objectName : objectNames)
        {
            ObjectCamera objectCamera;
            if (activeGame->ReadCamera(objectName, objectCamera))
            {
                g_overlayCameras.names.push_back(objectName);
            }
        }
    }
    for (const std::string& objectName : g_overlayCameras.names)
    {
        ObjectCamera objectCamera;
        if (!activeGame->ReadCamera(objectName, objectCamera))
        {
            continue;
        }
        glm::vec4 color = objectCamera.isRendering ? sceneViewColors.cameraOutline
                                                   : sceneViewColors.cameraOutlineIdle;
        if (objectName == selectedObject)
        {
            color = sceneViewColors.selection;
        }
        DrawCameraOutline(*editorOverlay, viewProjection, objectCamera, color);
    }

    if (selectedObject.empty())
    {
        return;
    }

    // The selection's collider — the box around what the game's physics takes
    // it to be — under its outline and the gizmo, which are drawn after and so
    // over it.
    ObjectBounds colliderBounds;
    if (activeGame->ReadColliderBounds(selectedObject, colliderBounds))
    {
        DrawColliderOutline(*editorOverlay, viewProjection, colliderBounds, sceneViewColors.colliderOutline);
    }

    ObjectBounds selectionBounds;
    if (activeGame->ReadBounds(selectedObject, selectionBounds))
    {
        editorOverlay->DrawBox(viewProjection, selectionBounds.center, selectionBounds.halfExtents,
                               selectionBounds.rotation, sceneViewColors.selection);
    }

    glm::vec3 gizmoOrigin(0.0f);
    float gizmoLength = 0.0f;
    ObjectTransform gizmoTransform;
    if (!GizmoPlacement(gizmoOrigin, gizmoLength) || !activeGame->ReadTransform(selectedObject, gizmoTransform))
    {
        return;
    }

    // While a handle is held, what it does is what is drawn, whichever mode a
    // key has chosen for the next drag since.
    GizmoMode drawnMode = (heldGizmoAxis >= 0) ? gizmoDragMode : gizmoMode;

    if (drawnMode == GizmoMode::Rotate)
    {
        // A ring about each world axis, the radius a move handle's length.
        for (int axis = 0; axis < 3; ++axis)
        {
            glm::vec4 color = (axis == heldGizmoAxis) ? sceneViewColors.gizmoHeld : GizmoColor(sceneViewColors, axis);
            editorOverlay->DrawRing(viewProjection, gizmoOrigin, kGizmoAxes[axis], gizmoLength, color);
        }
        return;
    }

    for (int axis = 0; axis < 3; ++axis)
    {
        glm::vec3 tip = gizmoOrigin + (GizmoAxis(drawnMode, axis, gizmoTransform) * gizmoLength);
        glm::vec4 color = (axis == heldGizmoAxis) ? sceneViewColors.gizmoHeld : GizmoColor(sceneViewColors, axis);
        editorOverlay->DrawLine(viewProjection, gizmoOrigin, tip, color);
        // A box for the head: an arrow's worth of something to aim at, without a
        // cone mesh for six lines a frame. A scale head is turned with the
        // object whose axis it pulls.
        float headSize = (drawnMode == GizmoMode::Scale) ? kScaleHeadSize : kMoveHeadSize;
        glm::quat headRotation = (drawnMode == GizmoMode::Scale) ? gizmoTransform.rotation
                                                                 : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        editorOverlay->DrawBox(viewProjection, tip, glm::vec3(gizmoLength * headSize), headRotation, color);
    }
}

void GameHost::ShowGizmos(GameView view, bool isShown)
{
    if (view == GameView::Scene)
    {
        areSceneGizmosShown = isShown;
    }
    else
    {
        areGameGizmosShown = isShown;
    }
}

void GameHost::DrawGameGizmos(const GameViewport& viewport)
{
    if (activeGame == nullptr || !AreGizmosShown(activeView))
    {
        return;
    }

    glm::mat4 viewProjection(1.0f);
    glm::vec3 cameraEye(0.0f);
    if (activeView == GameView::Scene)
    {
        viewProjection = SceneViewProjection(viewport);
        cameraEye = editorCamera.EyePosition();
    }
    else
    {
        // The game's own camera, as its last Render drew through it: a game
        // that cannot say has no gizmos in its Game view.
        glm::mat4 view(1.0f);
        glm::mat4 projection(1.0f);
        if (!activeGame->ReadDrawnCamera(view, projection))
        {
            return;
        }
        viewProjection = projection * view;
        cameraEye = glm::vec3(glm::inverse(view)[3]);
    }

    gameGizmos.Clear();
    activeGame->DrawGizmos(gameGizmos, CurrentFrame());
    lastGizmoLines = gameGizmos.LineCount();
    lastGizmoDropped = gameGizmos.DroppedLineCount();
    if (lastGizmoLines == 0)
    {
        return;
    }

    if (editorOverlay == nullptr)
    {
        editorOverlay = std::make_unique<EditorOverlay>();
    }
    // A line behind the world at a quarter of its own: there, but behind.
    const float hiddenOpacity = 0.25f;
    // A line's width is in window points: the target's pixels a point, its
    // render scale and the display's in them.
    const float pixelsPerPoint = (viewport.panelHeight > 0.0f)
                                     ? static_cast<float>(viewport.framebufferHeight) / viewport.panelHeight
                                     : 1.0f;
    editorOverlay->DrawGizmoLines(viewProjection, cameraEye, gameGizmos.Vertices().data(),
                                  gameGizmos.Vertices().size(), hiddenOpacity,
                                  glm::vec2(static_cast<float>(viewport.framebufferWidth),
                                            static_cast<float>(viewport.framebufferHeight)),
                                  pixelsPerPoint);
}

void GameHost::DrawPhysicsDebug(const GameViewport& viewport)
{
    lastPhysicsDebugLines = 0;
    if (activeView != GameView::Scene || !PhysicsRuntime::IsDebugShown())
    {
        return;
    }

    glm::vec3 cameraEye = editorCamera.EyePosition();
    physicsDebugVertices.clear();
    PhysicsRuntime::CollectDebugLines(cameraEye, physicsDebugVertices);
    lastPhysicsDebugLines = physicsDebugVertices.size() / 2;
    if (lastPhysicsDebugLines == 0)
    {
        return;
    }

    if (editorOverlay == nullptr)
    {
        editorOverlay = std::make_unique<EditorOverlay>();
    }
    const float hiddenOpacity = 0.25f;
    const float pixelsPerPoint = (viewport.panelHeight > 0.0f)
                                     ? static_cast<float>(viewport.framebufferHeight) / viewport.panelHeight
                                     : 1.0f;
    editorOverlay->DrawGizmoLines(SceneViewProjection(viewport), cameraEye, physicsDebugVertices.data(),
                                  physicsDebugVertices.size(), hiddenOpacity,
                                  glm::vec2(static_cast<float>(viewport.framebufferWidth),
                                            static_cast<float>(viewport.framebufferHeight)),
                                  pixelsPerPoint);
}

glm::vec3 GameHost::GizmoAxis(GizmoMode mode, int axis, const ObjectTransform& transform) const
{
    if (mode == GizmoMode::Scale)
    {
        return glm::normalize(transform.rotation * kGizmoAxes[axis]);
    }
    return kGizmoAxes[axis];
}

bool GameHost::GizmoPlacement(glm::vec3& outOrigin, float& outLength) const
{
    if (activeGame == nullptr || selectedObject.empty())
    {
        return false;
    }

    ObjectTransform transform;
    if (!activeGame->ReadTransform(selectedObject, transform))
    {
        return false;
    }

    outOrigin = transform.position;
    // Sized off the distance to the eye, so the handles are the same size on
    // screen wherever the camera is: a gizmo that shrank with distance would be
    // unusable exactly when the scene is being surveyed.
    outLength = glm::length(editorCamera.EyePosition() - outOrigin) * kGizmoLengthPerDistance;
    return outLength > 0.0f;
}

bool GameHost::ProjectToViewport(const glm::vec3& worldPoint, glm::vec2& outPoint) const
{
    glm::mat4 viewProjection = SceneViewProjection(lastViewport);
    glm::vec4 clip = viewProjection * glm::vec4(worldPoint, 1.0f);
    if (clip.w <= 0.0f)
    {
        return false;
    }

    glm::vec3 normalized = glm::vec3(clip) / clip.w;
    outPoint.x = lastViewport.panelX + ((normalized.x * 0.5f) + 0.5f) * lastViewport.panelWidth;
    outPoint.y = lastViewport.panelY + (0.5f - (normalized.y * 0.5f)) * lastViewport.panelHeight;
    return true;
}

bool GameHost::PickGizmoAxis(double pointerX, double pointerY, int& outAxis) const
{
    glm::vec3 gizmoOrigin(0.0f);
    float gizmoLength = 0.0f;
    if (!GizmoPlacement(gizmoOrigin, gizmoLength))
    {
        return false;
    }

    glm::vec2 originPoint(0.0f);
    if (!ProjectToViewport(gizmoOrigin, originPoint))
    {
        return false;
    }

    ObjectTransform transform;
    if (!activeGame->ReadTransform(selectedObject, transform))
    {
        return false;
    }

    glm::vec2 pointer((float)pointerX, (float)pointerY);
    float nearestDistance = kGizmoGrabRadiusPoints;
    bool found = false;

    if (gizmoMode == GizmoMode::Rotate)
    {
        // The nearest ring, by its nearest drawn segment.
        for (int axis = 0; axis < 3; ++axis)
        {
            for (int segment = 0; segment < EditorOverlay::kRingSegments; ++segment)
            {
                glm::vec2 fromPoint(0.0f);
                glm::vec2 toPoint(0.0f);
                int nextSegment = (segment + 1) % EditorOverlay::kRingSegments;
                if (!ProjectToViewport(EditorOverlay::RingPoint(gizmoOrigin, kGizmoAxes[axis], gizmoLength, segment), fromPoint) ||
                    !ProjectToViewport(EditorOverlay::RingPoint(gizmoOrigin, kGizmoAxes[axis], gizmoLength, nextSegment), toPoint))
                {
                    continue;
                }

                float distance = DistanceToSegment(pointer, fromPoint, toPoint);
                if (distance < nearestDistance)
                {
                    nearestDistance = distance;
                    outAxis = axis;
                    found = true;
                }
            }
        }
        return found;
    }

    for (int axis = 0; axis < 3; ++axis)
    {
        glm::vec2 tipPoint(0.0f);
        if (!ProjectToViewport(gizmoOrigin + (GizmoAxis(gizmoMode, axis, transform) * gizmoLength), tipPoint))
        {
            continue;
        }

        float distance = DistanceToSegment(pointer, originPoint, tipPoint);
        if (distance >= nearestDistance)
        {
            continue;
        }

        nearestDistance = distance;
        outAxis = axis;
        found = true;
    }

    return found;
}

bool GameHost::IsPointerOverViewport(double pointerX, double pointerY) const
{
    bool isInsidePanel = (pointerX >= lastViewport.panelX && pointerX <= lastViewport.panelX + lastViewport.panelWidth &&
                          pointerY >= lastViewport.panelY && pointerY <= lastViewport.panelY + lastViewport.panelHeight);
    if (!isInsidePanel)
    {
        return false;
    }

    for (const ViewportCover& cover : viewportCovers)
    {
        if (pointerX >= cover.x && pointerX <= cover.x + cover.width && pointerY >= cover.y &&
            pointerY <= cover.y + cover.height)
        {
            return false;
        }
    }

    return true;
}

void GameHost::DragSceneGizmo()
{
    bool leftDown = Input::Editor::IsMouseDown(MouseButton::Left);
    double pointerX = Input::Editor::MouseX();
    double pointerY = Input::Editor::MouseY();
    bool isOverViewport = IsPointerOverViewport(pointerX, pointerY);

    if (activeView != GameView::Scene || activeGame == nullptr || IsModelStageDrawn())
    {
        heldGizmoAxis = -1;
        wasGizmoPointerDown = leftDown;
        return;
    }

    if (heldGizmoAxis < 0)
    {
        // Only a fresh press grabs: a pointer that came down somewhere else and
        // was dragged over a handle is already doing something.
        if (leftDown && !wasGizmoPointerDown && isOverViewport && !selectedObject.empty())
        {
            int axis = -1;
            SceneRay ray;
            ObjectTransform transform;
            glm::vec3 gizmoOrigin(0.0f);
            float gizmoLength = 0.0f;
            if (PickGizmoAxis(pointerX, pointerY, axis) && ViewportRayAt(pointerX, pointerY, ray) &&
                activeGame->ReadTransform(selectedObject, transform) && GizmoPlacement(gizmoOrigin, gizmoLength))
            {
                bool grabbed = false;
                if (gizmoMode == GizmoMode::Rotate)
                {
                    grabbed = RingVectorAt(ray, transform.position, kGizmoAxes[axis], gizmoDragStartVector);
                }
                else
                {
                    grabbed = ClosestParamOnAxis(ray, transform.position, GizmoAxis(gizmoMode, axis, transform),
                                                 gizmoDragStartParam);
                }

                if (grabbed)
                {
                    heldGizmoAxis = axis;
                    gizmoDragMode = gizmoMode;
                    gizmoDragStart = transform;
                    gizmoDragLength = gizmoLength;
                    gizmoDragObject = selectedObject;
                }
            }
        }

        wasGizmoPointerDown = leftDown;
        return;
    }

    if (!leftDown)
    {
        // Let go. What the drag amounted to is handed to the editor, which is
        // where an undo step and a saved scene live.
        ObjectTransform after;
        if (activeGame->ReadTransform(gizmoDragObject, after) &&
            (after.position != gizmoDragStart.position || after.scale != gizmoDragStart.scale ||
             after.rotation != gizmoDragStart.rotation))
        {
            hasCompletedDrag = true;
            completedDragObject = gizmoDragObject;
            completedDragBefore = gizmoDragStart;
            completedDragAfter = after;
        }

        heldGizmoAxis = -1;
        wasGizmoPointerDown = false;
        return;
    }

    SceneRay ray;
    float param = 0.0f;
    glm::vec3 ringVector(0.0f);
    if (gizmoDragMode == GizmoMode::Rotate)
    {
        glm::vec3 axis = kGizmoAxes[heldGizmoAxis];
        if (ViewportRayAt(pointerX, pointerY, ray) && RingVectorAt(ray, gizmoDragStart.position, axis, ringVector))
        {
            // Measured from where the ring was grabbed, as a move is, and
            // applied to the turn the drag started from: the object turns about
            // the world's axis however it was already turned. With Shift held
            // the turn the drag makes comes in steps of kRotateSnapDegrees.
            float degrees = DegreesAboutAxis(gizmoDragStartVector, ringVector, axis);
            if (IsShiftDown())
            {
                degrees = std::round(degrees / kRotateSnapDegrees) * kRotateSnapDegrees;
            }

            ObjectTransform turned = gizmoDragStart;
            turned.rotation = glm::normalize(glm::angleAxis(glm::radians(degrees), axis) * gizmoDragStart.rotation);
            activeGame->WriteTransform(gizmoDragObject, turned);
        }
    }
    else if (ViewportRayAt(pointerX, pointerY, ray) &&
             ClosestParamOnAxis(ray, gizmoDragStart.position, GizmoAxis(gizmoDragMode, heldGizmoAxis, gizmoDragStart), param))
    {
        // Measured from where the drag began, not from where the object is now,
        // so the object stays exactly under the point of the axis that was
        // grabbed instead of drifting a little further every frame.
        float travelled = param - gizmoDragStartParam;
        ObjectTransform moved = gizmoDragStart;
        if (gizmoDragMode == GizmoMode::Scale)
        {
            // Pulling the handle out by its own length doubles that axis, which
            // is the only mapping that feels the same at every distance — the
            // handle is a constant size on screen, so a screenful of drag means
            // the same thing wherever the camera is.
            float factor = 1.0f + (travelled / gizmoDragLength);
            moved.scale[heldGizmoAxis] = std::max(gizmoDragStart.scale[heldGizmoAxis] * factor, kMinimumScale);
        }
        else
        {
            moved.position += GizmoAxis(gizmoDragMode, heldGizmoAxis, gizmoDragStart) * travelled;
        }

        activeGame->WriteTransform(gizmoDragObject, moved);
    }

    wasGizmoPointerDown = true;
}

bool GameHost::TakeCompletedDrag(std::string& outObjectName, ObjectTransform& outBefore, ObjectTransform& outAfter)
{
    if (!hasCompletedDrag)
    {
        return false;
    }

    hasCompletedDrag = false;
    outObjectName = completedDragObject;
    outBefore = completedDragBefore;
    outAfter = completedDragAfter;
    return true;
}

bool GameHost::ViewportRayAt(double pointerX, double pointerY, SceneRay& outRay) const
{
    if (lastViewport.panelWidth <= 0.0f || lastViewport.panelHeight <= 0.0f)
    {
        return false;
    }

    // The pointer as a fraction of the panel, then as the [-1, 1] the projection
    // works in. Y is flipped because window points grow downwards and clip space
    // grows upwards.
    float horizontal = (float)((pointerX - lastViewport.panelX) / lastViewport.panelWidth) * 2.0f - 1.0f;
    float vertical = 1.0f - (float)((pointerY - lastViewport.panelY) / lastViewport.panelHeight) * 2.0f;

    SceneCamera camera = CurrentFrame().sceneCamera;
    glm::vec3 forward = camera.focusPoint - camera.eyePosition;
    if (glm::dot(forward, forward) <= 0.0f)
    {
        return false;
    }

    forward = glm::normalize(forward);
    // The camera's own up, which is never parallel to forward: the world's up
    // until the view is snapped onto Y, the turntable's there
    // (EditorCamera::UpDirection), so neither cross degenerates.
    glm::vec3 right = glm::normalize(glm::cross(forward, camera.upDirection));
    glm::vec3 up = glm::cross(right, forward);

    float aspect = lastViewport.panelWidth / lastViewport.panelHeight;
    float tangentOfHalfFov = std::tan(glm::radians(camera.verticalFovDegrees) * 0.5f);

    outRay.origin = camera.eyePosition;
    outRay.direction = glm::normalize(forward +
                                      right * (horizontal * tangentOfHalfFov * aspect) +
                                      up * (vertical * tangentOfHalfFov));
    return true;
}

void GameHost::PickAt(double pointerX, double pointerY)
{
    // The stage has nothing to select: its model is looked at, not edited.
    SceneRay ray;
    if (activeGame == nullptr || IsModelStageDrawn() || !ViewportRayAt(pointerX, pointerY, ray))
    {
        return;
    }

    std::string hitName;
    if (!activeGame->Pick(ray, hitName) || hitName.empty())
    {
        ClearSelection();
        return;
    }

    if (hitName == selectedObject)
    {
        return;
    }

    selectedObject = hitName;
    LogService::Log("[GameHost] Selected: " + selectedObject);
}

void GameHost::RenderActiveGame(const GameViewport& viewport, const glm::vec4& backgroundColor)
{
    if (activeGame == nullptr || viewport.framebufferWidth <= 0 || viewport.framebufferHeight <= 0)
    {
        return;
    }

    if (renderTarget == nullptr)
    {
        renderTarget = std::make_unique<GameRenderTarget>();
    }

    // What the game is handed is the TARGET's rectangle, which starts at its own
    // origin. The window-point half is unchanged: that is where the pointer is,
    // and picking reads it from lastViewport. In a player the target may be a
    // render scale of the window's pixels, stretched to them as it is shown
    // (sands-engine.md E10). In the editor the Scene view is the window's,
    // and the Game view is always DisplaySettings::EditorGameViewHeight
    // pixels high, as wide as the panel's shape makes that, stretched to the
    // panel the same way (graphics-quality.md M3): much of a picture is
    // counted in pixels, the width of an occlusion's band that is drawn at
    // all, an ink line, a grain, and drawn at the panel's own size the game
    // looked another way at every size of the window, and none of them as a
    // player shows it.
    const WindowService* window = Contexts::Get<WindowService>();
    float renderScale = window->RenderScaleFor(viewport.framebufferWidth, viewport.framebufferHeight);
    if (!window->IsWindowTheGame() && activeView == GameView::Game)
    {
        renderScale = static_cast<float>(DisplaySettings::EditorGameViewHeight) /
                      static_cast<float>(viewport.framebufferHeight);
    }
    GameViewport targetViewport = viewport;
    targetViewport.framebufferX = 0;
    targetViewport.framebufferY = 0;
    targetViewport.framebufferWidth = std::max(1, static_cast<int>(std::lround(viewport.framebufferWidth * renderScale)));
    targetViewport.framebufferHeight =
        std::max(1, static_cast<int>(std::lround(viewport.framebufferHeight * renderScale)));
    // A panel within a hundredth of sixteen to nine, which a pixel's rounding
    // of its sides may leave it, is drawn at exactly that.
    if (!window->IsWindowTheGame() && activeView == GameView::Game)
    {
        const int sixteenToNine = DisplaySettings::EditorGameViewHeight * 16 / 9;
        if (std::abs(targetViewport.framebufferWidth - sixteenToNine) * 100 <= sixteenToNine)
        {
            targetViewport.framebufferWidth = sixteenToNine;
        }
    }
    lastViewport = targetViewport;

    // A game still loading has no picture (IGame::ContinueLoading): the
    // panel's own colour shows, the editor says "No view" over it, and
    // whoever waits for a whole picture (a player's splash, wait_for_assets,
    // capture_frames) goes on waiting.
    // The stage in the game's place while it is shown in the Scene view,
    // unless the project's own game is asked for (RenderProjectGame).
    bool isStageDrawn = IsModelStageDrawn() && !isProjectGameForced;
    if (isGameLoading && !isStageDrawn)
    {
        PictureCompleteness::BeginFrame();
        PictureCompleteness::NoteMissing();
        PictureCompleteness::EndFrame();
        return;
    }

    IGLBridge* bridge = Contexts::Get<WindowService>()->GetBridge();
    int fullFramebufferWidth = 0;
    int fullFramebufferHeight = 0;
    bridge->GetFramebufferSize(&fullFramebufferWidth, &fullFramebufferHeight);

    // Timed from the clear to the resolve: on a tiled GPU the target's pass is
    // carried out when it ends, at the resolve, so a query that stopped
    // before it would time almost nothing (RenderTiming.h).
    RenderTiming::BeginGameDraw(viewport.framebufferX,
                                fullFramebufferHeight - viewport.framebufferY - viewport.framebufferHeight,
                                viewport.framebufferWidth, viewport.framebufferHeight);
    // A picture shown larger than it is drawn leaves its UI layer to be drawn
    // after it is made larger, at the window's own pixels, so a text or a
    // panel's edge is as sharp as the window can show it and not the
    // picture's pixels stretched (graphics-quality.md M2).
    GameFrame frame = CurrentFrame();
    // The stage, when it is drawn, never running and with none of the
    // editor's overlay over it: the grid, the selection and the gizmos are
    // the game's world's.
    IGame* drawnGame = isStageDrawn ? static_cast<IGame*>(modelStage.game.get()) : activeGame.get();
    if (isStageDrawn)
    {
        frame.isPlaying = false;
    }
    frame.isUiLayerDeferred = activeView == GameView::Game && RasterDebug().uiAtWindowPixels &&
                              (viewport.framebufferWidth > targetViewport.framebufferWidth ||
                               viewport.framebufferHeight > targetViewport.framebufferHeight);
    glm::vec4 clearColor = (isStageDrawn && modelStage.hasBackground) ? modelStage.background : backgroundColor;
    if (renderTarget->Begin(targetViewport.framebufferWidth, targetViewport.framebufferHeight, clearColor))
    {
        PictureCompleteness::BeginFrame();
        {
            FrameTiming::Section renderSection("game: render");
            RasterDebugSettings& debug = RasterDebug();
            bool hadEdges = debug.partEdges;
            bool wasPlain = debug.plainParts;
            bool wasUntextured = debug.untextured;
            if (isStageDrawn)
            {
                debug.untextured = false;
                debug.partEdges = modelStage.hasEdges;
                debug.plainParts = modelStage.isPlain;
            }
            drawnGame->Render(targetViewport, frame);
            debug.partEdges = hadEdges;
            debug.plainParts = wasPlain;
            debug.untextured = wasUntextured;
        }
        PictureCompleteness::EndFrame();

        // Over the world, still inside the target: the outline is the editor's,
        // so it is drawn after whatever the game drew and before the resolve,
        // which anti-aliases it with everything else. The viewport is set again
        // because a game is free to have changed it — and since the target is
        // not the window, whatever it changed it to lands nowhere else.
        bridge->Viewport(0, 0, targetViewport.framebufferWidth, targetViewport.framebufferHeight);
        bridge->EnableScissor(0, 0, targetViewport.framebufferWidth, targetViewport.framebufferHeight);
        glEnable(GL_DEPTH_TEST);
        // The game's gizmos under the editor's own outlines, which are about
        // the selection and so drawn over everything.
        // Hidden for a clean picture of the world (set_scene_overlay, modelling-pipeline.md M3).
        if (IsEditorOverlayShown() && !isStageDrawn)
        {
            RenderTiming::Pass overlayPass("gizmos and overlay");
            FrameTiming::Section overlaySection("game: gizmos and overlay");
            DrawGameGizmos(targetViewport);
            DrawPhysicsDebug(targetViewport);
            DrawEditorOverlay(targetViewport);
        }

        {
            RenderTiming::Pass presentPass("resolve and present");
            FrameTiming::Section presentSection("game: resolve and present");
            renderTarget->Present(viewport.framebufferX, viewport.framebufferY, viewport.framebufferWidth,
                                  viewport.framebufferHeight);
        }
        if (frame.isUiLayerDeferred)
        {
            // Into the window where the picture lies, and into the picture
            // too, at its own size, for what reads it back: a screenshot, a
            // capture, a recording.
            activeGame->RenderUiLayer(viewport);
            renderTarget->DrawIntoResolved(
                [this, &targetViewport]()
                {
                    activeGame->RenderUiLayer(targetViewport);
                });
        }
        FrameCapture::AfterPresent(renderTarget->ResolvedFramebuffer(), renderTarget->Width(),
                                   renderTarget->Height(), isRunning);
        Contexts::Get<ScreenRecorder>()->AfterGamePresent(renderTarget->ResolvedFramebuffer(),
                                                          renderTarget->Width(), renderTarget->Height(),
                                                          activeView == GameView::Game);
    }
    RenderTiming::EndGameDraw();

    bridge->DisableScissor();
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    bridge->Viewport(0, 0, fullFramebufferWidth, fullFramebufferHeight);
    glUseProgram(0);
}

bool GameHost::CaptureGameImage(int maxWidth, std::vector<unsigned char>& outPng, int& outWidth,
                                int& outHeight) const
{
    std::vector<unsigned char> rgb;
    int width = 0;
    int height = 0;
    if (renderTarget == nullptr || !renderTarget->ReadPresented(rgb, width, height))
    {
        return false;
    }

    return EncodeShrunkPng(rgb, width, height, maxWidth, outPng, outWidth, outHeight);
}

bool GameHost::ReadGameRgb(std::vector<unsigned char>& outRgb, int& outWidth, int& outHeight) const
{
    return renderTarget != nullptr && renderTarget->ReadPresented(outRgb, outWidth, outHeight);
}

namespace
{
    std::atomic<bool> editorOverlayShown{true};
}

void GameHost::SetEditorOverlayShown(bool shown)
{
    editorOverlayShown.store(shown);
}

bool GameHost::IsEditorOverlayShown()
{
    return editorOverlayShown.load();
}

void GameHost::SetUntextured(bool isUntextured, bool hasRelief)
{
    RasterDebugSettings& debug = RasterDebug();
    if (debug.untextured == isUntextured && debug.untexturedRelief == hasRelief)
    {
        return;
    }
    debug.untextured = isUntextured;
    debug.untexturedRelief = hasRelief;
    LogService::Log(std::string("[GameHost] The world is drawn ") +
                    (!isUntextured ? "in its own colours."
                                   : (hasRelief ? "untextured, its relief kept." : "untextured.")));
}

bool GameHost::IsUntextured()
{
    return RasterDebug().untextured;
}

bool GameHost::HasUntexturedRelief()
{
    return RasterDebug().untexturedRelief;
}

void GameHost::RenderProjectGame(const GameViewport& viewport, const glm::vec4& backgroundColor)
{
    if (!modelStage.isShown)
    {
        RenderActiveGame(viewport, backgroundColor);
        return;
    }
    // Through the game's own Scene camera, which the stage's holds while it
    // is shown, so the game, its overlay and its gizmos are looked at from
    // where its world is; the stage's camera put back after.
    std::swap(editorCamera, modelStage.otherCamera);
    isProjectGameForced = true;
    RenderActiveGame(viewport, backgroundColor);
    isProjectGameForced = false;
    std::swap(editorCamera, modelStage.otherCamera);
}

IGame* GameHost::OpenModelStage(const std::string& directory)
{
    if (modelStage.game != nullptr && modelStage.directory == directory)
    {
        return modelStage.game.get();
    }

    // A stage of another folder is dropped first, shown or not, its camera
    // given back to the game.
    bool wasShown = modelStage.isShown;
    DropModelStage();
    modelStage.game = std::make_unique<SceneGame>();
    modelStage.directory = directory;
    LogService::Log("[GameHost] Loading the model stage from " + directory);
    modelStage.game->Load(directory);
    std::vector<ComponentField> environment;
    if (modelStage.game->ReadEnvironment(environment))
    {
        for (const ComponentField& field : environment)
        {
            if (field.name == "skyColor")
            {
                modelStage.hasBackground = ReadHexColor(field.text, modelStage.background);
            }
        }
    }
    if (wasShown)
    {
        ShowModelStage(true);
    }
    return modelStage.game.get();
}

void GameHost::ShowModelStage(bool shown)
{
    if (shown && modelStage.game == nullptr)
    {
        return;
    }
    if (shown == modelStage.isShown)
    {
        return;
    }

    // A drag or a click begun on one world does not end on the other.
    heldGizmoAxis = -1;
    activeViewportDrag = ViewportDrag::None;
    wasViewportPointerDown = false;
    isClickCandidate = false;

    std::swap(editorCamera, modelStage.otherCamera);
    if (shown && !modelStage.hasCamera)
    {
        // Its first showing: looking at the middle of its floor, where a
        // model stands, from the angle every scene opens at.
        editorCamera.Reset(glm::vec3(0.0f, 0.5f, 0.0f), 2.0f);
        modelStage.hasCamera = true;
    }
    modelStage.isShown = shown;
    LogService::Log(shown ? "[GameHost] The model stage is shown." : "[GameHost] The model stage is taken away.");
}

void GameHost::SetModelStageLook(bool hasEdges, bool isPlain)
{
    modelStage.hasEdges = hasEdges;
    modelStage.isPlain = isPlain;
}

bool GameHost::IsModelStageShown() const
{
    return modelStage.isShown;
}

bool GameHost::IsModelStageDrawn() const
{
    return modelStage.isShown && modelStage.game != nullptr && activeView == GameView::Scene;
}

void GameHost::DropModelStage()
{
    ShowModelStage(false);
    if (modelStage.game != nullptr)
    {
        modelStage.game->Unload();
        modelStage.game.reset();
    }
    modelStage.directory.clear();
    modelStage.hasCamera = false;
    modelStage.hasBackground = false;
}

std::string GameHost::ActiveGameViewNotice() const
{
    if (activeGame == nullptr)
    {
        return std::string();
    }
    // In either view while the game is still loading: neither has a picture.
    if (isGameLoading && !IsModelStageDrawn())
    {
        return std::string("No view");
    }
    // Not in the Scene view, which is the editor's surface and has its camera
    // whatever the scene holds.
    if (activeView != GameView::Game)
    {
        return std::string();
    }
    return activeGame->GameViewNotice();
}

void GameHost::SetCovered(bool covered)
{
    if (covered == isCovered)
    {
        return;
    }
    isCovered = covered;
    Contexts::Get<AudioService>()->SetGameCovered(covered);
}

GameFrame GameHost::CurrentFrame() const
{
    GameFrame frame;
    frame.view = activeView;
    UseSceneCamera(frame, editorCamera);
    frame.isPlaying = isRunning;
    frame.isCovered = isCovered;
    return frame;
}

void GameHost::NavigateSceneView()
{
    if (activeView != GameView::Scene)
    {
        activeViewportDrag = ViewportDrag::None;
        wasViewportPointerDown = false;
        isClickCandidate = false;
        return;
    }

    // Input carries the pointer the editor already resolved, so this works the
    // same whether a hand or the agent server is driving. Read through the
    // editor's side of the facade, which the game's gate does not touch:
    // navigating the workspace is not gameplay, and the gate is shut in this
    // view by definition.
    bool leftDown = Input::Editor::IsMouseDown(MouseButton::Left);
    bool middleDown = Input::Editor::IsMouseDown(MouseButton::Middle);
    bool rightDown = Input::Editor::IsMouseDown(MouseButton::Right);
    bool anyButtonDown = leftDown || middleDown || rightDown;

    // A held handle owns the pointer: no orbit, and no selection on the release
    // that ends the drag.
    if (heldGizmoAxis >= 0)
    {
        activeViewportDrag = ViewportDrag::None;
        isClickCandidate = false;
        wasViewportPointerDown = anyButtonDown;
        return;
    }

    double pointerX = Input::Editor::MouseX();
    double pointerY = Input::Editor::MouseY();
    bool isOverViewport = IsPointerOverViewport(pointerX, pointerY);

    SceneRay pointerRay;
    if (isOverViewport && Input::Editor::ScrollDelta() != 0.0 && ViewportRayAt(pointerX, pointerY, pointerRay))
    {
        editorCamera.Dolly((float)Input::Editor::ScrollDelta(), pointerRay.direction);
    }

    // A release of a press that never moved is a click, and a click is what
    // selects. Decided before the drag state below is rewritten, because that
    // is what a release clears.
    if (!anyButtonDown && wasViewportPointerDown && isClickCandidate)
    {
        PickAt(pressPointerX, pressPointerY);
    }

    if (anyButtonDown && isClickCandidate)
    {
        // Far enough from where the press landed and this was a drag, whatever
        // it does when it ends. The threshold is in window points and generous
        // enough for a hand that shakes on the way up.
        const double clickSlopPoints = 3.0;
        double movedX = pointerX - pressPointerX;
        double movedY = pointerY - pressPointerY;
        if ((movedX * movedX) + (movedY * movedY) > (clickSlopPoints * clickSlopPoints))
        {
            isClickCandidate = false;
        }
    }

    if (!anyButtonDown)
    {
        activeViewportDrag = ViewportDrag::None;
        isClickCandidate = false;
    }
    else if (!wasViewportPointerDown && isOverViewport)
    {
        // GLFW key codes. Input.h deliberately keeps GLFW out of the headers, so
        // the two shift keys are named here instead of included.
        const int leftShiftKey = 340;
        const int rightShiftKey = 344;
        bool isShiftHeld = Input::Editor::IsKeyDown(leftShiftKey) || Input::Editor::IsKeyDown(rightShiftKey);

        // Middle and right drag pan outright; the left button pans only with
        // shift, so a plain drag always orbits.
        bool wantsPan = middleDown || rightDown || (leftDown && isShiftHeld);
        activeViewportDrag = wantsPan ? ViewportDrag::Pan : ViewportDrag::Orbit;
        if (activeViewportDrag == ViewportDrag::Orbit)
        {
            editorCamera.BeginOrbit();
        }
        lastViewportPointerX = pointerX;
        lastViewportPointerY = pointerY;

        // Only a plain left press can end in a selection: the other buttons are
        // the pan, and shift+left is the pan too.
        isClickCandidate = leftDown && !wantsPan;
        pressPointerX = pointerX;
        pressPointerY = pointerY;
    }

    wasViewportPointerDown = anyButtonDown;

    if (activeViewportDrag == ViewportDrag::None)
    {
        return;
    }

    float deltaX = (float)(pointerX - lastViewportPointerX);
    float deltaY = (float)(pointerY - lastViewportPointerY);
    lastViewportPointerX = pointerX;
    lastViewportPointerY = pointerY;

    if (activeViewportDrag == ViewportDrag::Pan)
    {
        editorCamera.Pan(deltaX, deltaY, lastViewport.panelHeight);
    }
    else
    {
        editorCamera.Orbit(deltaX, deltaY);
    }
}

void GameHost::Shutdown()
{
    Clear();
    // Clear drops it with a game; with none it may still stand.
    DropModelStage();
    FrameCapture::Shutdown();

    // While the context is still current.
    if (editorOverlay != nullptr)
    {
        editorOverlay->Release();
        editorOverlay.reset();
    }

    if (renderTarget != nullptr)
    {
        renderTarget->Release();
        renderTarget.reset();
    }
    RenderTiming::Release();
    FrameTiming::Release();
    // After the last game, whose world held one of Jolt's.
    PhysicsRuntime::Shutdown();

    LogService::Log("[GameHost] Shutting down.");
}
