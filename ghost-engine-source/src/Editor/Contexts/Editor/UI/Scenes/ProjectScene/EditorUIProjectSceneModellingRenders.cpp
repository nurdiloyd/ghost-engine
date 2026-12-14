// The objects' models drawn for their nodes (modelling-pipeline.md M6): each
// object's node on the Modelling objects' map shows its model as it is now,
// drawn by the engine in the model stage's light (D8), in place of the look it
// was drawn from. A model is drawn once a version, into a picture of the
// editor's own (Constants::ModelViewDir()/renders/, never the project's
// folder), and only while the objects' map is open: one object a few frames
// apart, each whole in one frame, with a stage of its own, so nothing of the
// drawing outlives the frame it was made in and nothing the game or the
// panel's own stage shows is touched.

#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"
#include "Contexts/Editor/UI/Scenes/ProjectScene/ModelFileBox.h"

#include "Contexts/Contexts.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/EditorCamera.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/GameRenderTarget.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Game/PictureCompleteness.h"
#include "Contexts/Game/SceneGame.h"
#include "Contexts/Game/WorldConstants.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Bridges/IGLBridge.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/GLProgram.h"
#include "Infrastructure/ShrunkPng.h"

#include <glad/glad.h>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    // The picture's size in pixels: about as wide for its height as a node's
    // picture box, twice its width on a wide window.
    constexpr int RenderWidth = 640;
    constexpr int RenderHeight = 340;
    // One model drawn at most this often, so a map of many new models fills
    // in over a few seconds rather than holding one frame for all of them.
    const auto RenderEvery = std::chrono::milliseconds(300);
    // Frames drawn for one picture at most: a frame asks for the textures of
    // the meshes the one before brought in.
    constexpr int MostDrawsForWhole = 6;
    // The angles the model stage shows a model from (view_model): a little to
    // its right, a little above.
    constexpr float RenderYawDegrees = 35.0f;
    constexpr float RenderPitchDegrees = 18.0f;
    // The room left around the model, of its own size.
    constexpr float RenderMargin = 1.08f;
    // Raised when what the pictures show of the same model changes, so the
    // ones drawn before are drawn again: 2, the model stood on the stage's
    // floor, its foot sunk 5 cm before.
    const std::string RenderRevision = "r2";

    std::string TextOf(const nlohmann::json& object, const char* key)
    {
        if (!object.is_object() || !object.contains(key) || !object[key].is_string())
        {
            return std::string();
        }
        return object[key].get<std::string>();
    }

    // A name for the project's folder that stays the same from one run to
    // the next: its own name and an FNV-1a of its whole path.
    std::string ProjectKey(const std::string& projectDirectory)
    {
        std::uint64_t hash = 1469598103934665603ULL;
        for (unsigned char character : projectDirectory)
        {
            hash ^= character;
            hash *= 1099511628211ULL;
        }
        char hex[17];
        std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(hash));
        std::string name = std::filesystem::path(projectDirectory).filename().string();
        return (name.empty() ? std::string("project") : name) + "-" + std::string(hex).substr(0, 8);
    }

    std::filesystem::path RendersFolder(const std::string& projectDirectory)
    {
        return std::filesystem::path(Constants::ModelViewDir()) / "renders" / ProjectKey(projectDirectory);
    }

    // The model's place in the picture: looked at from the stage's angles,
    // from just far enough back for every corner of its box to be inside the
    // picture.
    SceneCamera CameraFor(const ObjectBounds& bounds)
    {
        EditorCamera turntable;
        turntable.Place(bounds.center, RenderYawDegrees, RenderPitchDegrees, 10.0f);
        glm::vec3 towardEye = glm::normalize(turntable.EyePosition() - bounds.center);
        glm::vec3 forward = -towardEye;
        glm::vec3 right = glm::normalize(glm::cross(forward, turntable.UpDirection()));
        glm::vec3 up = glm::cross(right, forward);

        float tangentVertical = std::tan(glm::radians(World::CameraFovDegrees) * 0.5f);
        float tangentHorizontal = tangentVertical * static_cast<float>(RenderWidth) / static_cast<float>(RenderHeight);
        float distance = 0.0f;
        float radius = 0.0f;
        for (int corner = 0; corner < 8; ++corner)
        {
            glm::vec3 sign((corner & 1) ? 1.0f : -1.0f, (corner & 2) ? 1.0f : -1.0f, (corner & 4) ? 1.0f : -1.0f);
            glm::vec3 offset = bounds.rotation * (bounds.halfExtents * sign);
            float across = std::abs(glm::dot(offset, right)) * RenderMargin;
            float high = std::abs(glm::dot(offset, up)) * RenderMargin;
            float nearer = glm::dot(offset, towardEye);
            distance = std::max(distance, nearer + across / tangentHorizontal);
            distance = std::max(distance, nearer + high / tangentVertical);
            radius = std::max(radius, glm::length(offset));
        }
        distance = std::max(distance, 0.05f);

        SceneCamera camera;
        camera.focusPoint = bounds.center;
        camera.eyePosition = bounds.center + towardEye * distance;
        camera.upDirection = turntable.UpDirection();
        camera.verticalFovDegrees = World::CameraFovDegrees;
        camera.nearPlane = std::clamp((distance - radius) * 0.5f, 0.005f, World::CameraNear);
        camera.farPlane = World::CameraFar;
        return camera;
    }

    // "#RRGGBB" as a clear's colour, the stage's sky; grey for anything else.
    glm::vec4 ClearColorOf(const std::string& text)
    {
        unsigned int value = 0;
        if (text.size() != 7 || text[0] != '#' || std::sscanf(text.c_str() + 1, "%6x", &value) != 1)
        {
            return glm::vec4(0.73f, 0.74f, 0.76f, 1.0f);
        }
        return glm::vec4(((value >> 16) & 0xFF) / 255.0f, ((value >> 8) & 0xFF) / 255.0f, (value & 0xFF) / 255.0f,
                         1.0f);
    }

    // What drawing one picture needs and gives back, made and let go of in
    // the frame it is drawn in.
    struct RenderJob
    {
        std::filesystem::path model;
        std::filesystem::path picture;
        std::string meshName;
        std::filesystem::path meshCopy;
    };

    // The model drawn on its own stage and written as a PNG. False with why.
    bool DrawModel(const RenderJob& job, const std::string& stageDirectory, std::string& outProblem)
    {
        AssetService* assets = Contexts::Get<AssetService>();
        IGLBridge* bridge = Contexts::Get<WindowService>()->GetBridge();

        SceneGame stage;
        stage.Load(stageDirectory);
        glm::vec4 clearColor = ClearColorOf(std::string());
        std::vector<ComponentField> environment;
        if (stage.ReadEnvironment(environment))
        {
            for (const ComponentField& field : environment)
            {
                if (field.name == "skyColor")
                {
                    clearColor = ClearColorOf(field.text);
                }
            }
        }

        // Stood on the floor, as view_model stands it.
        ModelFileBox box;
        float lifted = ReadModelFileBox(job.model, box) ? box.LiftOntoFloor() : 0.0f;
        nlohmann::json object = {
            {"name", "Model"},
            {"components",
             nlohmann::json::array({{{"type", "Transform"}, {"x", 0.0}, {"y", lifted}, {"z", 0.0}},
                                    {{"type", "MeshRenderer"}, {"mesh", job.meshName}, {"color", "#FFFFFF"}}})}};
        std::string shownName;
        if (!stage.ShowObject(object.dump(), shownName, outProblem))
        {
            outProblem = "The stage did not take the model: " + outProblem;
            return false;
        }

        // Its own framebuffer for the picture to be presented into, so nothing
        // of it reaches the window.
        GLint previousDrawFramebuffer = 0;
        GLint previousReadFramebuffer = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDrawFramebuffer);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousReadFramebuffer);
        GLuint presentColor = 0;
        GLuint presentFramebuffer = 0;
        glGenRenderbuffers(1, &presentColor);
        glBindRenderbuffer(GL_RENDERBUFFER, presentColor);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, RenderWidth, RenderHeight);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glGenFramebuffers(1, &presentFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, presentFramebuffer);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, presentColor);

        GameRenderTarget target;
        GameViewport viewport;
        viewport.framebufferWidth = RenderWidth;
        viewport.framebufferHeight = RenderHeight;
        viewport.panelWidth = static_cast<float>(RenderWidth);
        viewport.panelHeight = static_cast<float>(RenderHeight);
        GameFrame frame;
        frame.view = GameView::Scene;
        frame.isPlaying = false;

        // Drawn until a frame is whole, every mesh and texture it asked for
        // read at once between: true when the last one was.
        auto drawUntilWhole = [&]() -> bool
        {
            for (int draw = 0; draw < MostDrawsForWhole; ++draw)
            {
                stage.Update(0.0f, frame);
                if (!target.Begin(RenderWidth, RenderHeight, clearColor))
                {
                    return false;
                }
                PictureCompleteness::BeginFrame();
                stage.Render(viewport, frame);
                PictureCompleteness::EndFrame();
                target.Present(0, 0, RenderWidth, RenderHeight);
                if (PictureCompleteness::WasLastFrameWhole())
                {
                    return true;
                }
                assets->LoadRequestedAssetsNow();
            }
            return false;
        };

        // First from where the stage would look at a model of a metre, for its
        // mesh to be read; then from where its box is all in the picture.
        ObjectBounds provisional;
        provisional.center = glm::vec3(0.0f, 0.5f, 0.0f);
        provisional.halfExtents = glm::vec3(0.5f);
        frame.sceneCamera = CameraFor(provisional);
        bool isWhole = drawUntilWhole();
        ObjectBounds bounds;
        if (isWhole && stage.ReadBounds(shownName, bounds))
        {
            frame.sceneCamera = CameraFor(bounds);
            isWhole = drawUntilWhole();
        }
        else if (isWhole)
        {
            outProblem = "The model's size could not be read.";
            isWhole = false;
        }
        else
        {
            outProblem = "The model's picture was not whole after " + std::to_string(MostDrawsForWhole) + " draws.";
        }

        std::vector<unsigned char> rgb;
        int width = 0;
        int height = 0;
        std::vector<unsigned char> png;
        int pngWidth = 0;
        int pngHeight = 0;
        bool isWritten = false;
        if (isWhole && target.ReadPresented(rgb, width, height) &&
            EncodeShrunkPng(rgb, width, height, width, png, pngWidth, pngHeight))
        {
            std::filesystem::path partial = job.picture;
            partial += ".new";
            {
                std::ofstream out(partial, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
                isWritten = out.good();
            }
            std::error_code error;
            if (isWritten)
            {
                std::filesystem::rename(partial, job.picture, error);
                isWritten = !error;
            }
            if (!isWritten)
            {
                std::filesystem::remove(partial, error);
                outProblem = "The picture could not be written: " + job.picture.string() + ".";
            }
        }
        else if (isWhole)
        {
            outProblem = "The picture could not be read back.";
        }

        // Everything given back, and the GL as the editor's frame had it, as
        // GameHost leaves it after a game's picture.
        target.Release();
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(previousDrawFramebuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousReadFramebuffer));
        glDeleteFramebuffers(1, &presentFramebuffer);
        glDeleteRenderbuffers(1, &presentColor);
        int framebufferWidth = 0;
        int framebufferHeight = 0;
        bridge->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
        bridge->DisableScissor();
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        bridge->Viewport(0, 0, framebufferWidth, framebufferHeight);
        glUseProgram(0);
        return isWritten;
    }
}

