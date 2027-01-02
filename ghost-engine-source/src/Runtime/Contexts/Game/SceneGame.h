#pragma once

#include "Behaviour/GhostBehaviour.h"
#include "Contexts/Game/GameModule.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Game/SceneViewMatrices.h"

#include <memory>
#include <map>
#include <string>

class SceneRenderer;
class SceneService;

// The engine's world as a game: entities with components read from the
// project's scene.json, physics, the renderer, and each object's behaviour
// from the project's own module (every-project-native.md D2).
//
// A project's game derives from this — `class Game : public SceneGame {};` is
// a whole one — and its module makes it with GHOST_SCENE_GAME_MODULE below. It
// owns its world: a SceneService and the SceneRenderer that draws it, made
// with the game and gone with it, so nothing of one project's world outlives
// its game. Both are held by pointer so that this header, which every such
// project compiles, stays this small.
//
// Which view is live, where the Scene camera is pointing and what shape the
// viewport takes are not its business: GameHost owns the first two for every
// game alike, and the third is the editor's default. What is here is the
// scene's own rules — loading its entities, and that starting a run shows the
// run — and the authoring surface the editor works through.
//
// GHOST_API: a project's Game derives from it in another image, so on Windows
// its constructor, destructor and overrides are imported from the runtime's.
class GHOST_API SceneGame : public IGame
{
public:
    SceneGame();
    ~SceneGame() override;

    const char* Name() const override { return "Scene"; }

    // The behaviours of the module that made this game, which its objects'
    // Behaviour components name. GHOST_SCENE_GAME_MODULE hands them over as
    // it makes the game, before the project is loaded.
    void UseBehaviours(const ghost::ModuleBehaviours& behaviours);

    // Rebuilds the viewport from the project's scene.json. A project without one
    // gets an empty scene.
    void Load(const std::string& projectDirectory) override;
    // Keeps the folder the game saves in, for a game built on this one to
    // read (SaveDirectory).
    void UseSaveDirectory(const std::string& saveDirectory) override { savesIn = saveDirectory; }

    // The Scene view opens on what the scene draws: the box around every object
    // with a MeshRenderer, or the engine's default stage when everything fits
    // inside that, so a small scene opens exactly as it always did.
    SceneFraming Framing() const override;

    // Writes the authored scene to the project's scene.json — only when an
    // editor edit has changed it since it was loaded or last saved, and never
    // for an edit made during a run, which Stop takes back.
    void Save(const std::string& projectDirectory) override;

    // The authoring surface, answered from SceneService's registry. Entities are
    // addressed by NameComponent::name, which is what survives the
    // registry.clear() every ApplyScene performs.
    bool Pick(const SceneRay& ray, std::string& outName) const override;
    bool ReadBounds(const std::string& name, ObjectBounds& outBounds) const override;
    // An object's Animator, by its name (skeletal-animation.md M5).
    bool PlayClip(const std::string& name, const std::string& clip, float fadeSeconds, float speed, bool loop,
                  std::string& outProblem) override;
    bool ReadAnimator(const std::string& name, ObjectAnimator& outAnimator) const override;
    bool ReadJoint(const std::string& name, const std::string& joint, ObjectTransform& outTransform) const override;
    // Its joints held and written over the clip (inverse-kinematics.md M3).
    bool ReachJoint(const std::string& name, const ObjectJointReach& reach, std::string& outProblem) override;
    bool WriteJoint(const std::string& name, const ObjectJointWrite& write, std::string& outProblem) override;
    bool ClearJoints(const std::string& name, const std::vector<std::string>& joints, std::string& outProblem) override;
    bool SpringJoint(const std::string& name, const ObjectJointSpring& spring, std::string& outProblem) override;
    bool ClearSprings(const std::string& name, const std::string& joint, std::string& outProblem) override;
    bool ReadColliderBounds(const std::string& name, ObjectBounds& outBounds) const override;
    bool ReadTransform(const std::string& name, ObjectTransform& outTransform) const override;
    void WriteTransform(const std::string& name, const ObjectTransform& transform) override;
    bool ReadLocalTransform(const std::string& name, ObjectTransform& outTransform) const override;
    void WriteLocalTransform(const std::string& name, const ObjectTransform& transform) override;
    void ListObjects(std::vector<std::string>& outNames) const override;
    bool ReadParent(const std::string& name, std::string& outParent) const override;
    bool IsRunObject(const std::string& name) const override;
    unsigned long long ObjectsVersion() const override;
    bool SetParent(const std::string& name, const std::string& parent, std::string& outProblem) override;
    bool CanRename(const std::string& name) const override;
    bool RenameObject(const std::string& name, const std::string& newName) override;
    // An object of the authored scene may be deleted; one the run spawned is
    // the run's, and Stop takes it away. Its children go with it. The restore
    // is each object as the scene file writes it, and its place in the scene's
    // order.
    bool CanDeleteObject(const std::string& name) const override;
    bool DeleteObject(const std::string& name, std::string& outRestore) override;
    bool RestoreObject(const std::string& restore) override;
    // A made object is read as the scene file reads one and added to the end
    // of the authored scene; a copy is the authored object, behaviour fields
    // and all, and its children copied with it, put right after it. Neither is
    // the run's alone: during a run the editor does not save it and Stop takes
    // it away, as any edit.
    bool CreateObject(const std::string& objectJson, std::string& outName, std::string& outProblem) override;
    bool DuplicateObject(const std::string& name, std::string& outName, std::string& outProblem) override;
    // A shown object is read as a made one is and spawned (SceneService::
    // SpawnEntity), so the authored scene, and the file, never hear of it.
    bool ShowObject(const std::string& objectJson, std::string& outName, std::string& outProblem) override;
    bool HideObject(const std::string& name) override;

    // The components of components.md, as inspector fields: MeshRenderer (its
    // mesh, colour, texture and material), Collider (its shape and bounce),
    // Rigidbody (mass, velocity, kinematic) and Behaviour (its source, shown and
    // not edited — C++ is written in the project's files). A Behaviour cannot be
    // added from the menu for that reason, only removed, and put back by an undo.
    bool ReadComponents(const std::string& name, std::vector<ObjectComponent>& outComponents) const override;
    std::vector<std::string> AddableComponents(const std::string& name) const override;
    bool WriteComponent(const std::string& name, const ObjectComponent& component) override;
    bool AddComponent(const std::string& name, const std::string& type) override;
    bool RemoveComponent(const std::string& name, const std::string& type) override;

    // The scene's environment as the settings popup and its commands edit it:
    // its sky colour, "#RRGGBB" or empty for the editor's own scene background,
    // and its lighting, a choice of "raster" or "pathTraced".
    bool ReadEnvironment(std::vector<ComponentField>& outFields) const override;
    bool ReadInterpolatedCamera(glm::mat4& outView, glm::mat4& outProjection) const override;
    // The camera the renderer drew the last frame through, in either view.
    bool ReadDrawnCamera(glm::mat4& outView, glm::mat4& outProjection) const override;
    void RenderUiLayer(const GameViewport& viewport) override;
    bool WriteEnvironment(const std::vector<ComponentField>& fields) override;

    // The authored transforms, and putting them back. SceneService holds them:
    // the entities are its, and restoring them by name is the only way that
    // survives an id the registry has recycled.
    void Snapshot() override;
    void Restore() override;

    void Update(float deltaTime, const GameFrame& frame) override;
    bool PreviewObject(const std::string& name, float deltaTime) override;
    void Render(const GameViewport& viewport, const GameFrame& frame) override;

    // The entity's Camera component and where its Transform puts it.
    bool ReadCamera(const std::string& name, ObjectCamera& outCamera) const override;

    // "No camera" for a Game view with nothing to draw it through, so an
    // empty picture says why it is empty; the editor draws the words.
    std::string GameViewNotice() const override;

protected:
    // The world, for a game that adds to what SceneGame does with it.
    SceneService& Scene() { return *scene; }
    const SceneService& Scene() const { return *scene; }

    // Says the authored scene has changed and is to be written by the next
    // Save — for a game that changes it itself (SceneService's
    // AddAuthoredEntity and the rest). An edit made during the editor's run is
    // the run's only and is never written; Stop takes it back.
    void MarkEdited();

    // Called after anything changes the authored scene from outside the game:
    // every edit the editor makes through the authoring calls above (and so
    // every undo and redo, which are made of them), the scene being loaded,
    // and Stop putting it back. A game that derives a world of its own from
    // its objects — a road network from its Road objects — builds it again
    // here. Not called for the game's own writes, which it knows of already.
    virtual void OnAuthoredSceneChanged() {}

    // The camera the world was last drawn through (SceneViewMatrices.h).
    const SceneViewMatrices& LastSceneView() const;

    // Where this game keeps its saves (IGame::UseSaveDirectory, E7); empty
    // before Load.
    const std::string& SaveDirectory() const { return savesIn; }

private:
    std::string savesIn;
    std::unique_ptr<SceneService> scene;
    std::unique_ptr<SceneRenderer> renderer;
    bool hasUnsavedEdits = false;
    // Between Snapshot and Restore: an edit then is the run's world's only.
    bool isRunUndoable = false;
    // The last look each object's GroundLayer refused, by object, so a write
    // refused again for the same reason (a row typed into, written each
    // frame) is logged once; gone at the next write it takes.
    std::map<std::string, std::string> groundLayerRefusals;
};

// Makes a project's module a game that is a SceneGame: the module's entry
// points (GameModule.h), with the game handed the behaviours this module
// registered (GHOST_BEHAVIOUR) as it is made. One line, once per module:
//
//     GHOST_SCENE_GAME_MODULE(Game, "Game")
#define GHOST_SCENE_GAME_MODULE(GameType, displayNameText) \
    GHOST_BEHAVIOUR_HOST_DEFINITION \
    namespace \
    { \
        IGame* GhostMakeSceneGame() \
        { \
            GameType* game = new GameType(); \
            game->UseBehaviours(GHOST_MODULE_BEHAVIOURS); \
            return game; \
        } \
    } \
    GHOST_GAME_MODULE_MADE_BY(GhostMakeSceneGame, displayNameText)