std::string EditorUIProjectScene::ModellingRenderFor(const std::string& object) const
{
    std::map<std::string, ModellingPanel::Render>::const_iterator found = modelling.renders.find(object);
    if (found == modelling.renders.end() || !found->second.isMade)
    {
        return std::string();
    }
    return found->second.picture;
}

void EditorUIProjectScene::UpdateModellingRenders()
{
    // Only while the objects' map is what is shown, and never over a running
    // game, whose frames a drawing would hold.
    GameHost* gameHost = Contexts::Get<GameHost>();
    if (!modelling.isOpen || !modelling.chosenObject.empty() || !modelling.hasList || modelling.project.empty() ||
        gameHost == nullptr || gameHost->IsRunning() || GLProgram::IsWarmingUp())
    {
        return;
    }
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (modelling.lastRenderAt != std::chrono::steady_clock::time_point() && now - modelling.lastRenderAt < RenderEvery)
    {
        return;
    }

    // Which picture each object's model has, checked on the disk once a
    // version; the first with none is drawn.
    std::filesystem::path folder = RendersFolder(modelling.project);
    std::string chosen;
    nlohmann::json chosenModel;
    std::string chosenRoot;
    for (const nlohmann::json& object : modelling.objects)
    {
        std::string name = TextOf(object, "name");
        const nlohmann::json model = object.value("model", nlohmann::json());
        std::string relative = TextOf(model, "path");
        if (name.empty() || relative.empty())
        {
            continue;
        }
        std::string version = model.contains("version") ? model["version"].dump() : "0";
        ModellingPanel::Render& render = modelling.renders[name];
        if (render.version != version)
        {
            render = ModellingPanel::Render();
            render.version = version;
        }
        if (!render.isChecked)
        {
            render.picture = (folder / (name + "-" + version + "-" + RenderRevision + ".png")).generic_string();
            std::error_code error;
            render.isMade = std::filesystem::is_regular_file(render.picture, error);
            render.isChecked = true;
        }
        if (render.isMade || render.hasFailed || !chosen.empty())
        {
            continue;
        }
        chosen = name;
        chosenModel = model;
        chosenRoot = object.contains("where") ? TextOf(object["where"], "root") : modelling.project;
    }
    if (chosen.empty())
    {
        return;
    }

    ModellingPanel::Render& render = modelling.renders[chosen];
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    std::string problem;
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    std::string stageDirectory = WriteModelStage(problem);

    // The model copied into the editor's own asset root under a name of its
    // version, so the project's files are not touched and a later version is
    // a mesh of its own; the copy goes once it is drawn.
    RenderJob job;
    job.model = std::filesystem::path(chosenRoot) / TextOf(chosenModel, "path");
    job.picture = render.picture;
    job.meshName = "renders/" + ProjectKey(modelling.project) + "/" + chosen + "-" + render.version + ".glb";
    job.meshCopy = folder / (chosen + "-" + render.version + ".glb");
    bool isDrawn = false;
    if (!stageDirectory.empty())
    {
        std::filesystem::copy_file(job.model, job.meshCopy, std::filesystem::copy_options::overwrite_existing, error);
        if (error)
        {
            problem = "The model could not be copied to be drawn: " + error.message() + ".";
        }
        else
        {
            AssetService* assets = Contexts::Get<AssetService>();
            assets->AddAssetRoot(Constants::ModelViewDir());
            assets->RescanAssets();
            isDrawn = DrawModel(job, stageDirectory, problem);
        }
        std::filesystem::remove(job.meshCopy, error);
    }

    modelling.lastRenderAt = std::chrono::steady_clock::now();
    modelling.lastRenderMilliseconds =
        std::chrono::duration<double, std::milli>(modelling.lastRenderAt - started).count();
    if (!isDrawn)
    {
        render.hasFailed = true;
        modelling.lastRenderProblem = chosen + ": " + problem;
        LogService::Log("[Modelling] " + chosen + "'s model could not be drawn for its node: " + problem);
        return;
    }
    render.isMade = true;
    ++modelling.rendersDrawn;

    // The pictures of its earlier versions go.
    std::string prefix = chosen + "-";
    std::string kept = std::filesystem::path(render.picture).filename().string();
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(folder, error))
    {
        std::string file = entry.path().filename().string();
        if (file != kept && file.compare(0, prefix.size(), prefix) == 0 && entry.path().extension() == ".png")
        {
            std::error_code removeError;
            std::filesystem::remove(entry.path(), removeError);
        }
    }
    LogService::Log("[Modelling] Drew " + chosen + "'s model for its node in " +
                    std::to_string(static_cast<int>(modelling.lastRenderMilliseconds)) + " ms.");
}
