// The editor's commands (editor-commands.md): what its keys, the agent server
// and any other front end run, each a thin call to the method its button or
// key already calls, so that a command and a click cannot do different
// things. Kept out of EditorUIProjectScene.cpp, which draws.

#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"

#include "BendGUI.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/Builder/DevRibbon.h"
#include "Contexts/Editor/Builder/ExportRunner.h"
#include "Contexts/Editor/Tabs/TabService.h"
#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/Builder/UnbuiltGame.h"
#include "Contexts/Editor/Services/LocalDataService.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Editor/Services/UpdateService.h"
#include "Contexts/Editor/UI/EditorUI.h"
#include "Contexts/Editor/UI/Scenes/ExportScene/EditorUIExportScene.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/GameHostCommands.h"
#include "Contexts/Game/SunPosition.h"
#include "Contexts/Services/AgentServer.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/FrameTiming.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/RayTracingService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/Input.h"
#include "Infrastructure/Rotation.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>

namespace
{
    // Milliseconds as the log writes them: two decimals.
    std::string FormatMilliseconds(double milliseconds)
    {
        char text[32];
        std::snprintf(text, sizeof(text), "%.2f", milliseconds);
        return text;
    }

    // GLFW key codes. Input.h keeps GLFW out of the headers, so they are named
    // here, as the Scene view's navigation names its modifiers.
    const int LeftShiftKey = 340;
    const int RightShiftKey = 344;
    const int LeftAltKey = 342;
    const int RightAltKey = 346;
    const int BackspaceKey = 259;
    const int DeleteKey = 261;
    const int BKey = 66;
    const int DKey = 68;
    const int EKey = 69;
    const int FKey = 70;
    const int KKey = 75;
    const int MKey = 77;
    const int OKey = 79;
    const int RKey = 82;
    const int SKey = 83;
    const int WKey = 87;
    const int UKey = 85;
    const int YKey = 89;
    const int ZKey = 90;

#ifdef __APPLE__
    const char* ChordKeyLabel = "Cmd";
    const char* AltKeyLabel = "Option";
#else
    const char* ChordKeyLabel = "Ctrl";
    const char* AltKeyLabel = "Alt";
#endif

    nlohmann::json VectorJson(const glm::vec3& vector)
    {
        return nlohmann::json::array({vector.x, vector.y, vector.z});
    }

    // An argument property: its JSON type and what it means.
    nlohmann::json Property(const std::string& type, const std::string& description)
    {
        return {{"type", type}, {"description", description}};
    }

    nlohmann::json Schema(const nlohmann::json& properties, const std::vector<std::string>& required = {})
    {
        nlohmann::json schema = {{"type", "object"}, {"properties", properties}};
        if (!required.empty())
        {
            schema["required"] = required;
        }
        return schema;
    }

    // Whether the game lists an object by this name. Selecting one it does not
    // list would leave an inspector of nothing.
    bool GameListsObject(IGame* game, const std::string& name, std::vector<std::string>& outNames)
    {
        game->ListObjects(outNames);
        return std::find(outNames.begin(), outNames.end(), name) != outNames.end();
    }

    // At most this many names come back with "no object is named": enough to
    // pick from, not a city's worth.
    const size_t MaximumNamesInAnswer = 100;

    // The answer for a name the game does not list, with the names it does.
    void FailNoSuchObject(CommandReply& reply, const std::string& objectName, std::vector<std::string> names)
    {
        names.resize(std::min(names.size(), MaximumNamesInAnswer));
        reply.Fail("No object is named \"" + objectName + "\".", {{"objects", names}});
    }

    // [x, y, z] as three numbers, or false with why not.
    bool ReadVector(const nlohmann::json& value, const std::string& argumentName, glm::vec3& outVector,
                    std::string& outProblem)
    {
        if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() ||
            !value[2].is_number())
        {
            outProblem = "\"" + argumentName + "\" must be three numbers, [x, y, z], not " + value.dump();
            return false;
        }
        outVector = glm::vec3(value[0].get<float>(), value[1].get<float>(), value[2].get<float>());
        return true;
    }

    nlohmann::json QuaternionJson(const glm::quat& rotation)
    {
        return {{"x", rotation.x}, {"y", rotation.y}, {"z", rotation.z}, {"w", rotation.w}};
    }

    nlohmann::json TransformJson(const ObjectTransform& transform)
    {
        // Adding zero turns the -0 an angle's arithmetic leaves into 0, which is
        // what the Inspector shows too.
        glm::vec3 eulerDegrees =
            RotationMath::EulerDegreesFromRotation(RotationMath::FromQuat(transform.rotation)) + glm::vec3(0.0f);
        return {{"position", VectorJson(transform.position)},
                {"rotation", QuaternionJson(transform.rotation)},
                {"eulerDegrees", VectorJson(eulerDegrees)},
                {"scale", VectorJson(transform.scale)}};
    }

    std::string FieldKindName(ComponentField::Kind kind)
    {
        switch (kind)
        {
        case ComponentField::Kind::Number:
            return "number";
        case ComponentField::Kind::Text:
            return "text";
        case ComponentField::Kind::Toggle:
            return "toggle";
        case ComponentField::Kind::Choice:
            return "choice";
        case ComponentField::Kind::Color:
            return "color";
        case ComponentField::Kind::ReadOnly:
        default:
            return "readOnly";
        }
    }

    nlohmann::json FieldValue(const ComponentField& field)
    {
        switch (field.kind)
        {
        case ComponentField::Kind::Number:
            return field.number;
        case ComponentField::Kind::Toggle:
            return field.toggle;
        default:
            return field.text;
        }
    }

    nlohmann::json ComponentJson(const ObjectComponent& component)
    {
        nlohmann::json fields = nlohmann::json::array();
        for (const ComponentField& field : component.fields)
        {
            nlohmann::json described = {{"name", field.name},
                                        {"kind", FieldKindName(field.kind)},
                                        {"value", FieldValue(field)}};
            if (field.kind == ComponentField::Kind::Choice)
            {
                described["choices"] = field.choices;
            }
            if (!field.group.empty())
            {
                described["group"] = field.group;
            }
            if (field.HasRange())
            {
                described["range"] = EditorUIProjectScene::RangeText(field);
            }
            fields.push_back(described);
        }
        return {{"type", component.type}, {"fields", fields}};
    }

    // One object as get_object answers it, and as the commands that make one
    // answer with what they made.
    nlohmann::json DescribeObject(GameHost& gameHost, IGame& game, const std::string& objectName)
    {
        nlohmann::json described;
        described["name"] = objectName;
        described["selected"] = (gameHost.SelectedObject() == objectName);
        described["canRename"] = game.CanRename(objectName);

        ObjectTransform transform;
        if (game.ReadTransform(objectName, transform))
        {
            described["transform"] = TransformJson(transform);
        }
        // A child's own Transform, in its parent's space, beside the world's
        // above, as Unity's inspector shows it; and its parent and children.
        if (game.IsRunObject(objectName))
        {
            described["run"] = true;
        }
        std::string parent;
        if (game.ReadParent(objectName, parent))
        {
            described["parent"] = parent;
            ObjectTransform local;
            if (game.ReadLocalTransform(objectName, local))
            {
                described["localTransform"] = TransformJson(local);
            }
        }
        std::vector<std::string> names;
        game.ListObjects(names);
        nlohmann::json children = nlohmann::json::array();
        for (const std::string& other : names)
        {
            std::string otherParent;
            if (game.ReadParent(other, otherParent) && otherParent == objectName)
            {
                children.push_back(other);
            }
        }
        if (!children.empty())
        {
            described["children"] = children;
        }
        ObjectBounds bounds;
        if (game.ReadBounds(objectName, bounds))
        {
            described["bounds"] = {{"center", VectorJson(bounds.center)},
                                   {"halfExtents", VectorJson(bounds.halfExtents)},
                                   {"rotation", QuaternionJson(bounds.rotation)}};
        }

        nlohmann::json components = nlohmann::json::array();
        std::vector<ObjectComponent> read;
        if (game.ReadComponents(objectName, read))
        {
            for (const ObjectComponent& component : read)
            {
                components.push_back(ComponentJson(component));
            }
        }
        described["components"] = components;
        described["addableComponents"] = game.AddableComponents(objectName);
        return described;
    }

    // Why an export cannot start now: one is running, or the last one is over
    // and its screen is still saying how it ended, which it does for up to 3 s
    // (EditorUIExportScene) before another may start.
    std::string ExportBusyReason()
    {
        return EditorUIExportScene::ReadOutcome().isOver
                   ? std::string("The last export's screen is still up (it closes within 3 s); try again then.")
                   : std::string("An export is already running.");
    }

    // "#RRGGBB", the '#' optional: what the Adjust popup takes.
    bool IsHexColor(const std::string& text)
    {
        size_t digitsStart = (!text.empty() && text[0] == '#') ? 1 : 0;
        if (text.size() - digitsStart != 6)
        {
            return false;
        }
        for (size_t index = digitsStart; index < text.size(); ++index)
        {
            if (std::isxdigit(static_cast<unsigned char>(text[index])) == 0)
            {
                return false;
            }
        }
        return true;
    }
}

EditorUIProjectScene::~EditorUIProjectScene()
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    for (const std::string& name : registeredCommands)
    {
        registry->Unregister(name);
    }
    registry->RemoveStateSection("editor");
    // The map's state and D9's hook read this scene, which is going.
    registry->RemoveStateSection("flow");
    registry->SetBeforeRun(nullptr);
}

std::string EditorUIProjectScene::ProjectUnavailability() const
{
    if (ui.activeSceneType != EditorScene::Project || Contexts::Get<GameHost>()->ActiveGame() == nullptr)
    {
        return "No project is open.";
    }
    return "";
}

void EditorUIProjectScene::RegisterCommands()
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    GameHost* gameHost = Contexts::Get<GameHost>();

    // Every command here needs a project open, unless it says otherwise.
    auto add = [this, registry](const CommandSpec& spec, CommandRegistry::Handler handler,
                                CommandRegistry::Availability availability = nullptr)
    {
        if (!availability)
        {
            availability = [this]()
            {
                return ProjectUnavailability();
            };
        }
        registry->Register(spec, std::move(handler), std::move(availability));
        registeredCommands.push_back(spec.name);
    };

    // The modelling pipeline's, beside the rest (EditorUIProjectSceneModelling.cpp).
    RegisterModellingCommands(add);
    RegisterProjectSettingsCommands(add);

    // --- Selection and the Scene camera ---

    CommandSpec selectObject;
    selectObject.name = "select_object";
    selectObject.description = "Select an object by its name, as a click on its row in the Hierarchy does; an "
                               "empty name clears the selection. list_objects names every object.";
    selectObject.category = "selection";
    selectObject.inputSchema = Schema({{"object", Property("string", "The object's name, exactly; \"\" to clear.")}},
                                      {"object"});
    add(selectObject, [gameHost](const nlohmann::json& args, CommandReply reply)
    {
        std::string objectName = args["object"].get<std::string>();
        if (objectName.empty())
        {
            gameHost->SelectObject("");
            reply.Succeed("Selection cleared.", {{"selection", nullptr}});
            return;
        }

        std::vector<std::string> names;
        if (!GameListsObject(gameHost->ActiveGame(), objectName, names))
        {
            names.resize(std::min(names.size(), MaximumNamesInAnswer));
            reply.Fail("No object is named \"" + objectName + "\".", {{"objects", names}});
            return;
        }

        gameHost->SelectObject(objectName);
        reply.Succeed("Selected " + objectName + ".", {{"selection", objectName}});
    });

    CommandSpec focusSelection;
    focusSelection.name = "focus_selection";
    focusSelection.description = "Frame the selection in the Scene view: the camera centres it in what the side "
                                 "panel leaves of the viewport and backs off until it fits, keeping its angle. "
                                 "Given an object, selects it first. Needs the Scene view.";
    focusSelection.category = "camera";
    focusSelection.inputSchema =
        Schema({{"object", Property("string", "An object to select and frame; the selection when left out.")}});
    add(focusSelection,
        [this, gameHost](const nlohmann::json& args, CommandReply reply)
        {
            if (args.contains("object"))
            {
                std::string objectName = args["object"].get<std::string>();
                std::vector<std::string> names;
                if (!GameListsObject(gameHost->ActiveGame(), objectName, names))
                {
                    names.resize(std::min(names.size(), MaximumNamesInAnswer));
                    reply.Fail("No object is named \"" + objectName + "\".", {{"objects", names}});
                    return;
                }
                gameHost->SelectObject(objectName);
            }

            std::string selected = gameHost->SelectedObject();
            if (selected.empty())
            {
                reply.Fail("Nothing is selected.");
                return;
            }
            if (!gameHost->FocusSelection())
            {
                reply.Fail("The game cannot say where " + selected + " is.");
                return;
            }

            const EditorCamera& camera = gameHost->SceneViewCamera();
            reply.Succeed("Focused: " + selected + ".",
                          {{"selection", selected},
                           {"sceneCamera", {{"focus", VectorJson(camera.FocusPoint())},
                                            {"eye", VectorJson(camera.EyePosition())},
                                            {"distance", camera.Distance()}}}});
        },
        [this, gameHost]()
        {
            std::string unavailable = ProjectUnavailability();
            if (!unavailable.empty())
            {
                return unavailable;
            }
            if (gameHost->ActiveView() != GameView::Scene)
            {
                return std::string("The Scene view is not showing: set_view scene first.");
            }
            return std::string();
        });

    CommandSpec setGizmoMode;
    setGizmoMode.name = "set_gizmo_mode";
    setGizmoMode.description = "Choose what dragging the selection's gizmo does in the Scene view: move it, "
                               "rotate it or scale it, as the inspector's Move, Rotate and Scale buttons do.";
    setGizmoMode.category = "selection";
    setGizmoMode.inputSchema = Schema(
        {{"mode", {{"type", "string"}, {"enum", {"move", "rotate", "scale"}}, {"description", "What the handles do."}}}},
        {"mode"});
    add(setGizmoMode, [gameHost](const nlohmann::json& args, CommandReply reply)
    {
        GizmoMode mode = GizmoMode::Move;
        GizmoModeFromName(args["mode"].get<std::string>(), mode);
        gameHost->SetGizmoMode(mode);
        reply.Succeed("The gizmo will " + GizmoModeName(mode) + ".", {{"gizmoMode", GizmoModeName(mode)}});
    });

    CommandSpec setView;
    setView.name = "set_view";
    setView.description = "Show the Scene view (the editor's camera, the Hierarchy and the Inspector) or the Game "
                          "view (the game's own camera, as a player sees it), as the toggle in the top bar does.";
    setView.category = "camera";
    setView.inputSchema = Schema(
        {{"view", {{"type", "string"}, {"enum", {"scene", "game"}}, {"description", "Which view to show."}}}},
        {"view"});
    add(setView, [gameHost](const nlohmann::json& args, CommandReply reply)
    {
        GameView view = GameView::Scene;
        GameViewFromName(args["view"].get<std::string>(), view);
        gameHost->SetActiveView(view);
        reply.Succeed("Showing the " + GameViewName(view) + " view.", {{"view", GameViewName(view)}});
    });

    CommandSpec setSceneOverlay;
    setSceneOverlay.name = "set_scene_overlay";
    setSceneOverlay.description =
        "Show or hide the editor's overlay over the world: the Scene view's grid, the selection's box and gizmo, "
        "the colliders and cameras outlined and the game's gizmos. Hidden, the view is the world alone, as a live "
        "picture of a model wants it (/frame, modelling-pipeline.md M3); shown is the editor's own way. shown flips "
        "it when left out.";
    setSceneOverlay.category = "camera";
    setSceneOverlay.inputSchema = Schema({{"shown", Property("boolean", "true to draw it, false to hide it.")}});
    add(setSceneOverlay, [](const nlohmann::json& args, CommandReply reply)
    {
        bool shown = args.contains("shown") ? args["shown"].get<bool>() : !GameHost::IsEditorOverlayShown();
        GameHost::SetEditorOverlayShown(shown);
        reply.Succeed(shown ? "The editor's overlay is drawn." : "The editor's overlay is hidden: the world alone.",
                      {{"shown", shown}});
    });

    CommandSpec showCurveTest;
    showCurveTest.name = "show_curve_test";
    showCurveTest.description =
        "Debug: show or hide BendGUI's curve test card over the project (project-flow.md M1 a), a black card of "
        "white curves drawn by BendGUI::DrawCurve: level, diagonal and bent strokes 1, 1.4 and 3 points wide, and a "
        "level and a bent one dashed 5 on, 6 off. Answers the card's rectangle and every curve's start, handles, end, "
        "width and dashes in window points, so a screenshot's pixels can be measured against them. shown flips it "
        "when left out.";
    showCurveTest.category = "editor";
    showCurveTest.inputSchema = Schema({{"shown", Property("boolean", "true to draw the card, false to hide it.")}});
    add(showCurveTest,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            isCurveTestShown = args.contains("shown") ? args["shown"].get<bool>() : !isCurveTestShown;
            reply.Succeed(isCurveTestShown ? "The curve test card is drawn over the project."
                                           : "The curve test card is hidden.",
                          CurveTestJson());
        });

    // --- The project's map (project-flow.md D8) ---

    CommandSpec showFlow;
    showFlow.name = "show_flow";
    showFlow.description =
        "Show the project's map, as M does, in place of the viewport and the column: the project as a flow of three "
        "nodes (Modelling, Game, Export), each with its state (ready, waiting for you, working, failed), "
        "a few words and its facts, and the edges between them; the Game holds a map of its own, Assets and Codes "
        "into Build, Build into the Scene (open_node game), and sums them up. A project opens on it. shown false gives the window back to "
        "the workspace behind it as it stood (the Game's map, its viewport, or the Modelling). While it is shown "
        "the game is drawn only into its card now and then, and takes no input. Answers the flow as get_state's "
        "flow has it, with where each card stands.";
    showFlow.category = "editor";
    showFlow.inputSchema =
        Schema({{"shown", Property("boolean", "true (when left out) shows the map, false the workspace behind it.")}});
    add(showFlow,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            // The map shown is in front of every workspace; hidden, it gives
            // the window back to the one behind it.
            if (args.value("shown", true))
            {
                // From a workspace, it goes back into its node (M2 c): the
                // viewport with the game's picture, the Game's map or the
                // Modelling without (D16).
                std::string workspaceNode = flow.workspace == "modelling" ? ModellingFlowNode() : flow.workspace;
                if (!flow.isShown && flow.cards.count(workspaceNode) > 0)
                {
                    bool isViewport = flow.workspace == "game" && flow.gameLevel == "view" && !modelling.isOpen;
                    StartFlowTransition(workspaceNode, false, "project", isViewport);
                }
                flow.isShown = true;
                flow.overlay.clear();
                flow.card.clear();
            }
            else
            {
                // The Game as it stood: its map, or its viewport (D16).
                bool isViewport = flow.workspace == "game" && flow.gameLevel == "view";
                OpenFlowNode(isViewport ? "scene" : flow.workspace == "modelling" ? ModellingFlowNode()
                                                                                    : flow.workspace);
            }
            UpdateProjectFlow(true);
            std::string said = flow.isShown ? "The project's map is shown: " + flow.summary + "."
                                            : "The map gives way to the " + flow.workspace + " workspace" +
                                                  (flow.workspace == "game" ? (flow.gameLevel == "view"
                                                                                   ? ", its viewport."
                                                                                   : ", its own map.")
                                                                            : ".");
            reply.Succeed(said, ProjectFlowState());
        });

    CommandSpec openNode;
    openNode.name = "open_node";
    openNode.description =
        "Open one of the project's nodes, as a click on its card does. game, scene and modelling fill the window "
        "in the map's place: game the Game's own map (Assets and Codes at its left going into Build, Build into the "
        "Scene at its right with the game's picture), scene the Game's viewport and its column as they were (the view toggle, Play, the "
        "Hierarchy and the Inspector), modelling the Modelling's maps. The others open over the map or the "
        "workspace in front: build, export, assets and codes a card of their own beside the "
        "node (on a map) or under the bar's middle in a workspace, with its one action: Build or Stop (Trust and "
        "build while its code waits), Export (today's popup), Show the folder (assets/, or src/ for codes); build, "
        "assets and codes, opened from the project's map, open the Game's map with their card. A node the project's manifest names (its \"nodes\", "
        "in the row under the project's map) opens a card the same way, with Run or Stop, or Open. open false "
        "closes a small node's card. Answers the flow as get_state's flow has it, its card with where "
        "it stands.";
    openNode.category = "editor";
    openNode.inputSchema = Schema({{"node",
                                    {{"type", "string"},
                                     {"description", "The node: modelling (the project's first Modelling node), "
                                                     "modelling:<id> (another, D18), game or export on the "
                                                     "project's map, assets, codes, build or scene on the Game's, or the "
                                                     "id of one of the project's own."}}},
                                   {"open", Property("boolean", "true (when left out) opens it, false closes a "
                                                                "small node's card.")}},
                                  {"node"});
    add(openNode,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            // The big nodes are workspaces and take the window; the small
            // ones, the project's own among them, open over whatever is
            // shown (D6).
            std::string node = args["node"].get<std::string>();
            if (!IsFlowNode(node))
            {
                std::string names;
                for (const ProjectFlow::Node& known : flow.nodes)
                {
                    names += (names.empty() ? "" : ", ") + known.id;
                }
                reply.Fail("The map has no node \"" + node + "\": its nodes are " + names + ".");
                return;
            }
            bool isWorkspace = node == "game" || node == "scene" || IsModellingFlowNode(node);
            if (!args.value("open", true))
            {
                if (!CloseFlowNode(node))
                {
                    reply.Fail("A workspace is not closed: show_flow shows the map in its place.");
                    return;
                }
                UpdateProjectFlow(true);
                reply.Succeed("The " + node + " node is closed.", ProjectFlowState());
                return;
            }
            OpenFlowNode(node);
            UpdateProjectFlow(true);
            std::string where = node == "game"    ? ": the Game's own map."
                              : node == "scene"   ? ": the Game's viewport."
                              : isWorkspace       ? ", in place of the map."
                              : flow.isShown      ? ", over the map."
                              : IsGameMapShown()  ? ", on the Game's map."
                                                  : ".";
            reply.Succeed("The " + node + " node is open" + where, ProjectFlowState());
        });

    CommandSpec runProjectNode;
    runProjectNode.name = "run_project_node";
    runProjectNode.description =
        "Use one of the project's own nodes (project-flow.md M4 d), as its card's action does: a run node's "
        "command (its manifest's \"run\", started in the project's folder with no shell) runs in the background, "
        "only while the project's code is trusted, since the command is part of it; stop true asks a running one to "
        "stop. An open node's file in the project or its http(s) address is opened by the system. Answers what it "
        "started or opened; the result is the node's in get_state's flow (its word, and facts.last when over).";
    runProjectNode.category = "editor";
    runProjectNode.inputSchema =
        Schema({{"node", Property("string", "The id of one of the project's own nodes, as its manifest names it.")},
                {"stop", Property("boolean", "true asks a running node's command to stop.")}},
               {"node"});
    add(
        runProjectNode,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            std::string said;
            std::string node = args["node"].get<std::string>();
            if (!UseOwnNode(node, args.value("stop", false), said))
            {
                reply.Fail(said, {{"node", node}});
                return;
            }
            UpdateProjectFlow(true);
            reply.Succeed(said, ProjectFlowState());
        },
        []()
        {
            ProjectService* projectService = Contexts::Get<ProjectService>();
            std::lock_guard<std::mutex> lock(projectService->projectMutex);
            return projectService->activeProjectDirectory.empty() ? std::string("No project is open.")
                                                                  : std::string();
        });

    CommandSpec showCodeFolder;
    showCodeFolder.name = "show_code_folder";
    showCodeFolder.description =
        "Open the project's src/ folder, its code, in the system's file browser, as Show the folder on the Codes "
        "node's card does (project-flow.md D17). Answers the folder, or why it could not: a project with no src/ "
        "folder, or a system that would not open it.";
    showCodeFolder.category = "editor";
    add(
        showCodeFolder,
        [](const nlohmann::json&, CommandReply reply)
        {
            std::string projectDirectory;
            {
                ProjectService* projectService = Contexts::Get<ProjectService>();
                std::lock_guard<std::mutex> lock(projectService->projectMutex);
                projectDirectory = projectService->activeProjectDirectory;
            }
            std::filesystem::path folder = std::filesystem::path(projectDirectory) / "src";
            std::error_code error;
            if (!std::filesystem::is_directory(folder, error))
            {
                reply.Fail("The project has no src/ folder.", {{"folder", folder.generic_string()}});
                return;
            }
            std::string reason;
            if (!LocalDataService::OpenWithSystem(folder.string(), reason))
            {
                reply.Fail("The system would not open it: " + reason + ".", {{"folder", folder.generic_string()}});
                return;
            }
            LogService::Log("[Flow] Showed " + folder.generic_string());
            reply.Succeed("The code's folder is open in the system's file browser.",
                          {{"folder", folder.generic_string()}});
        },
        []()
        {
            ProjectService* projectService = Contexts::Get<ProjectService>();
            std::lock_guard<std::mutex> lock(projectService->projectMutex);
            return projectService->activeProjectDirectory.empty() ? std::string("No project is open.")
                                                                  : std::string();
        });

    CommandSpec showAssetsFolder;
    showAssetsFolder.name = "show_assets_folder";
    showAssetsFolder.description =
        "Open the project's assets/ folder in the system's file browser, as Show the folder on the Assets node's "
        "card does. Answers the folder, or why it could not: a project with no assets/ folder yet, or a system "
        "that would not open it.";
    showAssetsFolder.category = "editor";
    add(
        showAssetsFolder,
        [](const nlohmann::json&, CommandReply reply)
        {
            std::string projectDirectory;
            {
                ProjectService* projectService = Contexts::Get<ProjectService>();
                std::lock_guard<std::mutex> lock(projectService->projectMutex);
                projectDirectory = projectService->activeProjectDirectory;
            }
            std::filesystem::path folder = std::filesystem::path(projectDirectory) / "assets";
            std::error_code error;
            if (!std::filesystem::is_directory(folder, error))
            {
                reply.Fail("The project has no assets/ folder yet.", {{"folder", folder.generic_string()}});
                return;
            }
            std::string reason;
            if (!LocalDataService::OpenWithSystem(folder.string(), reason))
            {
                reply.Fail("The system would not open it: " + reason + ".", {{"folder", folder.generic_string()}});
                return;
            }
            LogService::Log("[Flow] Showed " + folder.generic_string());
            reply.Succeed("The assets folder is open in the system's file browser.",
                          {{"folder", folder.generic_string()}});
        },
        []()
        {
            ProjectService* projectService = Contexts::Get<ProjectService>();
            std::lock_guard<std::mutex> lock(projectService->projectMutex);
            return projectService->activeProjectDirectory.empty() ? std::string("No project is open.")
                                                                  : std::string();
        });

    CommandSpec saveGameScreenshot;
    saveGameScreenshot.name = "save_game_screenshot";
    saveGameScreenshot.description =
        "Save the Game view's picture as a PNG, as Alt+S (Option+S on a Mac) does: the game as it drew its last "
        "frame, at the game target's own pixels, without the editor's cards or frame over it (what "
        "/screenshot?view=game reads), into screenshots/game-<date>-<time>.png on the user's Desktop unless "
        "`path` names another file, and put it on the system's clipboard as a picture unless `clipboard` is "
        "false (which an agent should pass: the clipboard is the user's). Answers the file's path and size, and "
        "whether it is on the clipboard. Needs the Game view.";
    saveGameScreenshot.category = "editor";
    saveGameScreenshot.inputSchema = Schema(
        {{"path", Property("string", "The PNG to write; screenshots/game-<date>-<time>.png on the Desktop when "
                                     "left out. Its folder is made when it is missing.")},
         {"clipboard", Property("boolean", "Put the picture on the clipboard as well; true when left out.")}});
    add(saveGameScreenshot,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            std::string requestedPath = args.contains("path") ? args["path"].get<std::string>() : std::string();
            bool copiesToClipboard = args.value("clipboard", true);
            GameScreenshot screenshot;
            std::string failure;
            if (!SaveGameScreenshot(requestedPath, copiesToClipboard, screenshot, failure))
            {
                reply.Fail(failure);
                return;
            }
            std::string message = "Saved the Game view as " + screenshot.path + " (" +
                                  std::to_string(screenshot.width) + " x " + std::to_string(screenshot.height) + ")";
            if (copiesToClipboard)
            {
                message += screenshot.isOnClipboard ? ", and put it on the clipboard."
                                                    : ", but not on the clipboard: " + screenshot.clipboardFailure + ".";
            }
            else
            {
                message += ".";
            }
            reply.Succeed(message, {{"path", screenshot.path},
                                    {"width", screenshot.width},
                                    {"height", screenshot.height},
                                    {"clipboard", screenshot.isOnClipboard}});
        },
        [this, gameHost]()
        {
            std::string unavailable = ProjectUnavailability();
            if (!unavailable.empty())
            {
                return unavailable;
            }
            if (gameHost->ActiveView() != GameView::Game)
            {
                return std::string("The Game view is not shown: set_view game first.");
            }
            return std::string();
        });

    // --- The run ---

    CommandSpec play;
    play.name = "play";
    play.description = "Start the game, as the Play button does: the world is kept first, so stop puts it back "
                       "where play found it, and the Game view is shown. Does nothing when it is already running.";
    play.category = "run";
    add(play, [this, gameHost](const nlohmann::json&, CommandReply reply)
    {
        if (gameHost->IsRunning())
        {
            reply.Succeed("Already running.", {{"running", true}});
            return;
        }
        long long startedAt = FrameTiming::SteadyNanoseconds();
        PlayClicked();
        actionTiming.play = FrameTiming::MillisecondsSince(startedAt);
        LogService::Log("[Timing] play took " + FormatMilliseconds(actionTiming.play) + " ms.");
        // A pause asked for before play holds the run from its start.
        reply.Succeed(std::string(gameHost->IsPaused() ? "Running, held," : "Running,") + " in the " +
                          GameViewName(gameHost->ActiveView()) + " view.",
                      {{"running", gameHost->IsRunning()},
                       {"view", GameViewName(gameHost->ActiveView())},
                       {"paused", gameHost->IsPaused()},
                       {"milliseconds", actionTiming.play}});
    },
    [this, gameHost]()
    {
        std::string unavailable = ProjectUnavailability();
        if (!unavailable.empty())
        {
            return unavailable;
        }
        // A run meets a loaded game (game-loads-aside.md D1): starting one
        // now would wait for the rest of the load in the editor's frame.
        if (!gameHost->IsRunning() && gameHost->IsGameLoading())
        {
            return std::string("The game is still loading: play once get_state's game.loading is false.");
        }
        return std::string();
    });

    CommandSpec stop;
    stop.name = "stop";
    stop.description = "Stop the game, as the Stop button does: the world and the edit history go back to where "
                       "play found them, and the Modelling workspace, when play found it in front, is shown again "
                       "in the Game view's place. Does nothing when it is not running.";
    stop.category = "run";
    add(stop, [this, gameHost](const nlohmann::json&, CommandReply reply)
    {
        if (!gameHost->IsRunning())
        {
            reply.Succeed("Already stopped.", {{"running", false}});
            return;
        }
        long long startedAt = FrameTiming::SteadyNanoseconds();
        PlayClicked();
        actionTiming.stop = FrameTiming::MillisecondsSince(startedAt);
        LogService::Log("[Timing] stop took " + FormatMilliseconds(actionTiming.stop) + " ms.");
        reply.Succeed("Stopped.", {{"running", gameHost->IsRunning()}, {"milliseconds", actionTiming.stop}});
    });

    // --- The edit history ---

    CommandSpec undo;
    undo.name = "undo";
    undo.description = "Undo the last edit made in the editor (a move, a rename, a component change), as Cmd+Z "
                       "(Ctrl+Z on Windows) does.";
    undo.category = "history";
    add(
        undo,
        [this](const nlohmann::json&, CommandReply reply)
        {
            std::string objectName = undoStack.back().objectName;
            UndoAuthoringEdit();
            reply.Succeed("Undid an edit of " + objectName + ".",
                          {{"undo", undoStack.size()}, {"redo", redoStack.size()}});
        },
        [this]()
        {
            std::string unavailable = ProjectUnavailability();
            if (!unavailable.empty())
            {
                return unavailable;
            }
            return undoStack.empty() ? std::string("Nothing to undo.") : std::string();
        });

    CommandSpec redo;
    redo.name = "redo";
    redo.description = "Redo the last edit undo took back, as Cmd+Shift+Z (Ctrl+Y on Windows) does.";
    redo.category = "history";
    add(
        redo,
        [this](const nlohmann::json&, CommandReply reply)
        {
            std::string objectName = redoStack.back().objectName;
            RedoAuthoringEdit();
            reply.Succeed("Redid an edit of " + objectName + ".",
                          {{"undo", undoStack.size()}, {"redo", redoStack.size()}});
        },
        [this]()
        {
            std::string unavailable = ProjectUnavailability();
            if (!unavailable.empty())
            {
                return unavailable;
            }
            return redoStack.empty() ? std::string("Nothing to redo.") : std::string();
        });

    // --- Reading and authoring objects ---
    //
    // Every edit goes through the inspector's own path: one undo step, the scene
    // saved at once, and during a run the world's only, put back by stop.

    CommandSpec getObject;
    getObject.name = "get_object";
    getObject.description = "Read one object as the Inspector shows it: its transform (rotation as a quaternion and "
                            "as Euler degrees), its outline box, its components with every field's kind and value "
                            "(and its group and range where it has them: a GroundLayer's, \"0 to 1\", \"over 0\"), "
                            "and the components it could be given. Changes nothing.";
    getObject.category = "authoring";
    getObject.readsOnly = true;
    getObject.inputSchema = Schema({{"object", Property("string", "The object's name, exactly.")}}, {"object"});
    add(getObject, [gameHost](const nlohmann::json& args, CommandReply reply)
    {
        IGame* game = gameHost->ActiveGame();
        std::string objectName = args["object"].get<std::string>();
        std::vector<std::string> names;
        if (!GameListsObject(game, objectName, names))
        {
            FailNoSuchObject(reply, objectName, names);
            return;
        }

        reply.Succeed(objectName + ".", DescribeObject(*gameHost, *game, objectName));
    });

    CommandSpec setTransform;
    setTransform.name = "set_transform";
    setTransform.description = "Set an object's position, rotation and scale, any of them, as typing into the "
                               "Inspector's fields does: one undo step, saved at once (during a run, the run's world "
                               "only). Rotation is a unit quaternion or Euler degrees, not both; scale is a half-extent "
                               "along the object's own axes. The numbers are the world's, as the gizmo moves it; with "
                               "\"local\" they are the object's own in its parent's space, as the Inspector shows them. "
                               "A child keeps its parent either way.";
    setTransform.category = "authoring";
    setTransform.inputSchema = Schema(
        {{"object", Property("string", "The object's name, exactly.")},
         {"position", Property("array", "[x, y, z] in world units.")},
         {"rotation", Property("object", "A quaternion {\"x\",\"y\",\"z\",\"w\"}; normalised as it is set.")},
         {"eulerDegrees", Property("array", "[x, y, z] in degrees, applied as R = Ry * Rx * Rz, the Inspector's order.")},
         {"scale", Property("array", "[x, y, z] half-extents along the object's own axes.")},
         {"local", Property("boolean", "True: the numbers are the object's own, in its parent's space, as the "
                                       "Inspector shows them. False (the default): the world's.")}},
        {"object"});
    add(setTransform, [this, gameHost](const nlohmann::json& args, CommandReply reply)
    {
        IGame* game = gameHost->ActiveGame();
        std::string objectName = args["object"].get<std::string>();
        bool isLocal = args.contains("local") && args["local"].is_boolean() && args["local"].get<bool>();
        std::vector<std::string> names;
        ObjectTransform wanted;
        if (!GameListsObject(game, objectName, names) ||
            !(isLocal ? game->ReadLocalTransform(objectName, wanted) : game->ReadTransform(objectName, wanted)))
        {
            FailNoSuchObject(reply, objectName, names);
            return;
        }
        if (!args.contains("position") && !args.contains("rotation") && !args.contains("eulerDegrees") &&
            !args.contains("scale"))
        {
            reply.Fail("Nothing to set: give position, rotation or eulerDegrees, or scale.");
            return;
        }
        if (args.contains("rotation") && args.contains("eulerDegrees"))
        {
            reply.Fail("Give rotation or eulerDegrees, not both.");
            return;
        }

        std::string problem;
        if (args.contains("position") && !ReadVector(args["position"], "position", wanted.position, problem))
        {
            reply.Fail(problem);
            return;
        }
        if (args.contains("scale") && !ReadVector(args["scale"], "scale", wanted.scale, problem))
        {
            reply.Fail(problem);
            return;
        }
        if (args.contains("eulerDegrees"))
        {
            glm::vec3 degrees;
            if (!ReadVector(args["eulerDegrees"], "eulerDegrees", degrees, problem))
            {
                reply.Fail(problem);
                return;
            }
            wanted.rotation = RotationMath::ToQuat(RotationMath::FromEulerDegrees(degrees.x, degrees.y, degrees.z));
        }
        if (args.contains("rotation"))
        {
            const nlohmann::json& rotation = args["rotation"];
            bool isQuaternion = true;
            for (const char* part : {"x", "y", "z", "w"})
            {
                isQuaternion = isQuaternion && rotation.contains(part) && rotation[part].is_number();
            }
            glm::quat quaternion = isQuaternion
                ? glm::quat(rotation["w"].get<float>(), rotation["x"].get<float>(), rotation["y"].get<float>(),
                            rotation["z"].get<float>())
                : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            if (!isQuaternion || glm::length(quaternion) < 1.0e-6f)
            {
                reply.Fail("\"rotation\" must be a quaternion {\"x\",\"y\",\"z\",\"w\"} that is not all zero.");
                return;
            }
            wanted.rotation = glm::normalize(quaternion);
        }

        CloseOpenEditSessions();
        size_t stepsBefore = undoStack.size();
        ObjectTransform landed;
        CommitTransformChange(objectName, wanted, landed, isLocal);
        bool madeStep = (undoStack.size() != stepsBefore);
        std::string message = madeStep ? "Set the transform of " + objectName + "." : objectName + " was already there.";
        if (madeStep && gameHost->IsRunning())
        {
            message += " The run's world only: stop puts it back.";
        }
        nlohmann::json data = {{"transform", TransformJson(landed)}, {"undo", undoStack.size()}};
        ObjectTransform local;
        std::string parent;
        if (game->ReadParent(objectName, parent) && game->ReadLocalTransform(objectName, local))
        {
            data["localTransform"] = TransformJson(local);
        }
        reply.Succeed(message, data);
    });

    CommandSpec renameObject;
    renameObject.name = "rename_object";
    renameObject.description = "Rename an object, as editing the Inspector's title does: one undo step. Refused when "
                               "the name is empty or another object's, or the game names the object itself.";
    renameObject.category = "authoring";
    renameObject.inputSchema = Schema({{"object", Property("string", "The object's name now.")},
                                       {"name", Property("string", "The name it should have.")}},
                                      {"object", "name"});
    add(renameObject, [this, gameHost](const nlohmann::json& args, CommandReply reply)
    {
        IGame* game = gameHost->ActiveGame();
        std::string objectName = args["object"].get<std::string>();
        std::string newName = args["name"].get<std::string>();
        std::vector<std::string> names;
        if (!GameListsObject(game, objectName, names))
        {
            FailNoSuchObject(reply, objectName, names);
            return;
        }
        if (!game->CanRename(objectName))
        {
            reply.Fail("The game names " + objectName + " itself; it cannot be renamed.");
            return;
        }

        CloseOpenEditSessions();
        if (!CommitRename(objectName, newName))
        {
            reply.Fail("Not renamed: \"" + newName + "\" is empty, the same name, or another object's.");
            return;
        }
        reply.Succeed("Renamed " + objectName + " to " + newName + ".", {{"object", newName}, {"undo", undoStack.size()}});
    });

    CommandSpec deleteObject;
    deleteObject.name = "delete_object";
    deleteObject.description = "Delete an object, the selection when none is named, as the Delete key (Backspace on "
                               "a Mac keyboard) does: one undo step, and undo puts it back where it stood. Its "
                               "children, and theirs, go with it, as in Unity, and come back with it. Refused for an "
                               "object the game keeps, such as one a run spawned.";
    deleteObject.category = "authoring";
    deleteObject.inputSchema = Schema({{"object", Property("string", "The object's name; the selection when left out.")}});
    add(deleteObject, [this, gameHost](const nlohmann::json& args, CommandReply reply)
    {
        IGame* game = gameHost->ActiveGame();
        std::string objectName = args.contains("object") ? args["object"].get<std::string>()
                                                         : gameHost->SelectedObject();
        if (objectName.empty())
        {
            reply.Fail("Nothing is selected, and no object was named.");
            return;
        }
        std::vector<std::string> names;
        if (!GameListsObject(game, objectName, names))
        {
            FailNoSuchObject(reply, objectName, names);
            return;
        }

        CloseOpenEditSessions();
        if (!CommitDeletion(objectName))
        {
            reply.Fail("The game keeps " + objectName + "; it cannot be deleted.");
            return;
        }
        reply.Succeed("Deleted " + objectName + ".", {{"object", objectName}, {"undo", undoStack.size()}});
    });

    CommandSpec createObject;
    createObject.name = "create_object";
    createObject.description = "Make an object, as the Hierarchy menu's Create does: from a preset (empty, cube, "
                               "sphere, camera, text, sprite), or from components in scene.json's own shape "
                               "([{\"type\": \"Transform\", \"y\": 1}, {\"type\": \"MeshRenderer\", \"mesh\": "
                               "\"cube.obj\"}, ...]), at position if given. One undo step, saved at once (during a "
                               "run, the run's world only), and selected. A taken name gets \" (1)\"; the answer is "
                               "the object as get_object reads it, under the name it got.";
    createObject.category = "authoring";
    createObject.inputSchema = Schema(
        {{"name", Property("string", "Its name; the preset's (\"Cube\") when left out.")},
         {"preset", {{"type", "string"},
                     {"enum", nlohmann::json(ObjectPresets())},
                     {"description", "What to make; empty when neither this nor components is given."}}},
         {"components", {{"type", "array"},
                         {"description", "Its components as scene.json writes them, in place of a preset."}}},
         {"position", {{"type", "array"},
                       {"description", "[x, y, z]: where to put it, over the Transform's own; in the parent's "
                                       "space when it has one."}}},
         {"parent", Property("string", "The object to make it a child of, as list_objects names it: its Transform "
                                       "is then in that object's space.")}});
    add(createObject, [this, gameHost](const nlohmann::json& args, CommandReply reply)
    {
        if (args.contains("preset") && args.contains("components"))
        {
            reply.Fail("Give a preset or components, not both.");
            return;
        }
        std::string preset = args.value("preset", std::string("empty"));
        nlohmann::json object = nlohmann::json::parse(PresetObjectJson(preset));
        if (args.contains("components"))
        {
            object["components"] = args["components"];
            object["name"] = "Object";
        }
        if (args.contains("name"))
        {
            object["name"] = args["name"];
        }
        if (args.contains("position"))
        {
            glm::vec3 position;
            std::string positionProblem;
            if (!ReadVector(args["position"], "position", position, positionProblem))
            {
                reply.Fail(positionProblem);
                return;
            }
            nlohmann::json* transform = nullptr;
            for (nlohmann::json& component : object["components"])
            {
                if (component.is_object() && component.value("type", std::string()) == "Transform")
                {
                    transform = &component;
                }
            }
            if (transform == nullptr)
            {
                object["components"].insert(object["components"].begin(), {{"type", "Transform"}});
                transform = &object["components"][0];
            }
            (*transform)["x"] = position.x;
            (*transform)["y"] = position.y;
            (*transform)["z"] = position.z;
        }
        if (args.contains("parent") && args["parent"].is_string() && !args["parent"].get<std::string>().empty())
        {
            bool hasTransform = false;
            for (nlohmann::json& component : object["components"])
            {
                if (component.is_object() && component.value("type", std::string()) == "Transform")
                {
                    component["parent"] = args["parent"];
                    hasTransform = true;
                }
            }
            if (!hasTransform)
            {
                object["components"].insert(object["components"].begin(),
                                            {{"type", "Transform"}, {"parent", args["parent"]}});
            }
        }

        CloseOpenEditSessions();
        std::string madeName;
        std::string problem;
        if (!CommitCreation(object.dump(), madeName, problem))
        {
            reply.Fail("Not made: " + problem);
            return;
        }
        nlohmann::json described = DescribeObject(*gameHost, *gameHost->ActiveGame(), madeName);
        described["undo"] = undoStack.size();
        reply.Succeed("Made " + madeName + ".", described);
    });

    CommandSpec exportProject;
    exportProject.name = "export_project";
    exportProject.description = "Export the open project, as Dev and Prod in the Export popup do "
                                "(show_export_popup), and answer once it is over. The two exports, `kind` \"dev\" "
                                "and \"prod\" (the default), hold the same files and module unless project.json's "
                                "\"exports\" says what one has of its own: {\"dev\": {\"developerCode\": true "
                                "(GHOST_DEVELOPMENT_GAME defined), \"agentServer\": true (dev alone: what run_export "
                                "and an agent need), \"steamAppId\", \"icon\"}, \"prod\": {\"leavesOut\": "
                                "[paths]}} (BUILD.md, \"Dev and prod\"). On Windows a dev export's icon has the "
                                "engine's DEV ribbon, unless \"exports\" gives it an icon of its own. "
                                "a project the editor builds becomes <project>/export/<title>.app (a folder on "
                                "Windows; \"<title> <version>\" when the manifest has a \"version\", \" - Dev\" "
                                "after it for a dev export) — the player, the game's module and the "
                                "project's data — signed and "
                                "verified with codesign on macOS; one whose manifest names a build runs it. "
                                "For 64-bit Windows (sands-engine.md E11a) it is <project>/export/<title>/: the "
                                "Release player the editor carries, <title>.exe beside the runtime and "
                                "Microsoft's C++ runtime DLLs, so it runs on a PC without the Build Tools, and the "
                                "module built for it (cl.exe /MD on Windows); `platform` \"windows\" on a Mac "
                                "cross-builds it with clang-cl and zips it beside it as <title>.zip, and needs an "
                                "editor built with clang-cl, lld-link and the Windows SDK (BUILD.md). Answers the "
                                "path, its size, its kind, whether it carries the agent server, "
                                "whether the signature verified and the zip; ok false with why when the code is not "
                                "trusted, the game does not build, project.json's \"exports\" says something an "
                                "export does not know, a running player holds the previous export, or "
                                "cancel_export stopped it. Long: wait on the id a 202 gives.";
    exportProject.category = "project";
    exportProject.inputSchema = Schema(
        {{"platform",
          {{"type", "string"},
           {"enum", {"macos", "windows"}},
           {"description", "What it runs on: this machine's by default; \"windows\" from a Mac cross-builds."}}},
         {"kind",
          {{"type", "string"},
           {"enum", {"dev", "prod"}},
           {"description", "Which of the project's two exports: \"dev\", named \"<title> - Dev\" and keeping its "
                           "data in a folder ending in \"-dev\", or \"prod\", what players are handed. \"prod\" is "
                           "the default in every editor that can make one; a Mac's Debug editor, whose own player "
                           "carries the agent server, makes only \"dev\" for the Mac."}}},
         {"development",
          Property("boolean", "The former spelling of `kind`: true is \"dev\", false is \"prod\".")}},
        {});
    add(
        exportProject,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            // Refused as the popup dims it: a Mac export on Windows, a
            // Windows one from a Mac without its player or tools.
            std::string platform = args.value("platform", std::string(EditorUIExportScene::HostPlatform()));
            std::string whyNot = EditorUIExportScene::PlatformUnavailability(platform);
            bool development = args.value("development", EditorUIExportScene::IsDevelopmentDefault());
            if (args.contains("kind"))
            {
                const bool isKindDevelopment = args["kind"].get<std::string>() == "dev";
                if (args.contains("development") && development != isKindDevelopment)
                {
                    reply.Fail("`kind` and `development` say different exports: give `kind` alone.");
                    return;
                }
                development = isKindDevelopment;
            }
            if (whyNot.empty())
            {
                whyNot = EditorUIExportScene::KindUnavailability(platform, development);
            }
            if (!whyNot.empty())
            {
                reply.Fail(whyNot);
                return;
            }
            int run = StartExport(false, EditorUIExportScene::PlatformTarget(platform), development);
            if (run == 0)
            {
                reply.Fail(ExportBusyReason());
                return;
            }
            PendingCommand pending;
            pending.waits = PendingCommand::Waits::Export;
            pending.exportRun = run;
            pending.reply = reply;
            pending.purpose = "export";
            pendingCommands.push_back(pending);
        },
        [this]()
        {
            if (g_isExporting.load())
            {
                return ExportBusyReason();
            }
            return ProjectUnavailability();
        });

    CommandSpec addDevRibbon;
    addDevRibbon.name = "add_dev_ribbon";
    addDevRibbon.description = "Lay the engine's red DEV ribbon across the lower right corner of a picture, as a dev "
                               "export has it on its icon by itself: for a store's icon or a cover of the game's dev "
                               "version. Reads a PNG, a JPEG or an .ico and writes `out`, a PNG, or an .ico for an "
                               ".ico, at the same size.";
    addDevRibbon.category = "project";
    addDevRibbon.inputSchema = Schema({{"picture", Property("string", "The picture's absolute path.")},
                                       {"out", Property("string", "Where to write it, an absolute path. An older file "
                                                                  "there is replaced.")}},
                                      {"picture", "out"});
    add(addDevRibbon, [](const nlohmann::json& args, CommandReply reply)
    {
        const std::string picture = args["picture"].get<std::string>();
        const std::string out = args["out"].get<std::string>();
        std::string reason;
        if (!std::filesystem::u8path(picture).is_absolute() || !std::filesystem::u8path(out).is_absolute())
        {
            reply.Fail("`picture` and `out` are absolute paths.");
            return;
        }
        if (!DevRibbon::MarkFile(picture, out, reason))
        {
            reply.Fail("No ribbon was laid over " + picture + ": " + reason + ".");
            return;
        }
        reply.Succeed("Wrote " + out + " with the DEV ribbon.", {{"path", out}});
    });

    // The Export popup's two exports as the commands that show it say them:
    // whether each can be made and why not, the name it gets and what the
    // project puts into it alone.
    auto exportKindsOffered = [this]()
    {
        nlohmann::json kinds = nlohmann::json::object();
        for (const ExportKindChoice& choice : exportKinds)
        {
            nlohmann::json kind = {{"available", choice.whyNot.empty()}, {"holds", choice.holds}};
            if (!choice.name.empty())
            {
                kind["name"] = choice.name;
            }
            if (!choice.whyNot.empty())
            {
                kind["why"] = choice.whyNot;
            }
            kinds[choice.kind] = kind;
        }
        return kinds;
    };

    // The Export popup's choices as the commands that show it say them: each
    // platform, whether it can be chosen, and why not.
    auto exportPlatforms = [this]()
    {
        nlohmann::json platforms = nlohmann::json::object();
        const std::pair<const char*, const std::string*> whyNots[] = {{"macos", &macExportWhyNot},
                                                                      {"windows", &windowsExportWhyNot}};
        for (const std::pair<const char*, const std::string*>& whyNot : whyNots)
        {
            nlohmann::json platform = {{"available", whyNot.second->empty()}};
            if (!whyNot.second->empty())
            {
                platform["why"] = *whyNot.second;
            }
            platforms[whyNot.first] = platform;
        }
        return platforms;
    };

    CommandSpec showExportPopup;
    showExportPopup.name = "show_export_popup";
    showExportPopup.description = "Open the Export popup, as the project map's Export node does: Dev and Prod, the "
                                  "open project's two exports, for the platform chosen above "
                                  "them, this machine's as it opens; what each makes and holds is in the Project "
                                  "Settings popup its button opens. Either starts export_project's export of that "
                                  "kind (shown in Finder when it is done, unless an agent "
                                  "is driving). A platform this editor cannot export for is dimmed and says why: "
                                  "Windows from a Mac that carries no Windows player or has no clang-cl, lld-link "
                                  "and Windows SDK (BUILD.md, \"Windows exports from a Mac\"), or for a project "
                                  "built by its own command; macOS on Windows. Cancel, Escape or a click outside "
                                  "closes it without exporting. Answers each platform and each kind, whether it can "
                                  "be chosen and why not, and each kind's name and what the project puts into it "
                                  "alone (project.json's \"exports\"); get_state's editor.popup is \"export\" while it is up.";
    showExportPopup.category = "project";
    add(
        showExportPopup,
        [this, exportPlatforms, exportKindsOffered](const nlohmann::json&, CommandReply reply)
        {
            OpenExportPopup();
            nlohmann::json platforms = exportPlatforms();
            std::string message = "The Export popup is open: Dev or Prod for " +
                                  std::string(exportPlatform == "windows" ? "Windows" : "macOS");
            for (const ExportKindChoice& choice : exportKinds)
            {
                if (!choice.whyNot.empty())
                {
                    message += "; " + std::string(choice.label) + " is dimmed: " + choice.whyNot;
                }
            }
            if (!windowsExportWhyNot.empty())
            {
                message += "; Windows is dimmed: " + windowsExportWhyNot;
            }
            else if (!macExportWhyNot.empty())
            {
                message += "; macOS is dimmed: " + macExportWhyNot;
            }
            reply.Succeed(message, {{"platforms", platforms}, {"platform", exportPlatform},
                                    {"kinds", exportKindsOffered()}});
        },
        [this]()
        {
            if (g_isExporting.load())
            {
                return ExportBusyReason();
            }
            return ProjectUnavailability();
        });

    CommandSpec cancelExport;
    cancelExport.name = "cancel_export";
    cancelExport.description = "Stop the export that is running, as its screen's Cancel does, and answer once it has "
                               "stopped: what it had made is taken away, and its export_project answers ok false.";
    cancelExport.category = "project";
    add(
        cancelExport,
        [this](const nlohmann::json&, CommandReply reply)
        {
            int run = EditorUIExportScene::ReadOutcome().run;
            if (!ui.GetExportScene().CancelExport())
            {
                reply.Fail("No export is running.");
                return;
            }
            PendingCommand pending;
            pending.waits = PendingCommand::Waits::Export;
            pending.exportRun = run;
            pending.reply = reply;
            pending.purpose = "cancel";
            pendingCommands.push_back(pending);
        },
        []()
        {
            return g_isExporting.load() ? std::string() : std::string("No export is running.");
        });

    CommandSpec runExport;
    runExport.name = "run_export";
    runExport.description =
        "Start the open project's last dev export for this machine (<project>/export/<title> "
        "- Dev.app, <title> <version> - Dev.app when the manifest has a version; export_project with "
        "kind \"dev\" first, for a project whose project.json gives that export the agent server: "
        "\"exports\": {\"dev\": {\"agentServer\": true}}) "
        "beside the editor, for an agent to drive (drive-exports.md M2), and answer once its agent server "
        "listens: its pid and port, which attach in the MCP server takes, its data folder and its log. The player "
        "keeps its saves, log and display settings in <editor data>/work/export-runs/<project>/, emptied first unless "
        "freshData is false, never in the folder a player of the game keeps; it listens on a port the system "
        "picks; `paused` true starts it held, so step_frames steps it from its first step and two runs give the "
        "same numbers; `window` is how its window is shown for this run alone, windowed (a framed window, the "
        "default, so the machine stays usable beside it), borderless or fullscreen (the whole display, only when "
        "the test needs it), or saved (as the run's display settings say). One run at a time; stop_export ends "
        "it. ok false when there is no export, when its player exits first (with its log's last lines), or when "
        "it does not listen within 60 s (an export whose runtime has no agent server).";
    runExport.category = "project";
    runExport.inputSchema = Schema(
        {{"paused", Property("boolean", "Start it held: the run steps only with step_frames. Default false.")},
         {"freshData", Property("boolean", "Empty the run's data folder first, saves included. Default true.")},
         {"window", Property("string", "windowed (the default), borderless, fullscreen or saved.")}},
        {});
    add(
        runExport,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            ProjectService& projectService = *Contexts::Get<ProjectService>();
            std::string directory = projectService.ActiveProjectDirectory();
            std::string title;
            std::string projectId;
            {
                std::lock_guard<std::mutex> lock(projectService.projectMutex);
                title = projectService.activeProjectTitle;
                projectId = projectService.activeProjectId;
            }
            std::string window = args.value("window", std::string("windowed"));
            if (window != "windowed" && window != "borderless" && window != "fullscreen" && window != "saved")
            {
                reply.Fail("window is windowed, borderless, fullscreen or saved.");
                return;
            }
            if (!EditorUIExportScene::CarriesAgentServer(directory, EditorUIExportScene::HostPlatform()))
            {
                reply.Fail("This project's dev export has no agent server, so nothing could drive it: say "
                           "\"exports\": {\"dev\": {\"agentServer\": true}} in its project.json and export it again.");
                return;
            }
            std::filesystem::path application = EditorUIExportScene::HostExportPath(directory, title, true);
            ExportRunner* runner = Contexts::Get<ExportRunner>();
            std::string error;
            if (!runner->Start(application, EditorUIExportScene::HostExportExecutable(application, title),
                               projectId.empty() ? title : projectId, args.value("paused", false),
                               args.value("freshData", true), window == "saved" ? std::string() : window, error))
            {
                reply.Fail(error, {{"application", application.string()}});
                return;
            }
            PendingCommand pending;
            pending.waits = PendingCommand::Waits::ExportRunListening;
            pending.exportRun = runner->ReadStatus().run;
            pending.reply = reply;
            pending.purpose = "run_export";
            pendingCommands.push_back(pending);
        },
        [this]()
        {
            if (g_isExporting.load())
            {
                return ExportBusyReason();
            }
            if (Contexts::Get<ExportRunner>()->ReadStatus().isRunning)
            {
                return std::string("A run of an export is going: stop_export first.");
            }
            return ProjectUnavailability();
        });

    CommandSpec stopExport;
    stopExport.name = "stop_export";
    stopExport.description = "End the run run_export started (drive-exports.md M2): the player is asked to quit as "
                             "its own Quit does, so its game saves, and is ended outright if it has not gone within "
                             "15 s. Answers once it has exited: its exit code, whether it had to be ended, how many "
                             "files its game saved in the run's data folder, and its log's last lines.";
    stopExport.category = "project";
    add(
        stopExport,
        [this](const nlohmann::json&, CommandReply reply)
        {
            ExportRunner* runner = Contexts::Get<ExportRunner>();
            std::string error;
            if (!runner->RequestStop(error))
            {
                reply.Fail(error);
                return;
            }
            PendingCommand pending;
            pending.waits = PendingCommand::Waits::ExportRunExited;
            pending.exportRun = runner->ReadStatus().run;
            pending.reply = reply;
            pending.purpose = "stop_export";
            pendingCommands.push_back(pending);
        },
        []()
        {
            return Contexts::Get<ExportRunner>()->ReadStatus().isRunning ? std::string()
                                                                         : std::string("No run of an export is going.");
        });

    CommandSpec clearGameSaves;
    clearGameSaves.name = "clear_game_saves";
    clearGameSaves.description = "Delete every file the open project's game has saved during the editor's Plays "
                                 "(sands-engine.md E7): the folder beside this editor's own data named by the "
                                 "project's id, work/game-saves/<id>, which no export shares, so an export's saves "
                                 "stay. Plays otherwise keep them from one to the next. A game "
                                 "that is running writes again at its next save. Answers the folder and how many "
                                 "files went.";
    clearGameSaves.category = "project";
    add(clearGameSaves, [](const nlohmann::json&, CommandReply reply)
    {
        std::string folder = Contexts::Get<ProjectService>()->ActiveGameSavesDirectory();
        std::error_code error;
        int removed = 0;
        for (const std::filesystem::directory_entry& entry :
             std::filesystem::directory_iterator(std::filesystem::u8path(folder), error))
        {
            removed += static_cast<int>(std::filesystem::remove_all(entry.path(), error));
        }
        if (error)
        {
            reply.Fail("Could not clear " + folder + ": " + error.message(), {{"folder", folder}, {"removed", removed}});
            return;
        }
        reply.Succeed("Cleared the game's saves: " + std::to_string(removed) + " files.",
                      {{"folder", folder}, {"removed", removed}});
    });

    CommandSpec duplicateObject;
    duplicateObject.name = "duplicate_object";
    duplicateObject.description = "Copy an object, the selection when none is named, as Cmd+D (Ctrl+D on Windows) "
                                  "and the Hierarchy menu's Duplicate do: the copy stands where it stands, with every "
                                  "component and behaviour field and a copy of each of its children under it, under "
                                  "the same parent, right after it in the scene's order, named \"Name (1)\" or the "
                                  "next free number. One undo step, saved at once, and selected.";
    duplicateObject.category = "authoring";
    duplicateObject.inputSchema =
        Schema({{"object", Property("string", "The object's name; the selection when left out.")}});
    add(duplicateObject, [this, gameHost](const nlohmann::json& args, CommandReply reply)
    {
        IGame* game = gameHost->ActiveGame();
        std::string objectName = args.contains("object") ? args["object"].get<std::string>()
                                                         : gameHost->SelectedObject();
        if (objectName.empty())
        {
            reply.Fail("Nothing is selected, and no object was named.");
            return;
        }
        std::vector<std::string> names;
        if (!GameListsObject(game, objectName, names))
        {
            FailNoSuchObject(reply, objectName, names);
            return;
        }

        CloseOpenEditSessions();
        std::string madeName;
        std::string problem;
        if (!CommitDuplication(objectName, madeName, problem))
        {
            reply.Fail("Not copied: " + problem);
            return;
        }
        nlohmann::json described = DescribeObject(*gameHost, *game, madeName);
        described["undo"] = undoStack.size();
        reply.Succeed("Copied " + objectName + " as " + madeName + ".", described);
    });

    CommandSpec setParent;
    setParent.name = "set_parent";
    setParent.description = "Make an object a child of another, or a root again, as dragging its Hierarchy row onto "
                            "another row (or below every row) does: it keeps where it is in the world, and from then "
                            "on moves, turns and grows with its parent, its own Transform in the parent's space "
                            "(Unity's SetParent). One undo step, saved at once (during a run, the run's world only). "
                            "Refused for a parent that is the object or below it.";
    setParent.category = "authoring";
    setParent.inputSchema =
        Schema({{"object", Property("string", "The object's name; the selection when left out.")},
                {"parent", Property("string", "The new parent's name; empty or left out makes the object a root.")}});
    add(setParent, [this, gameHost](const nlohmann::json& args, CommandReply reply)
    {
        IGame* game = gameHost->ActiveGame();
        std::string objectName = args.contains("object") ? args["object"].get<std::string>()
                                                         : gameHost->SelectedObject();
        if (objectName.empty())
        {
            reply.Fail("Nothing is selected, and no object was named.");
            return;
        }
        std::vector<std::string> names;
        if (!GameListsObject(game, objectName, names))
        {
            FailNoSuchObject(reply, objectName, names);
            return;
        }
        std::string parent = (args.contains("parent") && args["parent"].is_string())
                                 ? args["parent"].get<std::string>()
                                 : std::string();
        if (!parent.empty() && std::find(names.begin(), names.end(), parent) == names.end())
        {
            FailNoSuchObject(reply, parent, names);
            return;
        }

        CloseOpenEditSessions();
        std::string problem;
        if (!CommitReparent(objectName, parent, problem))
        {
            reply.Fail(problem);
            return;
        }
        nlohmann::json described = DescribeObject(*gameHost, *game, objectName);
        described["undo"] = undoStack.size();
        std::string message = parent.empty() ? objectName + " is a root now." :
                                               objectName + " is a child of " + parent + " now.";
        if (gameHost->IsRunning())
        {
            message += " The run's world only: stop puts it back.";
        }
        reply.Succeed(message, described);
    });

    CommandSpec addComponent;
    addComponent.name = "add_component";
    addComponent.description = "Give an object a component with its defaults, as the Inspector's Add Component does: "
                               "one undo step. get_object lists the ones it can be given.";
    addComponent.category = "authoring";
    addComponent.inputSchema = Schema({{"object", Property("string", "The object's name, exactly.")},
                                       {"type", Property("string", "The component's type, e.g. Rigidbody.")}},
                                      {"object", "type"});
    add(addComponent, [this, gameHost](const nlohmann::json& args, CommandReply reply)
    {
        IGame* game = gameHost->ActiveGame();
        std::string objectName = args["object"].get<std::string>();
        std::string type = args["type"].get<std::string>();
        std::vector<std::string> names;
        if (!GameListsObject(game, objectName, names))
        {
            FailNoSuchObject(reply, objectName, names);
            return;
        }
        std::vector<std::string> addable = game->AddableComponents(objectName);
        if (std::find(addable.begin(), addable.end(), type) == addable.end())
        {
            reply.Fail(objectName + " cannot be given a " + type + ".", {{"addableComponents", addable}});
            return;
        }

        CloseOpenEditSessions();
        if (!CommitComponentChange(objectName, [&](IGame& changed) { changed.AddComponent(objectName, type); }))
        {
            reply.Fail("The game did not add a " + type + " to " + objectName + ".");
            return;
        }
        reply.Succeed("Added a " + type + " to " + objectName + ".", {{"undo", undoStack.size()}});
    });

    CommandSpec removeComponent;
    removeComponent.name = "remove_component";
    removeComponent.description = "Take a component off an object, as the Inspector's Remove does: one undo step.";
    removeComponent.category = "authoring";
    removeComponent.inputSchema = Schema({{"object", Property("string", "The object's name, exactly.")},
                                          {"type", Property("string", "The component's type, e.g. Rigidbody.")}},
                                         {"object", "type"});
    add(removeComponent, [this, gameHost](const nlohmann::json& args, CommandReply reply)
    {
        IGame* game = gameHost->ActiveGame();
        std::string objectName = args["object"].get<std::string>();
        std::string type = args["type"].get<std::string>();
        std::vector<std::string> names;
        if (!GameListsObject(game, objectName, names))
        {
            FailNoSuchObject(reply, objectName, names);
            return;
        }
        std::vector<ObjectComponent> components;
        game->ReadComponents(objectName, components);
        std::vector<std::string> types;
        for (const ObjectComponent& component : components)
        {
            types.push_back(component.type);
        }
        if (std::find(types.begin(), types.end(), type) == types.end())
        {
            reply.Fail(objectName + " has no " + type + ".", {{"components", types}});
            return;
        }

        CloseOpenEditSessions();
        if (!CommitComponentChange(objectName, [&](IGame& changed) { changed.RemoveComponent(objectName, type); }))
        {
            reply.Fail("The game did not take the " + type + " off " + objectName + ".");
            return;
        }
        reply.Succeed("Removed the " + type + " from " + objectName + ".", {{"undo", undoStack.size()}});
    });

    CommandSpec setComponentField;
    setComponentField.name = "set_component_field";
    setComponentField.description = "Set one field of one of an object's components, as the Inspector's field, "
                                    "switch or choice does: one undo step. The value is a number, a string or a "
                                    "boolean as the field's kind is (get_object says it); a choice takes one of its "
                                    "choices, a colour \"#RRGGBB\" (or \"\" for none where the field has one), "
                                    "a number outside the field's range (get_object's `range`) is refused, saying it, "
                                    "and a read-only field is refused.";
    setComponentField.category = "authoring";
    setComponentField.inputSchema = Schema(
        {{"object", Property("string", "The object's name, exactly.")},
         {"component", Property("string", "The component's type, e.g. MeshRenderer.")},
         {"field", Property("string", "The field's name, e.g. roughness.")},
         {"value", {{"description", "A number, a string or a boolean, as the field's kind is."}}}},
        {"object", "component", "field", "value"});
    add(setComponentField, [this, gameHost](const nlohmann::json& args, CommandReply reply)
    {
        IGame* game = gameHost->ActiveGame();
        std::string objectName = args["object"].get<std::string>();
        std::string type = args["component"].get<std::string>();
        std::string fieldName = args["field"].get<std::string>();
        const nlohmann::json& value = args["value"];
        std::vector<std::string> names;
        if (!GameListsObject(game, objectName, names))
        {
            FailNoSuchObject(reply, objectName, names);
            return;
        }

        std::vector<ObjectComponent> components;
        game->ReadComponents(objectName, components);
        auto component = std::find_if(components.begin(), components.end(),
                                      [&](const ObjectComponent& candidate) { return candidate.type == type; });
        if (component == components.end())
        {
            reply.Fail(objectName + " has no " + type + ".");
            return;
        }
        auto field = std::find_if(component->fields.begin(), component->fields.end(),
                                  [&](const ComponentField& candidate) { return candidate.name == fieldName; });
        if (field == component->fields.end())
        {
            nlohmann::json fieldNames = nlohmann::json::array();
            for (const ComponentField& candidate : component->fields)
            {
                fieldNames.push_back(candidate.name);
            }
            reply.Fail(type + " has no field named " + fieldName + ".", {{"fields", fieldNames}});
            return;
        }

        ObjectComponent typed = *component;
        ComponentField& written = typed.fields[field - component->fields.begin()];
        std::string wrongKind;
        switch (field->kind)
        {
        case ComponentField::Kind::Number:
            if (!value.is_number())
            {
                wrongKind = "a number";
                break;
            }
            written.number = value.get<float>();
            if (!field->IsInRange(written.number))
            {
                reply.Fail(type + "." + fieldName + " is " + EditorUIProjectScene::RangeText(*field) + ", not " +
                               value.dump() + ".",
                           {{"range", EditorUIProjectScene::RangeText(*field)}});
                return;
            }
            break;
        case ComponentField::Kind::Text:
            if (!value.is_string())
            {
                wrongKind = "a string";
                break;
            }
            written.text = value.get<std::string>();
            break;
        case ComponentField::Kind::Color:
        {
            std::string hex = value.is_string() ? value.get<std::string>() : std::string("-");
            if (!hex.empty() && !IsHexColor(hex))
            {
                wrongKind = "a colour, \"#RRGGBB\"";
                break;
            }
            if (!hex.empty() && hex[0] != '#')
            {
                hex = "#" + hex;
            }
            written.text = hex;
            break;
        }
        case ComponentField::Kind::Toggle:
            if (!value.is_boolean())
            {
                wrongKind = "a boolean";
                break;
            }
            written.toggle = value.get<bool>();
            break;
        case ComponentField::Kind::Choice:
            if (!value.is_string() ||
                std::find(field->choices.begin(), field->choices.end(), value.get<std::string>()) ==
                    field->choices.end())
            {
                reply.Fail(type + "." + fieldName + " is one of its choices.", {{"choices", field->choices}});
                return;
            }
            written.text = value.get<std::string>();
            break;
        case ComponentField::Kind::ReadOnly:
        default:
            reply.Fail(type + "." + fieldName + " is read-only.");
            return;
        }
        if (!wrongKind.empty())
        {
            reply.Fail(type + "." + fieldName + " takes " + wrongKind + ", not " + value.dump() + ".");
            return;
        }
        if (FieldValue(written) == FieldValue(*field))
        {
            reply.Succeed(type + "." + fieldName + " was already " + value.dump() + ".", {{"value", FieldValue(*field)}});
            return;
        }

        CloseOpenEditSessions();
        if (!CommitComponentChange(objectName, [&](IGame& changed) { changed.WriteComponent(objectName, typed); }))
        {
            reply.Fail("The game kept " + type + "." + fieldName + " as it was: it cannot use " + value.dump() + ".");
            return;
        }

        // What the game made of it, which may be the value held to its range.
        nlohmann::json landed = value;
        std::vector<ObjectComponent> after;
        game->ReadComponents(objectName, after);
        for (const ObjectComponent& candidate : after)
        {
            for (const ComponentField& afterField : candidate.fields)
            {
                if (candidate.type == type && afterField.name == fieldName)
                {
                    landed = FieldValue(afterField);
                }
            }
        }
        reply.Succeed("Set " + objectName + "'s " + type + "." + fieldName + " to " + landed.dump() + ".",
                      {{"value", landed}, {"undo", undoStack.size()}});
    });

    // --- The scene's settings and the Scene camera ---

    CommandSpec setSkyColor;
    setSkyColor.name = "set_sky_color";
    setSkyColor.description = "Set the colour the Game view shows behind the scene, as the Adjust popup's Sky color "
                              "does, and save the scene; \"default\" takes it back to the editor's own.";
    setSkyColor.category = "authoring";
    setSkyColor.inputSchema = Schema({{"color", Property("string", "\"#RRGGBB\", or \"default\".")}}, {"color"});
    add(setSkyColor, [this](const nlohmann::json& args, CommandReply reply)
    {
        std::string color = args["color"].get<std::string>();
        bool isDefault = (color == "default");
        if (!isDefault && !IsHexColor(color))
        {
            reply.Fail("\"color\" is \"#RRGGBB\" or \"default\", not \"" + color + "\".");
            return;
        }
        if (!isDefault && color[0] != '#')
        {
            color = "#" + color;
        }
        if (!SetSkyColor(isDefault ? "" : color))
        {
            reply.Fail("This game has no sky to set, or kept the one it had.");
            return;
        }
        reply.Succeed(isDefault ? "The sky is the editor's own again." : "The sky is " + color + ".",
                      {{"skyColor", isDefault ? nlohmann::json() : nlohmann::json(color)}});
    });

    CommandSpec setLighting;
    setLighting.name = "set_lighting";
    setLighting.description = "Set how the scene is lit, and save it: \"raster\", the default, or \"pathTraced\", "
                              "light carried by rays where this Mac can trace them (path-tracing.md). During a "
                              "run it is the run's world only, and stop puts it back. Answers with the lighting "
                              "the scene now asks for and whether it was saved; a machine with no tracer draws "
                              "it raster.";
    setLighting.category = "authoring";
    setLighting.inputSchema = Schema(
        {{"mode", {{"type", "string"}, {"enum", {"raster", "pathTraced"}}, {"description", "How to light the scene."}}}},
        {"mode"});
    add(setLighting, [this](const nlohmann::json& args, CommandReply reply)
    {
        std::string mode = args["mode"].get<std::string>();
        if (!SetLighting(mode))
        {
            reply.Fail("This game has no lighting to set.");
            return;
        }

        std::string message = (mode == "pathTraced") ? "The scene asks to be path traced." : "The scene is drawn raster.";
        const RayTracingService::Capabilities& capabilities = Contexts::Get<RayTracingService>()->GetCapabilities();
        if (mode == "pathTraced" && !capabilities.available)
        {
            message += " This machine draws it raster, because " + capabilities.reason + ".";
        }
        // As every edit during a run is: the world's, not the file's.
        bool saved = !Contexts::Get<GameHost>()->IsRunning();
        if (!saved)
        {
            message += " For this run only: stop puts it back.";
        }
        reply.Succeed(message, {{"lighting", mode}, {"saved", saved}});
    });

    CommandSpec setSky;
    setSky.name = "set_sky";
    setSky.description = "Set the scene's sky, and save it, as the Adjust popup's Sky button does: \"color\", the "
                         "default (skyColor's colour behind the scene, or the editor's), or \"physical\", an "
                         "atmosphere over the scene's sun (photoreal.md M2a) — its sky drawn behind the Game view, "
                         "and every light in physical units: the sun in lux, the fill the sky's, seen at the "
                         "camera's EV100 (set_exposure_value). `distanceScale` (0 to 1000, optional) is what "
                         "every distance is multiplied by for a physical sky's haze over distance, the aerial "
                         "perspective (photoreal.md M6a): 1 the real world's, 10 a 200 m town carrying a 2 km "
                         "city's haze, 0 none. A physical sky may have a stylised horizon (Sands E33), drawn "
                         "raster: `horizonColor` (\"#RRGGBB\"), `horizonAmount` (0 to 1) and `horizonDegrees` "
                         "(0.5 to 90), the sky taken toward that colour at its own luminance, that much at the "
                         "horizon and none that high; any of them gives it one, `horizon` false takes it away. "
                         "During a run it is the run's world only. Answers with the sky the scene now has, its "
                         "distance scale, its horizon and whether it was saved.";
    setSky.category = "authoring";
    setSky.inputSchema = Schema(
        {{"model", {{"type", "string"}, {"enum", {"color", "physical"}}, {"description", "Which sky."}}},
         {"distanceScale", Property("number", "0 to 1000: what distances are multiplied by for the haze.")},
         {"horizon", Property("boolean", "Whether a physical sky has a stylised horizon.")},
         {"horizonColor", Property("string", "The horizon's colour, \"#RRGGBB\".")},
         {"horizonAmount", Property("number", "How far the sky is taken toward it at the horizon, 0 to 1.")},
         {"horizonDegrees", Property("number", "How high it fades out, 0.5 to 90 degrees.")}},
        {"model"});
    add(setSky, [this](const nlohmann::json& args, CommandReply reply)
    {
        std::string model = args["model"].get<std::string>();
        if (!SetSkyModel(model))
        {
            reply.Fail("This game has no sky to choose.");
            return;
        }
        if (args.contains("distanceScale"))
        {
            ComponentField field;
            field.name = "distanceScale";
            field.kind = ComponentField::Kind::Number;
            field.number = args["distanceScale"].get<float>();
            if (!SetCameraFields({field}))
            {
                reply.Fail("The sky is set; its distance scale kept what it had: it is 0 to 1000.");
                return;
            }
        }
        // A stylised horizon (Sands E33): the toggle first, so a colour,
        // amount or height written with it names it again.
        std::vector<ComponentField> horizonFields;
        if (args.contains("horizon"))
        {
            ComponentField field;
            field.name = "skyHorizon";
            field.kind = ComponentField::Kind::Toggle;
            field.toggle = args["horizon"].get<bool>();
            horizonFields.push_back(field);
        }
        if (args.contains("horizonColor"))
        {
            ComponentField field;
            field.name = "skyHorizonColor";
            field.kind = ComponentField::Kind::Color;
            field.text = args["horizonColor"].get<std::string>();
            horizonFields.push_back(field);
        }
        for (const char* name : {"horizonAmount", "horizonDegrees"})
        {
            if (args.contains(name))
            {
                ComponentField field;
                field.name = (std::string(name) == "horizonAmount") ? "skyHorizonAmount" : "skyHorizonDegrees";
                field.kind = ComponentField::Kind::Number;
                field.number = args[name].get<float>();
                horizonFields.push_back(field);
            }
        }
        if (!horizonFields.empty() && !SetCameraFields(horizonFields))
        {
            reply.Fail("The sky is set; its horizon kept what it had: a colour \"#RRGGBB\", an amount 0 to 1, a "
                       "height 0.5 to 90 degrees.");
            return;
        }
        ComponentField distanceScale;
        ReadEnvironmentField("distanceScale", distanceScale);
        nlohmann::json horizon = nlohmann::json::object();
        ComponentField horizonField;
        if (ReadEnvironmentField("skyHorizon", horizonField))
        {
            horizon["on"] = horizonField.toggle;
        }
        if (ReadEnvironmentField("skyHorizonColor", horizonField))
        {
            horizon["color"] = horizonField.text;
        }
        if (ReadEnvironmentField("skyHorizonAmount", horizonField))
        {
            horizon["amount"] = horizonField.number;
        }
        if (ReadEnvironmentField("skyHorizonDegrees", horizonField))
        {
            horizon["degrees"] = horizonField.number;
        }
        bool saved = !Contexts::Get<GameHost>()->IsRunning();
        std::string message = (model == "physical") ? "The scene has a physical sky." : "The scene's sky is a colour.";
        if (!saved)
        {
            message += " For this run only: stop puts it back.";
        }
        reply.Succeed(message, {{"sky", model},
                                {"distanceScale", distanceScale.number},
                                {"horizon", horizon},
                                {"saved", saved}});
    });

    CommandSpec setSunTime;
    setSunTime.name = "set_sun_time";
    setSunTime.description = "Put the sun where it stands at an hour of the day, and save it (photoreal.md M6a): any of "
                             "`hour` (solar time, 0 to 24, noon the highest), `latitude` (degrees, + north), "
                             "`dayOfYear` (1 to 366; 172 the June solstice) and `north` (degrees the world's -Z is "
                             "turned toward +X to be north) sets the scene's \"sunTime\", which then decides the "
                             "sun's direction; `off: true` goes back to the scene's sunDirection. Under a physical "
                             "sky the sun's colour follows its height. Answers with the sun time, the direction "
                             "pointing at the sun and its elevation in degrees.";
    setSunTime.category = "authoring";
    setSunTime.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"hour", Property("number", "Solar time, 0 to 24.")},
          {"latitude", Property("number", "Degrees, -90 to 90; + is north.")},
          {"dayOfYear", Property("number", "1 to 366.")},
          {"north", Property("number", "Degrees, -360 to 360: -Z turned toward +X.")},
          {"off", Property("boolean", "Go back to the scene's sunDirection.")}}}};
    add(setSunTime, [this](const nlohmann::json& args, CommandReply reply)
    {
        std::vector<ComponentField> fields;
        bool turnsOff = args.contains("off") && args["off"].get<bool>();
        for (const char* name : {"hour", "latitude", "dayOfYear", "north"})
        {
            if (args.contains(name))
            {
                ComponentField field;
                field.name = name;
                field.kind = ComponentField::Kind::Number;
                field.number = args[name].get<float>();
                fields.push_back(field);
            }
        }
        if (turnsOff && !fields.empty())
        {
            reply.Fail("Either `off` or the sun's numbers, not both.");
            return;
        }
        ComponentField named;
        named.name = "sunTime";
        named.kind = ComponentField::Kind::Toggle;
        named.toggle = !turnsOff;
        fields.push_back(named);
        if (!SetCameraFields(fields))
        {
            reply.Fail("The sun kept what it had: a number out of range (hour 0 to 24, latitude -90 to 90, dayOfYear "
                       "1 to 366, north -360 to 360), or a game with no sun to set.");
            return;
        }
        nlohmann::json sunTime = nlohmann::json::object();
        float numbers[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        int index = 0;
        for (const char* name : {"hour", "latitude", "dayOfYear", "north"})
        {
            ComponentField field;
            ReadEnvironmentField(name, field);
            sunTime[name] = field.number;
            numbers[index++] = field.number;
        }
        if (turnsOff)
        {
            reply.Succeed("The sun is the scene's sunDirection again.", {{"sunTime", false}});
            return;
        }
        glm::vec3 direction = SunPosition::DirectionAt(numbers[0], numbers[1], numbers[2], numbers[3]);
        float elevation = glm::degrees(std::asin(std::clamp(direction.y, -1.0f, 1.0f)));
        char text[96];
        std::snprintf(text, sizeof(text), "The sun stands %.1f degrees above the horizon.", elevation);
        reply.Succeed(text, {{"sunTime", sunTime},
                             {"sunDirection", {direction.x, direction.y, direction.z}},
                             {"elevationDegrees", elevation}});
    });

    CommandSpec setExposureValue;
    setExposureValue.name = "set_exposure_value";
    setExposureValue.description = "Set the exposure value, EV100, a physical sky's scene is seen at, and save it "
                                   "(photoreal.md M2a): 15 a sunny day's, 12 an overcast one's, 9 a bright "
                                   "interior's, 0 a moonlit street's; higher is darker. -10 to 24. Answers with "
                                   "the EV100 the scene now has.";
    setExposureValue.category = "authoring";
    setExposureValue.inputSchema = Schema({{"ev100", Property("number", "The exposure value at ISO 100.")}}, {"ev100"});
    add(setExposureValue, [this](const nlohmann::json& args, CommandReply reply)
    {
        float ev100 = args["ev100"].get<float>();
        if (!std::isfinite(ev100) || ev100 < -10.0f || ev100 > 24.0f)
        {
            reply.Fail("EV100 is -10 to 24.");
            return;
        }
        if (!SetExposureValue(ev100))
        {
            reply.Fail("This game has no exposure to set.");
            return;
        }
        char ev100Text[32];
        std::snprintf(ev100Text, sizeof(ev100Text), "%g", ev100);
        reply.Succeed(std::string("The scene is seen at EV100 ") + ev100Text + ".", {{"ev100", ev100}});
    });

    CommandSpec setCamera;
    setCamera.name = "set_camera";
    setCamera.description = "Set the scene camera's response, and save it (photoreal.md M2b): any of `autoExposure` "
                            "(a physical sky's light metered as an incident-light meter would, the sun's and the "
                            "sky's on the ground, instead of set_exposure_value's EV100), `ev100Min` (the least "
                            "light that meter opens the camera for, as EV100, -4 to 17: under it the picture "
                            "darkens with the light; -4 unless set), `exposureCompensation` "
                            "(stops, -10 to 10, + brighter, in any scene), `toneMapping` (\"agx\", a camera's "
                            "response, or \"rollOff\", the engine's own curve), `keepColor` (Sands E31, 0 to 1, "
                            "with agx: how much of the light's own hue and saturation a pixel keeps at AgX's "
                            "brightness, toward grey only as far as the screen needs; raster) and `bloom` (0 to 1, how much of "
                            "the light spreads into its surroundings, in a traced frame; 0.01 to 0.03 is a lens's) "
                            "and `grain` (Sands E66a, 0 to 0.2: a fine grain of one tone over a raster Game view, "
                            "new every frame, its spread in the screen's range; 0.03 to 0.05 is a fine one) with "
                            "`grainSize` (a grain's size in the pixels of a picture 1080 high, 0.5 to 8) "
                            "and `ink` (Sands E66c, 0 to 1: an ink line round what stands in a raster Game view, "
                            "read off its depth at silhouettes and creases, the picture taken that far toward a "
                            "dark ink of its own colour) with `inkPixels` (its width in the pixels of a picture "
                            "1080 high, 0.5 to 4), `inkReach` (the metres it is gone by, 1 to 5000) and "
                            "`inkCrease` (a crease's share of a silhouette's line, 0 to 1) "
                            "and `frameInterpolation` (an exported player shows a frame MetalFX makes between each "
                            "two the game draws: twice the frames, a frame later; photoreal.md M7b) and `look` "
                            "(Sands E27, a grade on the picture after the tone curve: any of `contrast`, an S-curve "
                            "about the middle, 1 none, 0.25 to 4; `saturation`, 1 none, 0 grey, to 3; `shadows` and "
                            "`highlights`, \"#RRGGBB\" tints of the dark and the bright, \"\" for none, with "
                            "`shadowsAmount` and `highlightsAmount`, 0 to 1). Answers with the camera as it now is.";
    setCamera.category = "authoring";
    setCamera.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"autoExposure", Property("boolean", "Meter the light under a physical sky.")},
          {"ev100Min", Property("number", "The least light the meter opens the camera for, EV100 -4 to 17.")},
          {"exposureCompensation", Property("number", "Stops, -10 to 10; + is brighter.")},
          {"toneMapping", {{"type", "string"}, {"enum", {"rollOff", "agx"}}, {"description", "The tone curve."}}},
          {"keepColor", Property("number", "With agx, 0 to 1: how much of the light's own colour is kept.")},
          {"bloom", Property("number", "0 to 1: how much of the light spreads.")},
          {"lampBloom", Property("number", "0 to 1: how much of the lamps' light blooms by itself, wide and in its own hue.")},
          {"grain", Property("number", "0 to 0.2: a fine grain's spread over a raster picture.")},
          {"grainSize", Property("number", "0.5 to 8: a grain's size in the pixels of a picture 1080 high.")},
          {"ink", Property("number", "0 to 1: how dark an ink line round what stands is.")},
          {"inkPixels", Property("number", "0.5 to 4: the ink line's width in the pixels of a picture 1080 high.")},
          {"inkReach", Property("number", "1 to 5000: the metres the ink line is gone by.")},
          {"inkCrease", Property("number", "0 to 1: a crease's share of a silhouette's ink line.")},
          {"frameInterpolation", Property("boolean", "Make frames between the game's in an exported player.")},
          {"look",
           {{"type", "object"},
            {"description", "The grade after the tone curve; any of its fields."},
            {"properties",
             {{"contrast", Property("number", "An S-curve about the middle: 1 none, 0.25 to 4.")},
              {"saturation", Property("number", "1 none, 0 grey, up to 3.")},
              {"shadows", Property("string", "The dark's tint, \"#RRGGBB\", or \"\" for none.")},
              {"shadowsAmount", Property("number", "How far the dark is tinted, 0 to 1.")},
              {"highlights", Property("string", "The bright's tint, \"#RRGGBB\", or \"\" for none.")},
              {"highlightsAmount", Property("number", "How far the bright is tinted, 0 to 1.")}}}}}}}};
    add(setCamera, [this](const nlohmann::json& args, CommandReply reply)
    {
        std::vector<ComponentField> fields;
        for (const char* name : {"autoExposure", "frameInterpolation"})
        {
            if (args.contains(name))
            {
                ComponentField field;
                field.name = name;
                field.kind = ComponentField::Kind::Toggle;
                field.toggle = args[name].get<bool>();
                fields.push_back(field);
            }
        }
        for (const char* name : {"exposureCompensation", "ev100Min", "bloom", "lampBloom", "keepColor", "grain", "grainSize",
                                 "ink", "inkPixels", "inkReach", "inkCrease"})
        {
            if (args.contains(name))
            {
                ComponentField field;
                field.name = name;
                field.kind = ComponentField::Kind::Number;
                field.number = args[name].get<float>();
                fields.push_back(field);
            }
        }
        if (args.contains("toneMapping"))
        {
            ComponentField field;
            field.name = "toneMapping";
            field.kind = ComponentField::Kind::Choice;
            field.text = args["toneMapping"].get<std::string>();
            fields.push_back(field);
        }
        // The look's fields, as the game names them (Sands E27).
        struct LookArgument
        {
            const char* argument;
            const char* field;
            bool isColor;
        };
        const LookArgument lookArguments[] = {{"contrast", "lookContrast", false},
                                              {"saturation", "lookSaturation", false},
                                              {"shadows", "lookShadows", true},
                                              {"shadowsAmount", "lookShadowsAmount", false},
                                              {"highlights", "lookHighlights", true},
                                              {"highlightsAmount", "lookHighlightsAmount", false}};
        if (args.contains("look"))
        {
            const nlohmann::json& look = args["look"];
            for (const LookArgument& lookArgument : lookArguments)
            {
                if (!look.contains(lookArgument.argument))
                {
                    continue;
                }
                const nlohmann::json& value = look[lookArgument.argument];
                if (lookArgument.isColor ? !value.is_string() : !value.is_number())
                {
                    reply.Fail(std::string("The look's ") + lookArgument.argument + " is " +
                               (lookArgument.isColor ? "a \"#RRGGBB\" colour, or \"\" for none." : "a number."));
                    return;
                }
                ComponentField field;
                field.name = lookArgument.field;
                field.kind = lookArgument.isColor ? ComponentField::Kind::Color : ComponentField::Kind::Number;
                if (lookArgument.isColor)
                {
                    field.text = value.get<std::string>();
                }
                else
                {
                    field.number = value.get<float>();
                }
                fields.push_back(field);
            }
        }
        if (!SetCameraFields(fields))
        {
            reply.Fail("The camera kept what it had: a value out of range (compensation -10 to 10, ev100Min -4 to "
                       "17, bloom and keepColor 0 to 1, grain 0 to 0.2, grainSize 0.5 to 8, ink and inkCrease 0 to 1, inkPixels 0.5 to 4, inkReach 1 to 5000, the look's contrast 0.25 to 4, saturation 0 to 3, amounts 0 "
                       "to 1, its colours \"#RRGGBB\"), or a game with no camera to set.");
            return;
        }
        nlohmann::json camera = nlohmann::json::object();
        for (const char* name : {"autoExposure", "ev100Min", "exposureCompensation", "toneMapping", "keepColor",
                                 "bloom", "lampBloom", "grain", "grainSize", "ink", "inkPixels", "inkReach", "inkCrease", "ev100",
                                 "frameInterpolation"})
        {
            ComponentField field;
            if (ReadEnvironmentField(name, field))
            {
                camera[name] = (field.kind == ComponentField::Kind::Toggle)   ? nlohmann::json(field.toggle)
                             : (field.kind == ComponentField::Kind::Number) ? nlohmann::json(field.number)
                                                                            : nlohmann::json(field.text);
            }
        }
        nlohmann::json lookNow = nlohmann::json::object();
        for (const LookArgument& lookArgument : lookArguments)
        {
            ComponentField field;
            if (ReadEnvironmentField(lookArgument.field, field))
            {
                lookNow[lookArgument.argument] = lookArgument.isColor ? nlohmann::json(field.text)
                                                                      : nlohmann::json(field.number);
            }
        }
        if (!lookNow.empty())
        {
            camera["look"] = lookNow;
        }
        reply.Succeed("The camera is set.", camera);
    });

    CommandSpec setLightStyle;
    setLightStyle.name = "set_light_style";
    setLightStyle.description = "Set the light's colours, and save them (Sands E27), drawn raster: any of "
                                "`bounceColor` (the ground's colour, \"#RRGGBB\": the fill is then the sky's above "
                                "and the sunlit ground's below, a face lit by each as far as it looks up or down), "
                                "`shadeColor` and `shadeAmount` (0 to 1: the share of a surface's light the fill "
                                "gave it tinted that far by this hue, so shadows are cooled or warmed over the colour "
                                "they fall on) and `sunEdgeColor` and `sunEdgeWidth` (0 to 1: the sun's light tinted "
                                "toward this colour where it ends, over that much of its lit share, at a face's turn "
                                "from the sun and in a penumbra), and a stylised light (Sands E28): `cel` with "
                                "`celEdge`, `celWidth` and `celAmount` (the sun's lit share through a soft step at "
                                "that edge, that wide, mixed in that much: a toon's bands; E67's `celBands`, 1 to 4, steps the "
                                "face's own lit share into that many flat bands, the first at the edge, and `celShine`, 0 "
                                "to 1, is the share of the sun's highlight and the sky's reflection kept; E70's `celNear`, the metres "
                                "from the camera within which a surface is not stepped, whole from 2.4 times as far), `fillStrength` (the fill "
                                "times this, 1 none: lighter, softer shadows), what stands' own light (Sands E107, "
                                "every mesh but the ground, the ground layer and the road): `standingFill` (its fill "
                                "times this over the scene's, 1 none) and `standingShadeColor` with "
                                "`standingShadeAmount` (0 to 1, its shade's hue in place of `shadeColor`'s), the "
                                "sunlit ground's light on it, `standingBounce` (times the sun's on level ground, 0 none) "
                                "of `standingBounceColor`, all of it on a face looking down and `standingBounceSides` (0 to "
                                "1) of it on one upright, half of it at the ground and less up to `standingBounceRise` "
                                "metres, less over ground its layer is off and over a shadow, and "
                                "`rim` with `rimColor`, "
                                "`rimStrength` and `rimPower` (a face's colour lit where it turns from the camera, a "
                                "toy's glow round its edges), `weathering` with `weatheringColor` and "
                                "`weatheringAmount` (0 to 2: every mesh as one that has stood in the desert, dust of "
                                "that colour settled on what faces up and filmed over all, its edges worn; "
                                "realistic-look.md M1), `coat` with `coatAmount` (0 to 1) and `coatRoughness` "
                                "(0.02 to 1: a clear lacquer over every mesh, the sky reflected in it toward a face's "
                                "edge and the sun's highlight off it; realistic-look.md M1b), and (Sands E30) "
                                "`shadowAngularDiameter` (degrees, 0.01 "
                                "to 20: the disk the sun's shadows are cast from, apart from the sun drawn, so they "
                                "soften away from what casts them; `shadowDisk` false gives them back to the sun's) "
                                "and `skyReflection` (0 to 4: how much of the sky above and the sunlit ground below a "
                                "surface that is not metal reflects, times its Fresnel share, most at its edges and "
                                "none when matte; 1 is its own share, more a lacquer's), and (Sands E61b) "
                                "`lightRamp` with `lightRampShade`, `lightRampTurn` and `lightRampLit` (the light on "
                                "a face tinted by where the sun's lit share on it falls: the shade's hue where none "
                                "reaches, the turn's at `lightRampEdge`, the lit's past it by `lightRampSoftness`, "
                                "each at the light's own luminance, mixed in by `lightRampAmount`, in place of the "
                                "shade's tint) and `lightRampHighlight` (0 to 1, the sun's highlight kept), "
                                "`lightRampGrain` (Sands E66d, 0 to 1, a grain fixed to the surface on the faces in "
                                "the ramp's shade) and `lightRampGrainPixels` (1 to 8, a grain's size in pixels), and "
                                "(Sands E61d) `meshPaint` with `meshPaintStrokes` (0 to 1, a brush's strokes laid on "
                                "every mesh in the world, `meshPaintStrokeMetres` wide), `meshPaintEdges` (0 to 2, a "
                                "painted light along the edges that bulge), `meshPaintFlatten` (0 to 1, its maps "
                                "drawn toward their mean) and `meshPaintReach` (metres it fades out by). A colour "
                                "\"\" is none. "
                                "During a run it is the run's world only. "
                                "Answers with the light's colours as they now are.";
    setLightStyle.category = "authoring";
    setLightStyle.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"bounceColor", Property("string", "The ground's colour, \"#RRGGBB\", or \"\" for none.")},
          {"shadeColor", Property("string", "The shade's hue, \"#RRGGBB\", or \"\" for none.")},
          {"shadeAmount", Property("number", "How far the fill's light is tinted by it, 0 to 1.")},
          {"sunEdgeColor", Property("string", "The sun's edge colour, \"#RRGGBB\", or \"\" for none.")},
          {"sunEdgeWidth", Property("number", "Over how much of the sun's lit share, 0 to 1.")},
          {"cel", Property("boolean", "Step the sun's light into bands.")},
          {"celEdge", Property("number", "Where the step is, a lit share 0 to 1.")},
          {"celWidth", Property("number", "How soft the step is, 0.001 to 1.")},
          {"celAmount", Property("number", "How much of the step is used, 0 to 1.")},
          {"celBands", Property("number", "A cel material's flat bands of the face's own light, 1 to 4; 0 the one step.")},
          {"celShine", Property("number", "The share of the highlight and the sky's reflection kept, 0 to 1.")},
          {"celNear", Property("number", "The metres from the camera within which nothing is stepped, 0 to 20; 0 none.")},
          {"fillStrength", Property("number", "The fill times this, 0 to 10; 1 none.")},
          {"standingFill", Property("number", "What stands' fill times this over the scene's, 0 to 10; 1 none.")},
          {"standingShadeColor", Property("string", "What stands' shade's hue, \"#RRGGBB\", or \"\" for the scene's.")},
          {"standingShadeAmount", Property("number", "How far what stands' fill is tinted by it, 0 to 1.")},
          {"standingBounce", Property("number", "The sunlit ground's light on what stands, 0 to 10; 0 none.")},
          {"standingBounceColor", Property("string", "The ground's colour in that light, \"#RRGGBB\".")},
          {"standingBounceSides", Property("number", "The share of it an upright face takes, 0 to 1.")},
          {"standingBounceRise", Property("number", "The metres up from the ground an upright face is lit more, 0 to 100.")},
          {"rim", Property("boolean", "Light the edges that turn from the camera.")},
          {"rimColor", Property("string", "The rim's colour, \"#RRGGBB\".")},
          {"rimStrength", Property("number", "How strong, 0 to 10, of the light on the ground.")},
          {"rimPower", Property("number", "How tight to the edge, 0.5 to 16.")},
          {"weathering", Property("boolean", "Draw every mesh as one that has stood in the desert.")},
          {"weatheringColor", Property("string", "The dust's colour, \"#RRGGBB\".")},
          {"weatheringAmount", Property("number", "How weathered, 0 to 2; 1 as designed.")},
          {"coat", Property("boolean", "Lay a clear, glossy lacquer over every mesh.")},
          {"coatAmount", Property("number", "How much of the lacquer, 0 to 1.")},
          {"coatRoughness", Property("number", "How rough the lacquer, 0.02 (a mirror) to 1.")},
          {"shadowAngularDiameter", Property("number", "The shadows' own sun disk, in degrees, 0.01 to 20.")},
          {"shadowDisk", Property("boolean", "Whether the shadows have a disk of their own.")},
          {"skyReflection", Property("number", "The sky and ground reflected, times Fresnel's share, 0 to 4.")},
          {"lightRamp", Property("boolean", "Tint the light through a ramp of designed colours.")},
          {"lightRampShade", Property("string", "The ramp's hue where no sun reaches, \"#RRGGBB\".")},
          {"lightRampTurn", Property("string", "The ramp's hue at its edge, \"#RRGGBB\".")},
          {"lightRampLit", Property("string", "The ramp's hue in full sun, \"#RRGGBB\".")},
          {"lightRampEdge", Property("number", "The sun's lit share the turn's hue is at, 0 to 1.")},
          {"lightRampSoftness", Property("number", "How far past the edge the lit's hue is reached, 0.001 to 1.")},
          {"lightRampAmount", Property("number", "How much of the ramp is used, 0 to 1.")},
          {"lightRampHighlight", Property("number", "The share of the sun's highlight kept, 0 to 1.")},
          {"lightRampGrain", Property("number", "A grain on the faces in the ramp's shade, 0 to 1.")},
          {"lightRampGrainPixels", Property("number", "The shade's grain's size in pixels, 1 to 8.")},
          {"meshPaint", Property("boolean", "Paint what stands: strokes, painted edges, flattened maps.")},
          {"meshPaintStrokes", Property("number", "How much lighter and darker the strokes make a mesh, 0 to 1.")},
          {"meshPaintStrokeMetres", Property("number", "A stroke's width in metres, 0.005 to 10.")},
          {"meshPaintEdges", Property("number", "The painted light along an edge that bulges, 0 to 2.")},
          {"meshPaintFlatten", Property("number", "How far a mesh's maps are drawn toward their mean, 0 to 1.")},
          {"meshPaintReach", Property("number", "The metres the paint fades out by, 1 to 10000.")}}}};
    add(setLightStyle, [this](const nlohmann::json& args, CommandReply reply)
    {
        const char* colorNames[] = {"bounceColor",    "shadeColor",    "sunEdgeColor", "rimColor",
                                    "lightRampShade", "lightRampTurn", "lightRampLit", "weatheringColor",
                                    "standingShadeColor", "standingBounceColor"};
        const char* numberNames[] = {"shadeAmount",     "sunEdgeWidth",      "celEdge",
                                     "celWidth",        "celAmount",         "celBands",
                                     "celShine",        "celNear",           "fillStrength",
                                     "rimStrength",     "rimPower",          "shadowAngularDiameter",
                                     "skyReflection",   "lightRampEdge",     "lightRampSoftness",
                                     "lightRampAmount", "lightRampHighlight", "lightRampGrain",
                                     "lightRampGrainPixels", "meshPaintStrokes",
                                     "meshPaintStrokeMetres", "meshPaintEdges", "meshPaintFlatten",
                                     "meshPaintReach", "weatheringAmount", "coatAmount", "coatRoughness",
                                     "standingFill", "standingShadeAmount", "standingBounce",
                                     "standingBounceSides", "standingBounceRise"};
        const char* toggleNames[] = {"cel", "rim", "shadowDisk", "lightRamp", "meshPaint", "weathering", "coat"};
        std::vector<ComponentField> fields;
        for (const char* name : toggleNames)
        {
            if (args.contains(name))
            {
                ComponentField field;
                field.name = name;
                field.kind = ComponentField::Kind::Toggle;
                field.toggle = args[name].get<bool>();
                fields.push_back(field);
            }
        }
        for (const char* name : colorNames)
        {
            if (args.contains(name))
            {
                ComponentField field;
                field.name = name;
                field.kind = ComponentField::Kind::Color;
                field.text = args[name].get<std::string>();
                fields.push_back(field);
            }
        }
        for (const char* name : numberNames)
        {
            if (args.contains(name))
            {
                ComponentField field;
                field.name = name;
                field.kind = ComponentField::Kind::Number;
                field.number = args[name].get<float>();
                fields.push_back(field);
            }
        }
        if (!SetCameraFields(fields))
        {
            reply.Fail("The light kept what it had: an amount or a width out of 0 to 1, a reflection out of 0 to 4, "
                       "a shadow disk out of 0.01 to 20 degrees, a colour that is not \"#RRGGBB\", or a game with no "
                       "light to set.");
            return;
        }
        nlohmann::json style = nlohmann::json::object();
        for (const char* name : colorNames)
        {
            ComponentField field;
            if (ReadEnvironmentField(name, field))
            {
                style[name] = field.text;
            }
        }
        for (const char* name : numberNames)
        {
            ComponentField field;
            if (ReadEnvironmentField(name, field))
            {
                style[name] = field.number;
            }
        }
        for (const char* name : toggleNames)
        {
            ComponentField field;
            if (ReadEnvironmentField(name, field))
            {
                style[name] = field.toggle;
            }
        }
        reply.Succeed("The light's colours are set.", style);
    });

    CommandSpec setAmbientOcclusion;
    setAmbientOcclusion.name = "set_ambient_occlusion";
    setAmbientOcclusion.description =
        "Set the scene's ambient occlusion, and save it (Sands E29), drawn raster: the light the fill gives the "
        "opaque picture darkened where things crowd each other, under and round what stands on the ground, in "
        "corners and creases, as the depth it was drawn with says, the sun's light kept (E32). Any of `enabled`, "
        "`radius` (how close two surfaces are, in metres, to darken each other, 0.05 to 10), `strength` (the share "
        "of a wholly crowded point's fill taken away, 0 to 1) and `distance` (how far from the camera it reaches, "
        "in metres, fading over the second half). During "
        "a run it is the run's world only. Answers with the four as they now are.";
    setAmbientOcclusion.category = "authoring";
    setAmbientOcclusion.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the scene's ambient occlusion.")},
          {"radius", Property("number", "How close, in metres, 0.05 to 10.")},
          {"strength", Property("number", "How dark a wholly crowded point is drawn, 0 to 1.")},
          {"distance", Property("number", "How far it reaches, in metres, 1 to 50000.")}}}};
    add(setAmbientOcclusion, [this](const nlohmann::json& args, CommandReply reply)
    {
        // Each argument and the environment field it is.
        struct Named
        {
            const char* argument;
            const char* field;
        };
        const Named numbers[] = {{"radius", "ambientOcclusionRadius"},
                                 {"strength", "ambientOcclusionStrength"},
                                 {"distance", "ambientOcclusionDistance"}};
        std::vector<ComponentField> fields;
        if (args.contains("enabled"))
        {
            ComponentField field;
            field.name = "ambientOcclusion";
            field.kind = ComponentField::Kind::Toggle;
            field.toggle = args["enabled"].get<bool>();
            fields.push_back(field);
        }
        for (const Named& number : numbers)
        {
            if (args.contains(number.argument))
            {
                ComponentField field;
                field.name = number.field;
                field.kind = ComponentField::Kind::Number;
                field.number = args[number.argument].get<float>();
                fields.push_back(field);
            }
        }
        if (!SetCameraFields(fields))
        {
            reply.Fail("The ambient occlusion kept what it had: a radius out of 0.05 to 10 m, a strength out of 0 "
                       "to 1, a distance out of 1 to 50000 m, or a game with no light to set.");
            return;
        }
        nlohmann::json occlusion = nlohmann::json::object();
        ComponentField enabled;
        if (ReadEnvironmentField("ambientOcclusion", enabled))
        {
            occlusion["enabled"] = enabled.toggle;
        }
        for (const Named& number : numbers)
        {
            ComponentField field;
            if (ReadEnvironmentField(number.field, field))
            {
                occlusion[number.argument] = field.number;
            }
        }
        reply.Succeed("The ambient occlusion is set.", occlusion);
    });

    // A haze over distance and a layer of clouds (Sands E35): each argument
    // and the environment field it is, the first a toggle, a colour or numbers.
    struct NamedField
    {
        const char* argument;
        const char* field;
        ComponentField::Kind kind;
    };
    auto setNamedFields = [this](const nlohmann::json& args, const std::vector<NamedField>& named,
                                 std::vector<ComponentField>& outFields)
    {
        for (const NamedField& entry : named)
        {
            if (!args.contains(entry.argument))
            {
                continue;
            }
            ComponentField field;
            field.name = entry.field;
            field.kind = entry.kind;
            if (entry.kind == ComponentField::Kind::Toggle)
            {
                field.toggle = args[entry.argument].get<bool>();
            }
            else if (entry.kind == ComponentField::Kind::Color)
            {
                field.text = args[entry.argument].get<std::string>();
            }
            else
            {
                field.number = args[entry.argument].get<float>();
            }
            outFields.push_back(field);
        }
        return SetCameraFields(outFields);
    };
    auto readNamedFields = [this](const std::vector<NamedField>& named)
    {
        nlohmann::json answer = nlohmann::json::object();
        for (const NamedField& entry : named)
        {
            ComponentField field;
            if (!ReadEnvironmentField(entry.field, field))
            {
                continue;
            }
            if (entry.kind == ComponentField::Kind::Toggle)
            {
                answer[entry.argument] = field.toggle;
            }
            else if (entry.kind == ComponentField::Kind::Color)
            {
                answer[entry.argument] = field.text;
            }
            else
            {
                answer[entry.argument] = field.number;
            }
        }
        return answer;
    };

    CommandSpec setHaze;
    setHaze.name = "set_haze";
    setHaze.description =
        "Set the scene's haze over distance, and save it (Sands E35), drawn raster in the Game view: what is "
        "farther than `start` metres is taken toward the light a level surface of `color` (\"#RRGGBB\") gives "
        "back under the scene's sun and fill, `amount` (0 to 1) of the way at most, 63 % of that `distance` "
        "metres past the start; a physical sky is taken the whole amount toward it at the horizon and none "
        "`degrees` (0.5 to 90) above it. Any of them names it, `enabled` false takes it away. During a run it "
        "is the run's world only. Answers with the six as they now are.";
    setHaze.category = "authoring";
    setHaze.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the scene's haze.")},
          {"color", Property("string", "The haze's colour, \"#RRGGBB\".")},
          {"amount", Property("number", "How far toward it at most, 0 to 1.")},
          {"start", Property("number", "Where it starts, in metres from the camera, 0 to 100000.")},
          {"distance", Property("number", "How far past the start it is 63 % of the most, in metres, 1 to 100000.")},
          {"degrees", Property("number", "How high over the horizon it reaches in the sky, 0.5 to 90.")}}}};
    add(setHaze, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "haze", ComponentField::Kind::Toggle},
                                               {"color", "hazeColor", ComponentField::Kind::Color},
                                               {"amount", "hazeAmount", ComponentField::Kind::Number},
                                               {"start", "hazeStart", ComponentField::Kind::Number},
                                               {"distance", "hazeDistance", ComponentField::Kind::Number},
                                               {"degrees", "hazeDegrees", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The haze kept what it had: a colour \"#RRGGBB\", an amount out of 0 to 1, a start out of 0 "
                       "to 100000 m, a distance out of 1 to 100000 m, a height out of 0.5 to 90 degrees, or a game "
                       "with no light to set.");
            return;
        }
        reply.Succeed("The haze is set.", readNamedFields(named));
    });

    CommandSpec setAir;
    setAir.name = "set_air";
    setAir.description =
        "Set the scene's air between the eye and what it sees, and save it (Sands E89), drawn raster in the Game "
        "view in place of the haze and the tint over distance: what a point sends is taken down by the air "
        "between it and the eye and the air's light is added, as games draw it. The air is `density` (0 to 0.1) "
        "thick a metre at y = 0, thinning to 37 % every `heightMetres` (1 to 100000) above it, none nearer than "
        "`start` metres; `amount` (0 to 1) is the most of the way it takes anything. Its light is the painted "
        "sky's own at the horizon in each direction, its sun's glow on the sun's side, `sky` (0 to 1) of the way "
        "from the light a level surface of `color` (\"#RRGGBB\") gives back. Any of them names it, `enabled` "
        "false takes it away (and the haze and tint are drawn again where named). During a run it is the run's "
        "world only. Answers with them as they now are.";
    setAir.category = "authoring";
    setAir.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the scene's air.")},
          {"density", Property("number", "How thick at y = 0, a metre, 0 to 0.1.")},
          {"heightMetres", Property("number", "How high it thins to 37 %, in metres, 1 to 100000.")},
          {"start", Property("number", "Where it starts, in metres from the camera, 0 to 100000.")},
          {"amount", Property("number", "The most of the way it takes anything, 0 to 1.")},
          {"color", Property("string", "Its colour where the sky's is not taken, \"#RRGGBB\".")},
          {"sky", Property("number", "How much of its light is the painted sky's own, 0 to 1.")}}}};
    add(setAir, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "air", ComponentField::Kind::Toggle},
                                               {"density", "airDensity", ComponentField::Kind::Number},
                                               {"heightMetres", "airHeightMetres", ComponentField::Kind::Number},
                                               {"start", "airStart", ComponentField::Kind::Number},
                                               {"amount", "airAmount", ComponentField::Kind::Number},
                                               {"color", "airColor", ComponentField::Kind::Color},
                                               {"sky", "airSky", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The air kept what it had: a density out of 0 to 0.1, a height out of 1 to 100000 m, a "
                       "start out of 0 to 100000 m, an amount or a sky share out of 0 to 1, a colour "
                       "\"#RRGGBB\", or a game with no light to set.");
            return;
        }
        reply.Succeed("The air is set.", readNamedFields(named));
    });

    CommandSpec setMist;
    setMist.name = "set_mist";
    setMist.description =
        "Set a thin mist lying low in the scene, and save it, drawn raster in the Game view: `density` (0 to 1) "
        "thick a metre at y = 0 and thinning to 37 % every `heightMetres` (0.1 to 1000) above it, so a hollow "
        "holds it and a crest stands clear; none nearer than `start` metres and none past `end`, where it has "
        "faded out. `amount` (0 to 1) is the most of the way it takes anything, `color` (\"#RRGGBB\") the hue "
        "of its one flat light, as bright as the air's, and `wisps` (0 to 1) how far long soft streaks thin and "
        "thicken it. Any of them names it, `enabled` false takes it away. During a run it is the run's world "
        "only. Answers with them as they now are.";
    setMist.category = "authoring";
    setMist.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the scene's low mist.")},
          {"density", Property("number", "How thick at y = 0, a metre, 0 to 1.")},
          {"heightMetres", Property("number", "How high it thins to 37 %, in metres, 0.1 to 1000.")},
          {"start", Property("number", "Where it starts, in metres from the camera, 0 to 100000.")},
          {"end", Property("number", "Where it has faded out, in metres from the camera, 1 to 100000.")},
          {"amount", Property("number", "The most of the way it takes anything, 0 to 1.")},
          {"color", Property("string", "Its colour, \"#RRGGBB\".")},
          {"wisps", Property("number", "How far its streaks thin and thicken it, 0 to 1.")}}}};
    add(setMist, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "mist", ComponentField::Kind::Toggle},
                                               {"density", "mistDensity", ComponentField::Kind::Number},
                                               {"heightMetres", "mistHeightMetres", ComponentField::Kind::Number},
                                               {"start", "mistStart", ComponentField::Kind::Number},
                                               {"end", "mistEnd", ComponentField::Kind::Number},
                                               {"amount", "mistAmount", ComponentField::Kind::Number},
                                               {"color", "mistColor", ComponentField::Kind::Color},
                                               {"wisps", "mistWisps", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The mist kept what it had: a density, an amount or wisps out of 0 to 1, a height out of 0.1 "
                       "to 1000 m, a start out of 0 to 100000 m, an end out of 1 to 100000 m, a colour not "
                       "\"#RRGGBB\", or a game with no light to set.");
            return;
        }
        reply.Succeed("The mist is set.", readNamedFields(named));
    });

    CommandSpec setClouds;
    setClouds.name = "set_clouds";
    setClouds.description =
        "Set the scene's clouds, and save them (Sands E35), drawn raster: one layer `height` metres above y = 0, "
        "a pattern repeating every `size` metres, `cover` (0 to 1) of it cloud, edges `softness` (0 to 1) soft. "
        "A physical sky behind the Game view draws them, lit as a white surface; in either view their shadows "
        "take `shadow` (0 to 1) of the sun's light under them, where the sun's ray meets the layer. `offsetX` "
        "and `offsetZ` (metres) move the pattern, as a game's wind does. Drawn as a picture's (Sands E44): "
        "`detail` (1 to 5, 5 unless named) is the octaves the pattern sums, fewer drawing rounder, puffier "
        "shapes; `litColor` (\"#RRGGBB\") is the colour of their lit side, and `shadeColor` that of their "
        "underside, the band along each cloud's lowest edge, lit as the lit side is, so a light colour is a "
        "light shade (\"\" for either is none: a white surface shaded where more cloud lies toward the sun, as "
        "before). Drawn long (Sands E50): `stretch` (1 to 50, 1 round) is how many times as long as wide they "
        "are, along the direction `stretchAlongX`, `stretchAlongZ` (a game's wind), and `bend` (0 to 1) how far "
        "across a long one wanders along its length, in shares of `size`. Drawn as cloud is (Sands E50): "
        "`thickness` (0 to 20, 0 a picture's cover) is how deep a cloud is where the pattern is highest, so a "
        "thin one is seen through and its thick middle is in its own shade, its edge toward the sun lit; "
        "`wisps` (0 to 1) frays and streaks them along their length. As a volume (Sands E51): `volumetric` "
        "true marches them as heaps, towers or flocks in a shell from `height` to `top` metres, lit by the sun "
        "through the air (a silver lining before it, red from below at sunset), the sky above and the ground "
        "below, in the Game view under a physical sky, their shadows marched toward the sun in either view: "
        "`cover` of the sky as the weather has it, sharpened by `contrast` (0.5 to 8), the weather repeating "
        "every `weatherSize` metres (drawn long by `stretch`), the shape every `size` and the finer noise that "
        "wears its edges (`erosion`, 0 to 1) every `detailSize`; `kind` (0 a flat layer, 0.5 heaped cumulus, "
        "1 towers), `density` (extinction a metre, 0.001 to 1), `cells` (0 to 1, an altocumulus's flock), "
        "`forward` (0 to 0.95, the silver lining) and `ambient` (0 to 4, the sky's and ground's light in "
        "them), `litColor` and `shadeColor` tinting the sun's light in them and the sky's and ground's; false "
        "makes them a layer again. Any of them names them, `enabled` false takes them away. "
        "During a run it is the run's world only. Answers with them as they now are.";
    setClouds.category = "authoring";
    setClouds.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the scene's clouds.")},
          {"cover", Property("number", "The share of the sky that is cloud, 0 to 1.")},
          {"height", Property("number", "The layer's height in metres, 10 to 20000.")},
          {"size", Property("number", "The metres the pattern repeats every, 10 to 1000000.")},
          {"softness", Property("number", "How soft their edges are, 0 to 1.")},
          {"shadow", Property("number", "The share of the sun's light a cloud's shadow takes, 0 to 1.")},
          {"offsetX", Property("number", "Metres the pattern is moved along X.")},
          {"offsetZ", Property("number", "Metres the pattern is moved along Z.")},
          {"detail", Property("number", "The octaves the pattern sums, 1 to 5: fewer are rounder shapes.")},
          {"litColor", Property("string", "Their lit side's colour, \"#RRGGBB\", or \"\" for white.")},
          {"shadeColor", Property("string", "Their underside's colour, lit as the lit side, or \"\" for none.")},
          {"stretch", Property("number", "How many times as long as wide they are, 1 to 50 (1 round).")},
          {"stretchAlongX", Property("number", "The direction they are long along: its X.")},
          {"stretchAlongZ", Property("number", "The direction they are long along: its Z.")},
          {"bend", Property("number", "How far across a long cloud wanders, 0 to 1 of `size` (0 straight).")},
          {"thickness", Property("number", "How deep a cloud is where thickest, 0 to 20 (0 a picture's cover).")},
          {"wisps", Property("number", "How much fine streaks fray them along their length, 0 to 1.")},
          {"volumetric", Property("boolean", "Draw them as a volume of heaps, towers or flocks, marched by rays.")},
          {"top", Property("number", "A volume's top in metres, 100 to 16000 (`height` its base).")},
          {"contrast", Property("number", "How sharply a volume's weather parts cloud from sky, 0.5 to 8.")},
          {"weatherSize", Property("number", "The metres a volume's weather repeats every, 100 to 10000000.")},
          {"detailSize", Property("number", "The metres a volume's finer noise repeats every, 10 to 100000.")},
          {"kind", Property("number", "How high a volume's clouds rise: 0 a flat layer, 0.5 heaped, 1 towers.")},
          {"density", Property("number", "A volume's extinction a metre where whole, 0.001 to 1.")},
          {"erosion", Property("number", "How much the finer noise wears a volume's edges, 0 to 1.")},
          {"cells", Property("number", "How much a volume's weather breaks into an altocumulus's flock, 0 to 1.")},
          {"forward", Property("number", "How much of a volume's light goes on forward (the silver lining), 0 to 0.95.")},
          {"ambient", Property("number", "The share of the sky's and ground's light in a volume, 0 to 4.")},
          {"paint", Property("number", "How much a volume's sunlight is stepped into a lit and a shade side, 0 "
                                       "to 1 (Sands E61c).")},
          {"paintEdge", Property("number", "Where that step is, 0 to 1 of the sunlight that reaches a point.")},
          {"paintSoftness", Property("number", "How soft the step is, 0.01 to 1.")},
          {"strokeStretch", Property("number", "How many times longer along the clouds the noise that wears their "
                                               "edges is drawn, 1 to 8: edges as a brush's strokes.")},
          {"paintCrisp", Property("number", "How far a volume's outline is an edge and not a mist, 0 to 1 (Sands "
                                            "E70).")},
          {"heaps", Property("number", "How much of a volume's clouds are plump heaps, 0 to 1.")},
          {"heapCover", Property("number", "The share of the heaps that stand, 0 to 1.")},
          {"heapSize", Property("number", "The metres the heaps' square of eight by eight repeats every, 1000 to "
                                          "1000000.")}}}};
    add(setClouds, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "clouds", ComponentField::Kind::Toggle},
                                               {"cover", "cloudCover", ComponentField::Kind::Number},
                                               {"height", "cloudHeight", ComponentField::Kind::Number},
                                               {"size", "cloudSize", ComponentField::Kind::Number},
                                               {"softness", "cloudSoftness", ComponentField::Kind::Number},
                                               {"shadow", "cloudShadow", ComponentField::Kind::Number},
                                               {"offsetX", "cloudOffsetX", ComponentField::Kind::Number},
                                               {"offsetZ", "cloudOffsetZ", ComponentField::Kind::Number},
                                               {"detail", "cloudDetail", ComponentField::Kind::Number},
                                               {"litColor", "cloudLitColor", ComponentField::Kind::Color},
                                               {"shadeColor", "cloudShadeColor", ComponentField::Kind::Color},
                                               {"stretch", "cloudStretch", ComponentField::Kind::Number},
                                               {"stretchAlongX", "cloudStretchAlongX", ComponentField::Kind::Number},
                                               {"stretchAlongZ", "cloudStretchAlongZ", ComponentField::Kind::Number},
                                               {"bend", "cloudBend", ComponentField::Kind::Number},
                                               {"thickness", "cloudThickness", ComponentField::Kind::Number},
                                               {"wisps", "cloudWisps", ComponentField::Kind::Number},
                                               {"volumetric", "cloudVolume", ComponentField::Kind::Toggle},
                                               {"top", "cloudTop", ComponentField::Kind::Number},
                                               {"contrast", "cloudContrast", ComponentField::Kind::Number},
                                               {"weatherSize", "cloudWeatherSize", ComponentField::Kind::Number},
                                               {"detailSize", "cloudDetailSize", ComponentField::Kind::Number},
                                               {"kind", "cloudKind", ComponentField::Kind::Number},
                                               {"density", "cloudDensity", ComponentField::Kind::Number},
                                               {"erosion", "cloudErosion", ComponentField::Kind::Number},
                                               {"cells", "cloudCells", ComponentField::Kind::Number},
                                               {"forward", "cloudForward", ComponentField::Kind::Number},
                                               {"ambient", "cloudAmbient", ComponentField::Kind::Number},
                                               {"paint", "cloudPaint", ComponentField::Kind::Number},
                                               {"paintEdge", "cloudPaintEdge", ComponentField::Kind::Number},
                                               {"paintSoftness", "cloudPaintSoftness", ComponentField::Kind::Number},
                                               {"strokeStretch", "cloudStrokeStretch", ComponentField::Kind::Number},
                                               {"paintCrisp", "cloudPaintCrisp", ComponentField::Kind::Number},
                                               {"heaps", "cloudHeaps", ComponentField::Kind::Number},
                                               {"heapCover", "cloudHeapCover", ComponentField::Kind::Number},
                                               {"heapSize", "cloudHeapSize", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The clouds kept what they had: a cover, softness, shadow, bend, wisps, kind, erosion or "
                       "cells out of 0 to 1, a height out of 10 to 20000 m, a top out of 100 to 16000 m, a size out "
                       "of 10 to 1000000 m, a detail out of 1 to 5, a stretch out of 1 to 50, a thickness out of 0 "
                       "to 20, a contrast out of 0.5 to 8, a density out of 0.001 to 1, a forward out of 0 to "
                       "0.95, an ambient out of 0 to 4, a weather or detail size out of its range, a colour not "
                       "\"#RRGGBB\" or \"\", or a game with no light to set.");
            return;
        }
        reply.Succeed("The clouds are set.", readNamedFields(named));
    });

    // A painted sky and a tint over distance (Sands E44).
    CommandSpec setSkyPaint;
    setSkyPaint.name = "set_sky_paint";
    setSkyPaint.description =
        "Paint the scene's physical sky, and save it (Sands E44), drawn raster behind the Game view: a painter's "
        "gradient instead of the atmosphere's sky, `horizon`'s colour (\"#RRGGBB\") at the horizon and below, "
        "`middle`'s `middleDegrees` (0.5 to 89.5) above it and `zenith`'s straight up, eased between them, each "
        "lit as a level surface of that colour is, `brightness` (0 to 8, Sands E108) times over, so it follows the "
        "sun's light through the day and under the moon; round the sun its own light, `glow` (0 to 4) times what a white face turned to it gives back at the "
        "sun, a third of that `glowDegrees` (0.5 to 90) away; `amount` (0 to 1) of the way from the atmosphere's "
        "sky to the paint. The atmosphere still lights the scene. Any of them names it, `enabled` false takes it "
        "away. `grain` (Sands E66e, 0 to 0.2, its spread in the screen's range) and `grainPixels` (1 to 8, a "
        "grain's size in the pixels of a picture 1080 high) lay a grain fixed to the sky's directions over the "
        "sky and its clouds, painted or not, and name no paint. During a run it is the run's world only. Answers with it as it now is.";
    setSkyPaint.category = "authoring";
    setSkyPaint.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Paint the sky.")},
          {"zenith", Property("string", "The colour straight up, \"#RRGGBB\".")},
          {"middle", Property("string", "The colour middleDegrees above the horizon, \"#RRGGBB\".")},
          {"middleDegrees", Property("number", "How high the middle colour is, 0.5 to 89.5 degrees.")},
          {"horizon", Property("string", "The colour at the horizon and below, \"#RRGGBB\".")},
          {"amount", Property("number", "How far from the atmosphere's sky to the paint, 0 to 1.")},
          {"glow", Property("number", "The sun's own light round it, 0 to 4.")},
          {"glowDegrees", Property("number", "How far from the sun the glow falls to a third, 0.5 to 90.")},
          {"brightness", Property("number", "How many times a level surface of each colour's light the paint is, 0 to 8.")},
          {"grain", Property("number", "A grain over the sky and its clouds, 0 to 0.2.")},
          {"grainPixels", Property("number", "The sky's grain's size in pixels, 1 to 8.")}}}};
    add(setSkyPaint, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "skyPaint", ComponentField::Kind::Toggle},
                                               {"zenith", "skyPaintZenith", ComponentField::Kind::Color},
                                               {"middle", "skyPaintMiddle", ComponentField::Kind::Color},
                                               {"middleDegrees", "skyPaintMiddleDegrees",
                                                ComponentField::Kind::Number},
                                               {"horizon", "skyPaintHorizon", ComponentField::Kind::Color},
                                               {"amount", "skyPaintAmount", ComponentField::Kind::Number},
                                               {"glow", "skyPaintGlow", ComponentField::Kind::Number},
                                               {"glowDegrees", "skyPaintGlowDegrees", ComponentField::Kind::Number},
                                               {"brightness", "skyPaintBrightness", ComponentField::Kind::Number},
                                               {"grain", "skyGrain", ComponentField::Kind::Number},
                                               {"grainPixels", "skyGrainPixels", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The sky's paint kept what it had: a colour not \"#RRGGBB\", an amount or glow out of 0 to "
                       "1, a brightness out of 0 to 8, a grain out of 0 to 0.2 or its size out of 1 to 8, a height out of 0.5 to 89.5 degrees, a glow's reach out of 0.5 to 90 degrees, or a game "
                       "with no light to set.");
            return;
        }
        reply.Succeed("The sky's paint is set.", readNamedFields(named));
    });

    // Stars (Sands E46).
    CommandSpec setSkyStars;
    setSkyStars.name = "set_sky_stars";
    setSkyStars.description =
        "Set the stars of the scene's physical sky, and save them (Sands E46), drawn raster behind the Game view: "
        "points of light fixed to the sky's directions, the brightest six times as bright as a white level "
        "surface is lit, times `amount` (0 to 1; a game fades them in by night), `density` (0 to 4) times the engine's count of "
        "them, some 4,000 round the whole sky at 1; each a dot a pixel or two across, most faint and a few "
        "bright, `size` (0.5 to 4) times a bright one's width, faded out over the lowest 15 degrees, under the sun's disk, the clouds and the haze. Any of "
        "them names them, `enabled` false takes them away. During a run it is the run's world only. Answers "
        "with them as they now are.";
    setSkyStars.category = "authoring";
    setSkyStars.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the sky's stars.")},
          {"amount", Property("number", "How bright, 0 to 1: the brightest six times a white level surface's light.")},
          {"density", Property("number", "How many, 0 to 4 times the engine's count.")},
          {"size", Property("number", "A bright one's width, 0.5 to 4 times the engine's.")}}}};
    add(setSkyStars, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "skyStars", ComponentField::Kind::Toggle},
                                               {"amount", "skyStarsAmount", ComponentField::Kind::Number},
                                               {"density", "skyStarsDensity", ComponentField::Kind::Number},
                                               {"size", "skyStarsSize", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The stars kept what they had: an amount out of 0 to 1, a density out of 0 to 4, a size out of 0.5 to 4, or a game "
                       "with no light to set.");
            return;
        }
        reply.Succeed("The stars are set.", readNamedFields(named));
    });

    CommandSpec setSkyMilkyWay;
    setSkyMilkyWay.name = "set_sky_milky_way";
    setSkyMilkyWay.description =
        "Set the Milky Way of the scene's physical sky, and save it, drawn raster behind the Game view: a soft band "
        "of light right across the sky, fixed to its directions as the stars are, highest (`height`, 0 to 90 "
        "degrees) over the compass direction `toward` (0 north, 90 east), its light falling to a third `degrees` (2 "
        "to 45) to either side; `color` its body and `heart` its brightest middle (\"#RRGGBB\"), as bright "
        "as the light makes a level face and not tinted by it, laid over `amount` (0 to 1; a game fades it in by night) of the sky where it is "
        "thickest. Hidden by a sky too bright for stars. Any of them names it, `enabled` false takes it away. "
        "During a run it is the run's world only. Answers with it as it now is.";
    setSkyMilkyWay.category = "authoring";
    setSkyMilkyWay.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the sky's Milky Way.")},
          {"amount", Property("number", "How much of the sky it covers where it is thickest, 0 to 1.")},
          {"color", Property("string", "Its body's colour, \"#RRGGBB\".")},
          {"heart", Property("string", "Its brightest middle's colour, \"#RRGGBB\".")},
          {"degrees", Property("number", "How far to either side its light falls to a third, 2 to 45.")},
          {"height", Property("number", "How high it rises, 0 to 90 degrees.")},
          {"toward", Property("number", "The compass direction it is highest over, 0 north, 90 east.")}}}};
    add(setSkyMilkyWay, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "skyMilkyWay", ComponentField::Kind::Toggle},
                                               {"amount", "skyMilkyWayAmount", ComponentField::Kind::Number},
                                               {"color", "skyMilkyWayColor", ComponentField::Kind::Color},
                                               {"heart", "skyMilkyWayHeart", ComponentField::Kind::Color},
                                               {"degrees", "skyMilkyWayDegrees", ComponentField::Kind::Number},
                                               {"height", "skyMilkyWayHeight", ComponentField::Kind::Number},
                                               {"toward", "skyMilkyWayToward", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The Milky Way kept what it had: a colour not \"#RRGGBB\", an amount out of 0 to 1, a width "
                       "out of 2 to 45 degrees, a height out of 0 to 90, or a game with no light to set.");
            return;
        }
        reply.Succeed("The Milky Way is set.", readNamedFields(named));
    });

    CommandSpec setSkyMoon;
    setSkyMoon.name = "set_sky_moon";
    setSkyMoon.description =
        "Set the moon of the scene's physical sky, and save it, drawn raster behind the Game view: a disk of its "
        "own that lights nothing, where the sun would stand at `hour` (0 to 24) of `dayOfYear` (1 to 366) by the "
        "scene's sunTime, so a full moon is half a day and half a year from the sun; `degrees` (0.1 to 40) across, "
        "`color` its face and `shade` its few soft seas (\"#RRGGBB\"), each as bright as a level surface of it is lit and not tinted by that light, "
        "`brightness` (0 to 32) times over; round it the sky lit by it, `glow` (0 to 1) of its face's, a third of "
        "that `glowDegrees` (0.5 to 90) away; `amount` (0 to 1) of it there. It covers the stars and the sun's "
        "disk; the clouds and the ground are before it. Any of them names it, `enabled` false takes it away. "
        "During a run it is the run's world only. Answers with it as it now is.";
    setSkyMoon.category = "authoring";
    setSkyMoon.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the sky's moon.")},
          {"amount", Property("number", "How much of it is there, 0 to 1.")},
          {"hour", Property("number", "The hour the sun would stand where it does, 0 to 24.")},
          {"dayOfYear", Property("number", "The day of the year the sun would, 1 to 366.")},
          {"degrees", Property("number", "How wide it is, 0.1 to 40 degrees.")},
          {"color", Property("string", "Its face's colour, \"#RRGGBB\".")},
          {"shade", Property("string", "Its seas' colour, \"#RRGGBB\".")},
          {"brightness", Property("number", "How many times a level surface of its colour's light it is, 0 to 32.")},
          {"glow", Property("number", "Its own light round it, 0 to 1 of its face's.")},
          {"glowDegrees", Property("number", "How far from it the glow falls to a third, 0.5 to 90.")}}}};
    add(setSkyMoon, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "skyMoon", ComponentField::Kind::Toggle},
                                               {"amount", "skyMoonAmount", ComponentField::Kind::Number},
                                               {"hour", "skyMoonHour", ComponentField::Kind::Number},
                                               {"dayOfYear", "skyMoonDayOfYear", ComponentField::Kind::Number},
                                               {"degrees", "skyMoonDegrees", ComponentField::Kind::Number},
                                               {"color", "skyMoonColor", ComponentField::Kind::Color},
                                               {"shade", "skyMoonShade", ComponentField::Kind::Color},
                                               {"brightness", "skyMoonBrightness", ComponentField::Kind::Number},
                                               {"glow", "skyMoonGlow", ComponentField::Kind::Number},
                                               {"glowDegrees", "skyMoonGlowDegrees", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The moon kept what it had: a colour not \"#RRGGBB\", an amount or glow out of 0 to 1, an "
                       "hour, a day, a width or a brightness out of its range, or a game with no light to set.");
            return;
        }
        reply.Succeed("The moon is set.", readNamedFields(named));
    });

    CommandSpec setDistanceTint;
    setDistanceTint.name = "set_distance_tint";
    setDistanceTint.description =
        "Set the scene's tint over distance, and save it (Sands E44), drawn raster in the Game view: what is lit "
        "farther than `start` metres keeps its light and shade, its light times `color` (\"#RRGGBB\") by "
        "`amount` (0 to 1) at most, 63 % of that `distance` metres past the start, so the far world turns toward "
        "a hue (a desert's dunes toward red) rather than being covered; the air and the haze still pale it "
        "after. `flatten` (0 to 1, Sands E61a) draws the far world's light and shade that share of the way, by "
        "the same curve, toward the light a level face of its colour gets, a cloud's shadow kept, so far hills "
        "read as flat shapes. Any of them names it, `enabled` false takes it away. During a run it is the run's "
        "world only. Answers with it as it now is.";
    setDistanceTint.category = "authoring";
    setDistanceTint.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Tint the far world.")},
          {"color", Property("string", "The colour the far world's light is multiplied by, \"#RRGGBB\".")},
          {"amount", Property("number", "How far toward it at most, 0 to 1.")},
          {"start", Property("number", "Where it starts, in metres from the camera, 0 to 100000.")},
          {"distance", Property("number", "How far past the start it is 63 % of the most, in metres, 1 to 100000.")},
          {"flatten", Property("number", "How far toward a level face's light the far world's light and shade are "
                                         "drawn by the same curve, 0 to 1 (Sands E61a): far hills as flat shapes.")}}}};
    add(setDistanceTint, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "distanceTint", ComponentField::Kind::Toggle},
                                               {"color", "distanceTintColor", ComponentField::Kind::Color},
                                               {"amount", "distanceTintAmount", ComponentField::Kind::Number},
                                               {"start", "distanceTintStart", ComponentField::Kind::Number},
                                               {"distance", "distanceTintDistance", ComponentField::Kind::Number},
                                               {"flatten", "distanceTintFlatten", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The tint kept what it had: a colour not \"#RRGGBB\", an amount out of 0 to 1, a start out "
                       "of 0 to 100000 m, a distance out of 1 to 100000 m, a flatten out of 0 to 1, or a game with "
                       "no light to set.");
            return;
        }
        reply.Succeed("The tint over distance is set.", readNamedFields(named));
    });

    CommandSpec setWorldBend;
    setWorldBend.name = "set_world_bend";
    setWorldBend.description =
        "Bend the world into a dome about the camera, and save it (WorldBend.h), drawn raster in the Game view: far "
        "off everything, the sky by the skyline too, is seen `degrees` (0 to 20) lower than it stands, and nothing "
        "by the camera's feet; it comes in over about `metres` (1 to 1000). The picture's alone: what stands where, "
        "and its shadow, is as it was. Either of them names it, `enabled` false takes it away. During a run it is "
        "the run's world only. Answers with it as it now is.";
    setWorldBend.category = "authoring";
    setWorldBend.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Bend the world.")},
          {"degrees", Property("number", "How much lower the far world is seen, 0 to 20.")},
          {"metres", Property("number", "Over how far it comes in, 1 to 1000.")}}}};
    add(setWorldBend, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "worldBend", ComponentField::Kind::Toggle},
                                               {"degrees", "worldBendDegrees", ComponentField::Kind::Number},
                                               {"metres", "worldBendMetres", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The bend kept what it had: degrees out of 0 to 20, metres out of 1 to 1000, or a game with "
                       "no light to set.");
            return;
        }
        reply.Succeed("The world's bend is set.", readNamedFields(named));
    });

    CommandSpec setHeatShimmer;
    setHeatShimmer.name = "set_heat_shimmer";
    setHeatShimmer.description =
        "Set the heat's shimmer, and save it (Sands E38), drawn raster in the Game view: ground farther than "
        "`start` metres (all of it at twice that) and the sky within `degrees` (0.1 to 45) of the horizon drawn "
        "a little off their place by a wave that climbs, at most `amount` (0 to 0.02) of the picture's height; "
        "`phase` is the wave's time in seconds, which a game moves by its clock. Any of them names it, `enabled` "
        "false takes it away. During a run it is the run's world only. Answers with it as it now is.";
    setHeatShimmer.category = "authoring";
    setHeatShimmer.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the heat's shimmer.")},
          {"amount", Property("number", "How far a pixel is drawn off its place at most, a share of the height.")},
          {"start", Property("number", "From how far the ground shimmers, in metres.")},
          {"degrees", Property("number", "How high over the horizon the sky shimmers, 0.1 to 45.")},
          {"phase", Property("number", "The wave's time, in seconds.")}}}};
    add(setHeatShimmer, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "heatShimmer", ComponentField::Kind::Toggle},
                                               {"amount", "heatShimmerAmount", ComponentField::Kind::Number},
                                               {"start", "heatShimmerStart", ComponentField::Kind::Number},
                                               {"degrees", "heatShimmerDegrees", ComponentField::Kind::Number},
                                               {"phase", "heatShimmerPhase", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The shimmer kept what it had: an amount out of 0 to 0.02, a start out of 0 to 100000 m, a "
                       "height out of 0.1 to 45 degrees, or a game with no light to set.");
            return;
        }
        reply.Succeed("The heat's shimmer is set.", readNamedFields(named));
    });

    CommandSpec setMirage;
    setMirage.name = "set_mirage";
    setMirage.description =
        "Set the heat's mirage, and save it (Sands E43), drawn raster in the Game view: far ground the view meets "
        "at less than `degrees` (0.05 to 5) shows what stands over it mirrored, the sky by the horizon and a far "
        "ridge upside down, as a hot layer of air over the ground turns those rays back up; `amount` (0 to 1) of "
        "the way at most, from `start` metres (all of it at twice that), in patches `patchMetres` across where "
        "the layer is thicker or thinner (0 for an even layer); `phase` is its shimmer's time in seconds, which a "
        "game moves by its clock. Any of them names it, `enabled` false takes it away. During a run it is the "
        "run's world only. Answers with it as it now is.";
    setMirage.category = "authoring";
    setMirage.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the heat's mirage.")},
          {"amount", Property("number", "How much of the ground the mirrored picture takes at most, 0 to 1.")},
          {"degrees", Property("number", "The steepest the view may meet the ground and be turned up, 0.05 to 5.")},
          {"start", Property("number", "From how far the ground mirrors, in metres.")},
          {"patchMetres", Property("number", "How wide its patches are, in metres; 0 for an even layer.")},
          {"phase", Property("number", "Its shimmer's time, in seconds.")}}}};
    add(setMirage, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "mirage", ComponentField::Kind::Toggle},
                                               {"amount", "mirageAmount", ComponentField::Kind::Number},
                                               {"degrees", "mirageDegrees", ComponentField::Kind::Number},
                                               {"start", "mirageStart", ComponentField::Kind::Number},
                                               {"patchMetres", "miragePatchMetres", ComponentField::Kind::Number},
                                               {"phase", "miragePhase", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The mirage kept what it had: an amount out of 0 to 1, a height out of 0.05 to 5 degrees, a "
                       "start or a patch size out of 0 to 100000 m, or a game with no light to set.");
            return;
        }
        reply.Succeed("The heat's mirage is set.", readNamedFields(named));
    });

    CommandSpec setSunShafts;
    setSunShafts.name = "set_sun_shafts";
    setSunShafts.description =
        "Set the sun's shafts, and save them (Sands), drawn raster in the Game view: the air between the camera and "
        "what it sees warmed by the sun on the sun's side, with the shade of what stands, objects and dunes, left in "
        "it. `amount` (0 to 8) is how strong, 1 a calm evening's, `color` tints the sun's own light, the air counts "
        "from `start` metres before the eye and thins out over `distance` metres (15 to 1000). None with the "
        "player's soft shadows off. Any of them names it, `enabled` false takes it away. During a run it is the "
        "run's world only. Answers with them as they now are.";
    setSunShafts.category = "authoring";
    setSunShafts.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Draw the sun's shafts.")},
          {"amount", Property("number", "How strong they are, 0 to 8.")},
          {"color", Property("string", "What tints the sun's light in them, #RRGGBB.")},
          {"start", Property("number", "The metres before the eye without any, 0 to 1000.")},
          {"distance", Property("number", "The metres the air thins out over, 15 to 1000.")}}}};
    add(setSunShafts, [setNamedFields, readNamedFields](const nlohmann::json& args, CommandReply reply)
    {
        const std::vector<NamedField> named = {{"enabled", "sunShafts", ComponentField::Kind::Toggle},
                                               {"amount", "sunShaftsAmount", ComponentField::Kind::Number},
                                               {"color", "sunShaftsColor", ComponentField::Kind::Color},
                                               {"start", "sunShaftsStart", ComponentField::Kind::Number},
                                               {"distance", "sunShaftsDistance", ComponentField::Kind::Number}};
        std::vector<ComponentField> fields;
        if (!setNamedFields(args, named, fields))
        {
            reply.Fail("The shafts kept what they had: an amount out of 0 to 8, a start out of 0 to 1000 m, a "
                       "distance out of 15 to 1000 m, a colour that is not #RRGGBB, or a game with no light to set.");
            return;
        }
        reply.Succeed("The sun's shafts are set.", readNamedFields(named));
    });

    CommandSpec showSkyColorPicker;
    showSkyColorPicker.name = "show_sky_color_picker";
    showSkyColorPicker.description = "Open the colour picker card for the sky, as a click on the Sky color swatch in "
                                     "the Adjust popup does: the popup opened if it is not, and beside the swatch a "
                                     "saturation-brightness square and a hue strip, which change the sky as they are "
                                     "dragged and save the scene when the drag ends. set_sky_color sets it by its hex.";
    showSkyColorPicker.category = "authoring";
    add(showSkyColorPicker, [this](const nlohmann::json&, CommandReply reply)
    {
        if (!OpenSkyColorPicker())
        {
            reply.Fail("This game has no sky to set.");
            return;
        }
        reply.Succeed("The sky's colour picker is open.");
    });

    CommandSpec setEditorCamera;
    setEditorCamera.name = "set_editor_camera";
    setEditorCamera.description = "Put the Scene view's camera exactly somewhere: looking at a focus point from a yaw "
                                  "and a pitch in degrees and a distance back, any of them, the rest kept. The pitch "
                                  "goes no further than straight up or down and the distance keeps to the wheel's "
                                  "range. "
                                  "For a shot that can be taken again from the same place.";
    setEditorCamera.category = "camera";
    setEditorCamera.inputSchema =
        Schema({{"focus", Property("array", "[x, y, z]: the point it looks at and orbits.")},
                {"yawDegrees", Property("number", "About the vertical; 0 looks along -Z.")},
                {"pitchDegrees", Property("number", "Above the horizon, between -90 and 90.")},
                {"distance", Property("number", "How far back from the focus point, in world units.")}});
    add(setEditorCamera, [gameHost](const nlohmann::json& args, CommandReply reply)
    {
        const EditorCamera& camera = gameHost->SceneViewCamera();
        glm::vec3 focus = camera.FocusPoint();
        std::string problem;
        if (args.contains("focus") && !ReadVector(args["focus"], "focus", focus, problem))
        {
            reply.Fail(problem);
            return;
        }
        float yaw = args.contains("yawDegrees") ? args["yawDegrees"].get<float>() : camera.YawDegrees();
        float pitch = args.contains("pitchDegrees") ? args["pitchDegrees"].get<float>() : camera.PitchDegrees();
        float distance = args.contains("distance") ? args["distance"].get<float>() : camera.Distance();

        gameHost->PlaceSceneCamera(focus, yaw, pitch, distance);
        reply.Succeed("The Scene camera is placed.",
                      {{"sceneCamera", {{"focus", VectorJson(camera.FocusPoint())},
                                        {"eye", VectorJson(camera.EyePosition())},
                                        {"yawDegrees", camera.YawDegrees()},
                                        {"pitchDegrees", camera.PitchDegrees()},
                                        {"distance", camera.Distance()}}}});
    });

    // The Scene camera as the commands below answer it: where it is, so an
    // agent checks the turn by numbers.
    auto sceneCameraJson = [gameHost]()
    {
        const EditorCamera& camera = gameHost->SceneViewCamera();
        return nlohmann::json{{"focus", VectorJson(camera.FocusPoint())},
                              {"eye", VectorJson(camera.EyePosition())},
                              {"yawDegrees", camera.YawDegrees()},
                              {"pitchDegrees", camera.PitchDegrees()},
                              {"distance", camera.Distance()},
                              {"zoomPercentage", camera.ZoomPercentage()}};
    };

    CommandSpec lookFromSide;
    lookFromSide.name = "look_from_side";
    lookFromSide.description = "Turn the Scene view's camera to look along one of the world's axes, as Blender's "
                               "numpad views do: from the top (down -Y, -Z up on screen), the bottom, the front "
                               "(from +Z, down -Z), the back, the right (from +X) or the left. The focus point and "
                               "distance stay; the view holds exactly until the next drag. Answers where the "
                               "camera now is.";
    lookFromSide.category = "camera";
    nlohmann::json sideProperty = Property("string", "Which side to look from.");
    sideProperty["enum"] = {"top", "bottom", "front", "back", "right", "left"};
    lookFromSide.inputSchema = Schema({{"side", sideProperty}}, {"side"});
    add(lookFromSide, [gameHost, sceneCameraJson](const nlohmann::json& args, CommandReply reply)
    {
        static const std::map<std::string, void (EditorCamera::*)()> looks = {
            {"top", &EditorCamera::LookTopView},     {"bottom", &EditorCamera::LookBottomView},
            {"front", &EditorCamera::LookFrontView}, {"back", &EditorCamera::LookBackView},
            {"right", &EditorCamera::LookRightView}, {"left", &EditorCamera::LookLeftView}};
        std::string side = args["side"].get<std::string>();
        EditorCamera& camera = gameHost->SceneViewCameraToMove();
        (camera.*looks.at(side))();
        reply.Succeed("The Scene camera looks from the " + side + ".", {{"sceneCamera", sceneCameraJson()}});
    });

    CommandSpec setSceneZoom;
    setSceneZoom.name = "set_scene_zoom";
    setSceneZoom.description = "Move the Scene view's camera in or out along its line of sight to a zoom given as a "
                               "percentage of the shot the project opened with: 100 is that shot, 200 twice as "
                               "close, 50 twice as far. The focus point and angles stay, and the distance keeps to "
                               "the wheel's range, so the answer's zoomPercentage may stop short of the one asked.";
    setSceneZoom.category = "camera";
    nlohmann::json percentageProperty = Property("number", "Greater than 0; 100 is the opening shot.");
    percentageProperty["exclusiveMinimum"] = 0;
    setSceneZoom.inputSchema = Schema({{"percentage", percentageProperty}}, {"percentage"});
    add(setSceneZoom, [gameHost, sceneCameraJson](const nlohmann::json& args, CommandReply reply)
    {
        float percentage = args["percentage"].get<float>();
        if (percentage <= 0.0f)
        {
            reply.Fail("The percentage must be greater than 0.");
            return;
        }
        EditorCamera& camera = gameHost->SceneViewCameraToMove();
        camera.SetZoom(percentage);
        char zoomText[32];
        std::snprintf(zoomText, sizeof(zoomText), "%g", camera.ZoomPercentage());
        reply.Succeed(std::string("The Scene camera is at ") + zoomText + " % zoom.",
                      {{"sceneCamera", sceneCameraJson()}});
    });

    CommandSpec focusObject;
    focusObject.name = "focus_object";
    focusObject.description = "Frame an object in the Scene view as focus_selection (F) frames the selection, "
                              "centred in what the side panel leaves of the viewport and backed off until it "
                              "fits, keeping the camera's angle, but leaving the selection as it is. Needs the "
                              "Scene view.";
    focusObject.category = "camera";
    focusObject.inputSchema =
        Schema({{"object", Property("string", "The object to frame, as list_objects names it.")}}, {"object"});
    add(focusObject,
        [gameHost, sceneCameraJson](const nlohmann::json& args, CommandReply reply)
        {
            std::string objectName = args["object"].get<std::string>();
            std::vector<std::string> names;
            if (!GameListsObject(gameHost->ActiveGame(), objectName, names))
            {
                FailNoSuchObject(reply, objectName, names);
                return;
            }
            if (!gameHost->FocusObject(objectName))
            {
                reply.Fail("The game cannot say where " + objectName + " is.");
                return;
            }
            reply.Succeed("Focused: " + objectName + ".",
                          {{"object", objectName}, {"sceneCamera", sceneCameraJson()}});
        },
        [this, gameHost]()
        {
            std::string unavailable = ProjectUnavailability();
            if (!unavailable.empty())
            {
                return unavailable;
            }
            if (gameHost->ActiveView() != GameView::Scene)
            {
                return std::string("The Scene view is not showing: set_view scene first.");
            }
            return std::string();
        });

    CommandSpec focusWorldOrigin;
    focusWorldOrigin.name = "focus_world_origin";
    focusWorldOrigin.description = "Bring the Scene view's camera to the world's origin, (0, 0, 0): it slides there "
                                   "without turning or zooming, and the origin is centred in what the side panel "
                                   "leaves of the viewport, as focus_selection centres the selection. The selection "
                                   "is left as it is. Needs the Scene view.";
    focusWorldOrigin.category = "camera";
    add(focusWorldOrigin,
        [gameHost, sceneCameraJson](const nlohmann::json&, CommandReply reply)
        {
            if (!gameHost->FocusWorldOrigin())
            {
                reply.Fail("The Scene view is not showing: set_view scene first.");
                return;
            }
            reply.Succeed("Focused: the world's origin.", {{"sceneCamera", sceneCameraJson()}});
        },
        [this, gameHost]()
        {
            std::string unavailable = ProjectUnavailability();
            if (!unavailable.empty())
            {
                return unavailable;
            }
            if (gameHost->ActiveView() != GameView::Scene)
            {
                return std::string("The Scene view is not showing: set_view scene first.");
            }
            return std::string();
        });

    // --- The build and the trust question ---

    CommandSpec build;
    build.name = "build";
    build.description = "Build the open project's code again and swap the rebuilt game in, as Cmd+B (Ctrl+B on "
                        "Windows) does. Answers once the build is over: how long it took, or the compiler's "
                        "errors, or that its code is waiting on trust (trust_code).";
    build.category = "build";
    add(build, [this](const nlohmann::json&, CommandReply reply)
    {
        ProjectBuilder::Project project = ProjectBuilder::ActiveProject();
        if (!ProjectBuilder::IsBuiltByEditor(project) && project.buildCommand.empty())
        {
            reply.Fail("Nothing to build: " + project.module + " is the engine's own.");
            return;
        }
        RebuildProject();
        WaitForBuild(reply, "build");
    });

    // Both answers need the question to be up.
    auto trustUnavailability = [this]()
    {
        std::string unavailable = ProjectUnavailability();
        if (!unavailable.empty())
        {
            return unavailable;
        }
        return Contexts::Get<ProjectBuilder>()->PendingTrust().has_value() ? std::string()
                                                                           : std::string("No code is waiting on trust.");
    };

    CommandSpec trustCode;
    trustCode.name = "trust_code";
    trustCode.description = "Answer yes to \"Build and run it?\", the question the editor asks before it builds "
                            "code it was not trusted with (a file under src/ edited outside it): the code is "
                            "recorded as trusted for this project and built. Answers once the build is over. The "
                            "log names the agent that said yes.";
    trustCode.category = "build";
    add(
        trustCode,
        [this](const nlohmann::json&, CommandReply reply)
        {
            Contexts::Get<ProjectBuilder>()->TrustPendingCode();
            WaitForBuild(reply, "trust");
        },
        trustUnavailability);

    CommandSpec declineCode;
    declineCode.name = "decline_code";
    declineCode.description = "Answer no to \"Build and run it?\": the project stays unbuilt until it is opened "
                              "again.";
    declineCode.category = "build";
    add(
        declineCode,
        [](const nlohmann::json&, CommandReply reply)
        {
            Contexts::Get<ProjectBuilder>()->DeclinePendingCode();
            reply.Succeed("Declined: the project stays unbuilt until it is opened again.");
        },
        trustUnavailability);

    CommandSpec stopBuild;
    stopBuild.name = "stop_build";
    stopBuild.description = "Stop the build that is running, as the Build card's Stop does, and keep the project "
                            "open: its compilers are ended, the objects already compiled kept for the next build, "
                            "and the game that was in stays in. A build waiting on trust is given up the same way. "
                            "The build command waiting on it answers ok false.";
    stopBuild.category = "build";
    add(
        stopBuild,
        [this](const nlohmann::json&, CommandReply reply)
        {
            Contexts::Get<ProjectBuilder>()->ForgetProject();
            stoppedBuildCount++;
            reply.Succeed("The build is stopped; the game that was in stays.");
        },
        [this]()
        {
            std::string unavailable = ProjectUnavailability();
            if (!unavailable.empty())
            {
                return unavailable;
            }
            return Contexts::Get<ProjectBuilder>()->IsBusy() ? std::string() : std::string("No build is running.");
        });

    // --- Projects ---

    // Home's and the editor's: what opens or leaves a project is offered on
    // either, and nowhere else (not while the export runs).
    auto projectScreens = [this]()
    {
        if (ui.activeSceneType == EditorScene::Shell)
        {
            return std::string("A tab's project is in front of this window: its own agent port drives it "
                               "(list_tabs), and a tab on Home here opens projects (select_tab it, or new_tab).");
        }
        if (ui.activeSceneType != EditorScene::Home && ui.activeSceneType != EditorScene::Project)
        {
            return std::string("The editor is busy on another screen.");
        }
        return std::string();
    };

    CommandSpec listProjects;
    listProjects.name = "list_projects";
    listProjects.description = "List the projects Home lists, each with its title and directory, and which one is "
                               "open. open_project takes the directory. Changes nothing.";
    listProjects.category = "project";
    listProjects.readsOnly = true;
    add(
        listProjects,
        [](const nlohmann::json&, CommandReply reply)
        {
            ProjectService* projectService = Contexts::Get<ProjectService>();
            nlohmann::json projects = nlohmann::json::array();
            {
                std::lock_guard<std::mutex> lock(projectService->projectMutex);
                if (!projectService->activeProjectDirectory.empty())
                {
                    projects.push_back({{"title", projectService->activeProjectTitle},
                                        {"directory", projectService->activeProjectDirectory},
                                        {"open", true}});
                }
                for (const auto& project : projectService->savedProjects)
                {
                    projects.push_back({{"title", project.title}, {"directory", project.directory}, {"open", false}});
                }
            }
            reply.Succeed(std::to_string(projects.size()) + " project(s).", {{"projects", projects}});
        },
        []()
        {
            return std::string();
        });

    CommandSpec openProject;
    openProject.name = "open_project";
    openProject.description = "Open a project by its directory, as a row on Home does: the open one is left first "
                              "(saved, as Home saves it), and the answer comes once its game is in — after its "
                              "first build for a project the editor builds — or says why not. list_projects gives "
                              "the directories; any project directory on disk opens too.";
    openProject.category = "project";
    openProject.inputSchema = Schema({{"path", Property("string", "The project's directory, as list_projects gives it.")}},
                                     {"path"});
    add(
        openProject,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            std::string path = args["path"].get<std::string>();
            // In a window's shell Home is a tab of no process: the project
            // opens in that tab's own process, started in its place
            // (editor-tabs-shell.md D10).
            TabService* tabs = Contexts::Get<TabService>();
            if (tabs->IsShell())
            {
                tabs->OpenFromHomeCommand(path, std::string(), reply);
                return;
            }
            // A project is open in one editor at a time (editor-tabs.md D6).
            int holderPort = 0;
            bool isHolderInWindow = false;
            long holder = Contexts::Get<TabService>()->ProjectOpenElsewhere(path, holderPort, isHolderInWindow);
            if (holder != 0)
            {
                reply.Fail("That project is open in another editor (pid " + std::to_string(holder) + ", agent port " +
                               std::to_string(holderPort) + ")" +
                               (isHolderInWindow ? ", a tab of this window: select_tab shows it." : "."),
                           {{"pid", holder}, {"agentPort", holderPort}, {"inThisWindow", isHolderInWindow}});
                return;
            }
            actionTiming.openAskedAt = std::chrono::steady_clock::now();
            actionTiming.isOpenTimed = true;
            if (ui.activeSceneType == EditorScene::Project)
            {
                GoHome();
            }
            if (!Contexts::Get<ProjectService>()->OpenProjectAt(path))
            {
                reply.Fail("No project is at " + path + ": a project is a directory holding project.json.");
                return;
            }
            EnterOpenedProject();
            WaitForBuild(reply, "open");
        },
        projectScreens);

    CommandSpec newProject;
    newProject.name = "new_project";
    newProject.description = "Make a new project, as Home's New Project does — the template's game and a scene "
                             "with a Main Camera in a directory of its own — and open it, answering once it is "
                             "built and in.";
    newProject.category = "project";
    newProject.inputSchema = Schema({{"title", Property("string", "Its title; \"New Project\" when left out.")}});
    add(
        newProject,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            std::string title = args.contains("title") ? args["title"].get<std::string>() : "New Project";
            if (title.empty())
            {
                title = "New Project";
            }
            TabService* tabs = Contexts::Get<TabService>();
            if (tabs->IsShell())
            {
                tabs->OpenFromHomeCommand(std::string(), title, reply);
                return;
            }
            actionTiming.openAskedAt = std::chrono::steady_clock::now();
            actionTiming.isOpenTimed = true;
            if (ui.activeSceneType == EditorScene::Project)
            {
                GoHome();
            }
            Contexts::Get<ProjectService>()->CreateProject(title);
            EnterOpenedProject();
            WaitForBuild(reply, "new");
        },
        projectScreens);

    CommandSpec goHome;
    goHome.name = "go_home";
    goHome.description = "Leave the open project for Home, as the Home button does: a run is stopped, the game "
                         "saved and unloaded, and a build of it given up. In a tab of a window this tab's process then "
                         "ends, and a tab on Home, the shell's, takes its place (editor-tabs-shell.md D10): the "
                         "answer's followAgentPort is the shell's port, where Home is driven from.";
    goHome.category = "project";
    add(goHome, [this](const nlohmann::json&, CommandReply reply)
    {
        long long startedAt = FrameTiming::SteadyNanoseconds();
        GoHome();
        actionTiming.goHome = FrameTiming::MillisecondsSince(startedAt);
        LogService::Log("[Timing] go_home took " + FormatMilliseconds(actionTiming.goHome) + " ms.");
        int shellAgentPort = 0;
        if (Contexts::Get<TabService>()->LeaveForHome(shellAgentPort))
        {
            reply.Succeed("Home: this tab ends, and a tab on Home takes its place, drawn by the window's shell "
                          "(agent port " + std::to_string(shellAgentPort) + ").",
                          {{"milliseconds", actionTiming.goHome},
                           {"shellAgentPort", shellAgentPort},
                           {"followAgentPort", shellAgentPort}});
            return;
        }
        reply.Succeed("Home.", {{"milliseconds", actionTiming.goHome}});
    });

    // --- Home ---

    CommandSpec showOpenProjectDialog;
    showOpenProjectDialog.name = "show_open_project_dialog";
    showOpenProjectDialog.description =
        "Show the system's folder picker, as Home's Open Project button does, and answer at once: the user chooses "
        "a project's folder there (the one holding its project.json), and it opens as a row on Home opens its "
        "project and is listed from then on; one that is not a project is refused on the button. It does not stop "
        "the editor drawing or answering. With a directory in hand, open_project opens it without the picker. "
        "get_state's editor.openProjectDialog says whether it is up. Home only.";
    showOpenProjectDialog.category = "project";
    add(
        showOpenProjectDialog,
        [this](const nlohmann::json&, CommandReply reply)
        {
            std::string reason;
            if (!ui.GetHomeScene().ChooseProjectToOpen(reason))
            {
                reply.Fail("The folder picker did not open: " + reason + ".");
                return;
            }
            reply.Succeed("The folder picker is open.");
        },
        [this]()
        {
            if (ui.activeSceneType != EditorScene::Home)
            {
                return std::string("Open Project is on Home; go_home first.");
            }
            if (Contexts::Get<TabService>()->IsChoosingFolder())
            {
                return std::string("The folder picker is already open.");
            }
            return std::string();
        });

    CommandSpec showHomeSettings;
    showHomeSettings.name = "show_home_settings";
    showHomeSettings.description = "Open Home's settings popup, as the Settings button does (the tab strip's last "
                                   "button in a shell's window, Home's top-right corner in an editor with a window "
                                   "of its own): the Appearance toggle, then every colour the editor draws with, by its "
                                   "Theme name and hex under its group, its stroke widths, corner radii, button "
                                   "heights and spacings, each changed by typing it, and the spacings made of those. "
                                   "The list_theme_* and set_theme_* commands read and change the same. Home only.";
    showHomeSettings.category = "editor";
    add(
        showHomeSettings,
        [this](const nlohmann::json&, CommandReply reply)
        {
            ui.GetHomeScene().OpenSettings();
            reply.Succeed("Home's settings popup is open.", {{"colors", Theme::AllColors().size()}});
        },
        [this]()
        {
            if (ui.activeSceneType != EditorScene::Home)
            {
                return std::string("Home's settings are on Home; go_home first.");
            }
            return std::string();
        });

    CommandSpec openCredit;
    openCredit.name = "open_credit";
    openCredit.description = "Open one of the Credits at the foot of Home's settings popup, as its buttons do: "
                             "\"notices\" opens THIRD_PARTY_NOTICES.txt, the licenses of every library and "
                             "font Ghost Engine ships, in the system's text viewer (the editor's icons are its "
                             "own). Answers what it opened, or why the system would not.";
    openCredit.category = "editor";
    nlohmann::json creditProperty = Property("string", "Which credit to open.");
    creditProperty["enum"] = {"notices"};
    openCredit.inputSchema = Schema({{"credit", creditProperty}}, {"credit"});
    add(
        openCredit,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            std::string creditName = args["credit"].get<std::string>();
            EditorUIHomeScene::Credit credit = EditorUIHomeScene::Credit::Notices;
            std::string reason;
            if (!ui.GetHomeScene().OpenCredit(credit, reason))
            {
                reply.Fail("The system would not open it: " + reason + ".", {{"credit", creditName}});
                return;
            }
            reply.Succeed("Opened the " + creditName + " credit.", {{"credit", creditName}});
        },
        []()
        {
            return std::string();
        });

    CommandSpec checkForUpdates;
    checkForUpdates.name = "check_for_updates";
    checkForUpdates.description = "Look for a newer Ghost Engine now, as Check for Updates under Updates in Home's "
                                  "settings does: Sparkle reads the feed and, in its own window, says this build is "
                                  "the latest or offers the newer one to download and install. Only an exported "
                                  "build has a feed; anywhere else it says why it cannot.";
    checkForUpdates.category = "editor";
    add(
        checkForUpdates,
        [](const nlohmann::json&, CommandReply reply)
        {
            UpdateService& updates = *Contexts::Get<UpdateService>();
            std::string reason;
            if (!updates.CheckNow(reason))
            {
                reply.Fail(reason);
                return;
            }
            reply.Succeed("Checking " + updates.FeedUrl() + "; Sparkle answers in its own window.",
                          {{"feed", updates.FeedUrl()}});
        },
        []()
        {
            return Contexts::Get<UpdateService>()->Unavailability();
        });

    CommandSpec deleteProject;
    deleteProject.name = "delete_project";
    deleteProject.description = "Ask to delete a listed project, as a row's delete button on Home does: a card "
                                "over Home asks whether it goes to the Trash, and only its Delete button moves it "
                                "there. The command never deletes by itself. Home only.";
    deleteProject.category = "project";
    deleteProject.inputSchema =
        Schema({{"path", Property("string", "The project's directory, as list_projects gives it.")}}, {"path"});
    add(
        deleteProject,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            std::string path = args["path"].get<std::string>();
            if (!ui.GetHomeScene().AskToDeleteProject(path))
            {
                reply.Fail("No listed project is at " + path + ".");
                return;
            }
            reply.Succeed("Home asks whether to move it to the Trash.");
        },
        [this]()
        {
            if (ui.activeSceneType != EditorScene::Home)
            {
                return std::string("Projects are deleted from Home; go_home first.");
            }
            if (ui.GetHomeScene().IsSettingsOpen())
            {
                return std::string("Home's settings popup is open.");
            }
            return std::string();
        });

    // The editor's colours, as Home's settings popup lists and changes them.
    // Available everywhere: a colour is the editor's, not a project's.
    auto anywhere = []()
    {
        return std::string();
    };
    auto themeColorsJson = []()
    {
        nlohmann::json colors = nlohmann::json::array();
        for (const Theme::NamedColor& namedColor : Theme::AllColors())
        {
            nlohmann::json entry = {{"group", namedColor.group},
                                    {"name", namedColor.name},
                                    {"color", Theme::ToHex(*namedColor.color)},
                                    {"default", Theme::ToHex(Theme::DefaultColor(namedColor))},
                                    {"changed", Theme::IsChanged(namedColor)}};
            colors.push_back(entry);
        }
        return colors;
    };
    auto saveThemeColors = []()
    {
        return Theme::SaveTheme(Constants::ThemeFile());
    };

    CommandSpec listThemeColors;
    listThemeColors.name = "list_theme_colors";
    listThemeColors.description = "List every colour the editor draws with, as Home's settings popup does: its "
                                  "group, its Theme name, its colour and its default (in the current appearance's "
                                  "palette) as hex, and whether it was changed; the appearance setting, \"dark\", "
                                  "\"light\" or \"system\", and the palette it draws in now. Changes nothing.";
    listThemeColors.category = "state";
    listThemeColors.readsOnly = true;
    add(
        listThemeColors,
        [themeColorsJson](const nlohmann::json&, CommandReply reply)
        {
            nlohmann::json colors = themeColorsJson();
            reply.Succeed(std::to_string(colors.size()) + " colours.",
                          {{"colors", colors},
                           {"appearance", Theme::AppearanceSettingName(Theme::CurrentAppearanceSetting())},
                           {"palette", Theme::AppearanceName(Theme::CurrentAppearance())}});
        },
        anywhere);

    std::vector<std::string> colorNames;
    for (const Theme::NamedColor& namedColor : Theme::AllColors())
    {
        colorNames.push_back(namedColor.name);
    }
    nlohmann::json colorNameProperty = Property("string", "The colour's Theme name, as list_theme_colors gives it.");
    colorNameProperty["enum"] = colorNames;

    CommandSpec setThemeColor;
    setThemeColor.name = "set_theme_color";
    setThemeColor.description = "Change one of the editor's colours, as typing its hex in Home's settings popup "
                                "does: drawn so from the next frame, everywhere, and kept in theme.json for the "
                                "next launch. \"default\" puts it back, as the row's Default does. Answers the "
                                "colour as it now is.";
    setThemeColor.category = "editor";
    setThemeColor.inputSchema =
        Schema({{"name", colorNameProperty},
                {"color", Property("string", "\"#RRGGBB\", \"#RRGGBBAA\", or \"default\".")}},
               {"name", "color"});
    add(
        setThemeColor,
        [saveThemeColors](const nlohmann::json& args, CommandReply reply)
        {
            std::string name = args["name"].get<std::string>();
            std::string text = args["color"].get<std::string>();
            Vector4 color;
            if (text == "default")
            {
                Theme::ResetColor(name);
            }
            else if (Theme::TryParseHex(text, color))
            {
                Theme::SetColor(name, color);
            }
            else
            {
                reply.Fail("\"" + text + "\" is not a colour: \"#RRGGBB\", \"#RRGGBBAA\" or \"default\".");
                return;
            }
            if (!saveThemeColors())
            {
                reply.Fail("Changed, but could not write " + Constants::ThemeFile() + ".");
                return;
            }
            for (const Theme::NamedColor& namedColor : Theme::AllColors())
            {
                if (name == namedColor.name)
                {
                    reply.Succeed(name + " is " + Theme::ToHex(*namedColor.color) + ".",
                                  {{"name", name},
                                   {"color", Theme::ToHex(*namedColor.color)},
                                   {"changed", Theme::IsChanged(namedColor)}});
                    return;
                }
            }
        },
        anywhere);

    CommandSpec showColorPicker;
    showColorPicker.name = "show_color_picker";
    showColorPicker.description = "Open the colour picker card for one of the editor's colours, as a click on its "
                                  "swatch in Home's settings popup does: the popup opened if it is not, the row "
                                  "scrolled into view, and beside its swatch a saturation-brightness square, a hue "
                                  "strip and an alpha strip, which change the colour as they are dragged and keep "
                                  "it when the drag ends. set_theme_color sets one by its hex. Home only.";
    showColorPicker.category = "editor";
    showColorPicker.inputSchema = Schema({{"name", colorNameProperty}}, {"name"});
    add(
        showColorPicker,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            std::string name = args["name"].get<std::string>();
            ui.GetHomeScene().OpenColorPicker(name);
            for (const Theme::NamedColor& namedColor : Theme::AllColors())
            {
                if (name == namedColor.name)
                {
                    reply.Succeed("The picker is open on " + name + ", which is " + Theme::ToHex(*namedColor.color) +
                                      ".",
                                  {{"name", name}, {"color", Theme::ToHex(*namedColor.color)}});
                    return;
                }
            }
        },
        [this]()
        {
            if (ui.activeSceneType != EditorScene::Home)
            {
                return std::string("The colour picker is in Home's settings; go_home first.");
            }
            return std::string();
        });

    CommandSpec setAppearance;
    setAppearance.name = "set_appearance";
    setAppearance.description = "Draw the editor in its dark or its light palette, or in whichever the system is "
                                "in (\"system\", which turns with it while the editor is open), as the Appearance "
                                "toggle at the top of Home's settings popup does: every colour still its palette's "
                                "moves to the other's from the next frame, and one changed by hand stays as it was "
                                "set. Kept in theme.json for the next launch. Answers the setting, the palette it "
                                "draws in now, and how many colours kept a value of their own.";
    setAppearance.category = "editor";
    nlohmann::json appearanceProperty = Property("string", "\"dark\", \"light\" or \"system\".");
    appearanceProperty["enum"] = {"dark", "light", "system"};
    setAppearance.inputSchema = Schema({{"appearance", appearanceProperty}}, {"appearance"});
    add(
        setAppearance,
        [saveThemeColors](const nlohmann::json& args, CommandReply reply)
        {
            Theme::AppearanceSetting setting = Theme::AppearanceSetting::Dark;
            Theme::TryParseAppearanceSetting(args["appearance"].get<std::string>(), setting);
            Theme::SetAppearanceSetting(setting);
            int changedCount = 0;
            for (const Theme::NamedColor& namedColor : Theme::AllColors())
            {
                if (Theme::IsChanged(namedColor))
                {
                    ++changedCount;
                }
            }
            if (!saveThemeColors())
            {
                reply.Fail("Changed, but could not write " + Constants::ThemeFile() + ".");
                return;
            }
            std::string name = Theme::AppearanceSettingName(setting);
            std::string palette = Theme::AppearanceName(Theme::CurrentAppearance());
            std::string message = setting == Theme::AppearanceSetting::System
                                      ? "The editor follows the system, which is " + palette + "."
                                      : "The editor is " + palette + ".";
            reply.Succeed(message, {{"appearance", name},
                                    {"palette", palette},
                                    {"background", Theme::ToHex(Theme::Background)},
                                    {"text", Theme::ToHex(Theme::TextLightGray)},
                                    {"changedColors", changedCount}});
        },
        anywhere);

    CommandSpec resetThemeColors;
    resetThemeColors.name = "reset_theme_colors";
    resetThemeColors.description = "Put every one of the editor's colours back where it starts; the stroke widths, "
                                   "corner radii, button heights and spacings are left as they are (reset_theme puts "
                                   "all of them back, as Reset all in Home's settings popup does).";
    resetThemeColors.category = "editor";
    add(
        resetThemeColors,
        [saveThemeColors](const nlohmann::json&, CommandReply reply)
        {
            Theme::ResetAllColors();
            if (!saveThemeColors())
            {
                reply.Fail("Reset, but could not remove " + Constants::ThemeFile() + ".");
                return;
            }
            reply.Succeed("Every colour is back where it starts.");
        },
        anywhere);

    // The editor's stroke widths, as Home's settings popup lists and changes
    // them under the colours.
    auto themeStrokesJson = []()
    {
        nlohmann::json strokes = nlohmann::json::array();
        for (const Theme::NamedStroke& namedStroke : Theme::AllStrokes())
        {
            strokes.push_back({{"name", namedStroke.name},
                               {"width", *namedStroke.width},
                               {"default", namedStroke.defaultWidth},
                               {"changed", Theme::IsChanged(namedStroke)}});
        }
        return strokes;
    };

    CommandSpec listThemeStrokes;
    listThemeStrokes.name = "list_theme_strokes";
    listThemeStrokes.description = "List the editor's stroke widths, as Home's settings popup does under the "
                                   "colours: each one's Theme name, its width and its default in points, and "
                                   "whether it was changed. Changes nothing.";
    listThemeStrokes.category = "state";
    listThemeStrokes.readsOnly = true;
    add(
        listThemeStrokes,
        [themeStrokesJson](const nlohmann::json&, CommandReply reply)
        {
            nlohmann::json strokes = themeStrokesJson();
            reply.Succeed(std::to_string(strokes.size()) + " stroke widths.", {{"strokes", strokes}});
        },
        anywhere);

    std::vector<std::string> strokeNames;
    for (const Theme::NamedStroke& namedStroke : Theme::AllStrokes())
    {
        strokeNames.push_back(namedStroke.name);
    }
    nlohmann::json strokeNameProperty = Property("string", "The width's Theme name, as list_theme_strokes gives it.");
    strokeNameProperty["enum"] = strokeNames;

    CommandSpec setThemeStroke;
    setThemeStroke.name = "set_theme_stroke";
    setThemeStroke.description = "Change one of the editor's stroke widths, as typing it in Home's settings popup "
                                 "does: every edge and separator drawn in it is drawn so from the next frame, and "
                                 "it is kept in theme.json for the next launch. \"default\" puts it back, as the "
                                 "row's Default does. Answers the width as it now is.";
    setThemeStroke.category = "editor";
    setThemeStroke.inputSchema =
        Schema({{"name", strokeNameProperty},
                {"width", Property("string", "Points from 0 to 8, such as \"1.5\", or \"default\".")}},
               {"name", "width"});
    add(
        setThemeStroke,
        [saveThemeColors](const nlohmann::json& args, CommandReply reply)
        {
            std::string name = args["name"].get<std::string>();
            std::string text = args["width"].get<std::string>();
            float width = 0.0f;
            if (text == "default")
            {
                Theme::ResetStroke(name);
            }
            else if (!Theme::TryParsePoints(text, width) || !Theme::SetStroke(name, width))
            {
                reply.Fail("\"" + text + "\" is not a width: points from 0 to 8, or \"default\".");
                return;
            }
            if (!saveThemeColors())
            {
                reply.Fail("Changed, but could not write " + Constants::ThemeFile() + ".");
                return;
            }
            for (const Theme::NamedStroke& namedStroke : Theme::AllStrokes())
            {
                if (name == namedStroke.name)
                {
                    char widthText[16];
                    std::snprintf(widthText, sizeof(widthText), "%g", *namedStroke.width);
                    reply.Succeed(name + " is " + widthText + " pt.",
                                  {{"name", name},
                                   {"width", *namedStroke.width},
                                   {"changed", Theme::IsChanged(namedStroke)}});
                    return;
                }
            }
        },
        anywhere);

    // The editor's corner radii, as Home's settings popup lists and changes
    // them under the strokes.
    auto themeRadiiJson = []()
    {
        nlohmann::json radii = nlohmann::json::array();
        for (const Theme::NamedRadius& namedRadius : Theme::AllRadii())
        {
            radii.push_back({{"name", namedRadius.name},
                             {"radius", *namedRadius.radius},
                             {"default", namedRadius.defaultRadius},
                             {"changed", Theme::IsChanged(namedRadius)}});
        }
        return radii;
    };

    CommandSpec listThemeRadii;
    listThemeRadii.name = "list_theme_radii";
    listThemeRadii.description = "List the editor's corner radii, as Home's settings popup does under the stroke "
                                 "widths: each one's Theme name, its radius and its default in points, and whether "
                                 "it was changed, and the smoothing every corner is drawn with (0 to 1), its default "
                                 "and whether it was changed. Changes nothing.";
    listThemeRadii.category = "state";
    listThemeRadii.readsOnly = true;
    add(
        listThemeRadii,
        [themeRadiiJson](const nlohmann::json&, CommandReply reply)
        {
            nlohmann::json radii = themeRadiiJson();
            nlohmann::json smoothing = {{"smoothing", Theme::CornerSmoothing},
                                        {"default", Theme::DefaultCornerSmoothing},
                                        {"changed", Theme::IsCornerSmoothingChanged()}};
            reply.Succeed(std::to_string(radii.size()) + " corner radii.", {{"radii", radii}, {"cornerSmoothing", smoothing}});
        },
        anywhere);

    std::vector<std::string> radiusNames;
    for (const Theme::NamedRadius& namedRadius : Theme::AllRadii())
    {
        radiusNames.push_back(namedRadius.name);
    }
    nlohmann::json radiusNameProperty = Property("string", "The radius's Theme name, as list_theme_radii gives it.");
    radiusNameProperty["enum"] = radiusNames;

    CommandSpec setThemeRadius;
    setThemeRadius.name = "set_theme_radius";
    setThemeRadius.description = "Change one of the editor's corner radii, as typing it in Home's settings popup "
                                 "does: every button rounded by it is drawn so from the next frame, and it is kept "
                                 "in theme.json for the next launch. \"default\" puts it back, as the row's Default "
                                 "does. Answers the radius as it now is.";
    setThemeRadius.category = "editor";
    setThemeRadius.inputSchema =
        Schema({{"name", radiusNameProperty},
                {"radius", Property("string", "Points from 0 to 32, such as \"12\", or \"default\".")}},
               {"name", "radius"});
    add(
        setThemeRadius,
        [saveThemeColors](const nlohmann::json& args, CommandReply reply)
        {
            std::string name = args["name"].get<std::string>();
            std::string text = args["radius"].get<std::string>();
            float radius = 0.0f;
            if (text == "default")
            {
                Theme::ResetRadius(name);
            }
            else if (!Theme::TryParsePoints(text, radius) || !Theme::SetRadius(name, radius))
            {
                reply.Fail("\"" + text + "\" is not a radius: points from 0 to 32, or \"default\".");
                return;
            }
            if (!saveThemeColors())
            {
                reply.Fail("Changed, but could not write " + Constants::ThemeFile() + ".");
                return;
            }
            for (const Theme::NamedRadius& namedRadius : Theme::AllRadii())
            {
                if (name == namedRadius.name)
                {
                    char radiusText[16];
                    std::snprintf(radiusText, sizeof(radiusText), "%g", *namedRadius.radius);
                    reply.Succeed(name + " is " + radiusText + " pt.",
                                  {{"name", name},
                                   {"radius", *namedRadius.radius},
                                   {"changed", Theme::IsChanged(namedRadius)}});
                    return;
                }
            }
        },
        anywhere);

    CommandSpec setThemeCornerSmoothing;
    setThemeCornerSmoothing.name = "set_theme_corner_smoothing";
    setThemeCornerSmoothing.description = "Change how smooth every corner the editor draws is, as typing it in the "
                                          "CornerSmoothing row under the radii in Home's settings popup does: 0 is a "
                                          "plain round corner, and the higher it is, the longer and softer each "
                                          "corner's run into its edges; a pill is the same at any. Drawn so from the "
                                          "next frame, and kept in theme.json for the next launch. \"default\" puts "
                                          "it back, as the row's Default does. Answers the smoothing as it now is.";
    setThemeCornerSmoothing.category = "editor";
    setThemeCornerSmoothing.inputSchema =
        Schema({{"smoothing", Property("string", "A number from 0 to 1, such as \"0.6\", or \"default\".")}},
               {"smoothing"});
    add(
        setThemeCornerSmoothing,
        [saveThemeColors](const nlohmann::json& args, CommandReply reply)
        {
            std::string text = args["smoothing"].get<std::string>();
            float smoothing = 0.0f;
            if (text == "default")
            {
                Theme::ResetCornerSmoothing();
            }
            else if (!Theme::TryParsePoints(text, smoothing) || !Theme::SetCornerSmoothing(smoothing))
            {
                reply.Fail("\"" + text + "\" is not a smoothing: a number from 0 to 1, or \"default\".");
                return;
            }
            if (!saveThemeColors())
            {
                reply.Fail("Changed, but could not write " + Constants::ThemeFile() + ".");
                return;
            }
            char smoothingText[16];
            std::snprintf(smoothingText, sizeof(smoothingText), "%g", Theme::CornerSmoothing);
            reply.Succeed(std::string("CornerSmoothing is ") + smoothingText + ".",
                          {{"smoothing", Theme::CornerSmoothing}, {"changed", Theme::IsCornerSmoothingChanged()}});
        },
        anywhere);

    // The editor's button heights, as Home's settings popup lists and changes
    // them under the radii.
    auto themeHeightsJson = []()
    {
        nlohmann::json heights = nlohmann::json::array();
        for (const Theme::NamedHeight& namedHeight : Theme::AllHeights())
        {
            heights.push_back({{"name", namedHeight.name},
                               {"height", *namedHeight.height},
                               {"default", namedHeight.defaultHeight},
                               {"changed", Theme::IsChanged(namedHeight)}});
        }
        return heights;
    };

    CommandSpec listThemeHeights;
    listThemeHeights.name = "list_theme_heights";
    listThemeHeights.description = "List the editor's button heights, as Home's settings popup does under the "
                                   "corner radii: each one's Theme name, its height and its default in points, and "
                                   "whether it was changed. Changes nothing.";
    listThemeHeights.category = "state";
    listThemeHeights.readsOnly = true;
    add(
        listThemeHeights,
        [themeHeightsJson](const nlohmann::json&, CommandReply reply)
        {
            nlohmann::json heights = themeHeightsJson();
            reply.Succeed(std::to_string(heights.size()) + " button heights.", {{"heights", heights}});
        },
        anywhere);

    std::vector<std::string> heightNames;
    for (const Theme::NamedHeight& namedHeight : Theme::AllHeights())
    {
        heightNames.push_back(namedHeight.name);
    }
    nlohmann::json heightNameProperty = Property("string", "The height's Theme name, as list_theme_heights gives it.");
    heightNameProperty["enum"] = heightNames;

    CommandSpec setThemeHeight;
    setThemeHeight.name = "set_theme_height";
    setThemeHeight.description = "Change one of the editor's button heights, as typing it in Home's settings popup "
                                 "does: every button of that height is drawn so from the next frame, and it is kept "
                                 "in theme.json for the next launch. \"default\" puts it back, as the row's Default "
                                 "does. Answers the height as it now is.";
    setThemeHeight.category = "editor";
    setThemeHeight.inputSchema =
        Schema({{"name", heightNameProperty},
                {"height", Property("string", "Points from 8 to 96, such as \"32\", or \"default\".")}},
               {"name", "height"});
    add(
        setThemeHeight,
        [saveThemeColors](const nlohmann::json& args, CommandReply reply)
        {
            std::string name = args["name"].get<std::string>();
            std::string text = args["height"].get<std::string>();
            float height = 0.0f;
            if (text == "default")
            {
                Theme::ResetHeight(name);
            }
            else if (!Theme::TryParsePoints(text, height) || !Theme::SetHeight(name, height))
            {
                reply.Fail("\"" + text + "\" is not a height: points from 8 to 96, or \"default\".");
                return;
            }
            if (!saveThemeColors())
            {
                reply.Fail("Changed, but could not write " + Constants::ThemeFile() + ".");
                return;
            }
            for (const Theme::NamedHeight& namedHeight : Theme::AllHeights())
            {
                if (name == namedHeight.name)
                {
                    char heightText[16];
                    std::snprintf(heightText, sizeof(heightText), "%g", *namedHeight.height);
                    reply.Succeed(name + " is " + heightText + " pt.",
                                  {{"name", name},
                                   {"height", *namedHeight.height},
                                   {"changed", Theme::IsChanged(namedHeight)}});
                    return;
                }
            }
        },
        anywhere);

    // The editor's spacings, as Home's settings popup lists and changes them
    // under the heights.
    auto themeSpacingsJson = []()
    {
        nlohmann::json spacings = nlohmann::json::array();
        for (const Theme::NamedSpacing& namedSpacing : Theme::AllSpacings())
        {
            spacings.push_back({{"name", namedSpacing.name},
                                {"spacing", *namedSpacing.spacing},
                                {"default", namedSpacing.defaultSpacing},
                                {"changed", Theme::IsChanged(namedSpacing)}});
        }
        return spacings;
    };
    // The spacings made of others, as the popup shows them under the spacings:
    // one that takes a count of gaps answers its length as perCount x n + start,
    // which is how the popup computes it, at 0 and 1.
    auto derivedSpacingsJson = []()
    {
        nlohmann::json derivedSpacings = nlohmann::json::array();
        for (const Theme::NamedDerivedSpacing& derivedSpacing : Theme::AllDerivedSpacings())
        {
            nlohmann::json entry = {{"name", derivedSpacing.name}, {"formula", derivedSpacing.formula}};
            if (derivedSpacing.takesCount)
            {
                float start = derivedSpacing.spacing(0.0f);
                entry["start"] = start;
                entry["perCount"] = derivedSpacing.spacing(1.0f) - start;
            }
            else
            {
                entry["spacing"] = derivedSpacing.spacing(0.0f);
            }
            derivedSpacings.push_back(entry);
        }
        return derivedSpacings;
    };

    CommandSpec listThemeSpacings;
    listThemeSpacings.name = "list_theme_spacings";
    listThemeSpacings.description = "List the editor's spacings, as Home's settings popup does under the button "
                                    "heights: how far apart the cards stand (PanelGap), how much further than "
                                    "that they stand in from the window (WindowInset) and how far text sits from "
                                    "its box's left (TextInset), each one's Theme name, its length and its default "
                                    "in points, and whether it was changed; and under \"derived\" the spacings made "
                                    "of those, WindowPadding() and CardPadding(n), each with its formula and its "
                                    "length now (CardPadding's as perCount x n + start). Changes nothing.";
    listThemeSpacings.category = "state";
    listThemeSpacings.readsOnly = true;
    add(
        listThemeSpacings,
        [themeSpacingsJson, derivedSpacingsJson](const nlohmann::json&, CommandReply reply)
        {
            nlohmann::json spacings = themeSpacingsJson();
            reply.Succeed(std::to_string(spacings.size()) + " spacings.",
                          {{"spacings", spacings}, {"derived", derivedSpacingsJson()}});
        },
        anywhere);

    std::vector<std::string> spacingNames;
    for (const Theme::NamedSpacing& namedSpacing : Theme::AllSpacings())
    {
        spacingNames.push_back(namedSpacing.name);
    }
    nlohmann::json spacingNameProperty = Property("string", "The spacing's Theme name, as list_theme_spacings gives it.");
    spacingNameProperty["enum"] = spacingNames;

    CommandSpec setThemeSpacing;
    setThemeSpacing.name = "set_theme_spacing";
    setThemeSpacing.description = "Change one of the editor's spacings, as typing it in Home's settings popup does: "
                                  "every card it spaces is drawn so from the next frame, and it is kept in "
                                  "theme.json for the next launch. \"default\" puts it back, as the row's Default "
                                  "does. Answers the spacing as it now is.";
    setThemeSpacing.category = "editor";
    setThemeSpacing.inputSchema =
        Schema({{"name", spacingNameProperty},
                {"spacing", Property("string", "Points from 0 to 16, such as \"3.5\", or \"default\".")}},
               {"name", "spacing"});
    add(
        setThemeSpacing,
        [saveThemeColors](const nlohmann::json& args, CommandReply reply)
        {
            std::string name = args["name"].get<std::string>();
            std::string text = args["spacing"].get<std::string>();
            float spacing = 0.0f;
            if (text == "default")
            {
                Theme::ResetSpacing(name);
            }
            else if (!Theme::TryParsePoints(text, spacing) || !Theme::SetSpacing(name, spacing))
            {
                reply.Fail("\"" + text + "\" is not a spacing: points from 0 to 16, or \"default\".");
                return;
            }
            if (!saveThemeColors())
            {
                reply.Fail("Changed, but could not write " + Constants::ThemeFile() + ".");
                return;
            }
            for (const Theme::NamedSpacing& namedSpacing : Theme::AllSpacings())
            {
                if (name == namedSpacing.name)
                {
                    char spacingText[16];
                    std::snprintf(spacingText, sizeof(spacingText), "%g", *namedSpacing.spacing);
                    reply.Succeed(name + " is " + spacingText + " pt.",
                                  {{"name", name},
                                   {"spacing", *namedSpacing.spacing},
                                   {"changed", Theme::IsChanged(namedSpacing)}});
                    return;
                }
            }
        },
        anywhere);

    CommandSpec resetTheme;
    resetTheme.name = "reset_theme";
    resetTheme.description = "Put every one of the editor's colours, stroke widths, corner radii and their "
                             "smoothing, button heights and spacings back where it starts, as Reset all in Home's "
                             "settings popup does; theme.json goes with them.";
    resetTheme.category = "editor";
    add(
        resetTheme,
        [saveThemeColors](const nlohmann::json&, CommandReply reply)
        {
            Theme::ResetAllColors();
            Theme::ResetAllStrokes();
            Theme::ResetAllRadii();
            Theme::ResetCornerSmoothing();
            Theme::ResetAllHeights();
            Theme::ResetAllSpacings();
            if (!saveThemeColors())
            {
                reply.Fail("Reset, but could not remove " + Constants::ThemeFile() + ".");
                return;
            }
            reply.Succeed("Every colour, stroke width, corner radius, the corners' smoothing, button height and "
                          "spacing is back where it starts.");
        },
        anywhere);

    // --- The palette ---

    CommandSpec showPalette;
    showPalette.name = "show_command_palette";
    showPalette.description = "Open the command palette, as Cmd+K (Ctrl+K on Windows) or a click on the status "
                              "dot in the window's bottom-left corner does: every command a person can run, from a list filtered by typing. On Home and "
                              "in a project alike.";
    showPalette.category = "editor";
    add(
        showPalette,
        [this](const nlohmann::json&, CommandReply reply)
        {
            ui.commandPalette.Open();
            reply.Succeed("The command palette is open.");
        },
        projectScreens);

    // --- What the editor knows ---

    registry->AddStateSection("editor", [this, exportPlatforms, exportKindsOffered]()
    {
        nlohmann::json editor;
        static const std::map<EditorScene, const char*> screenNames = {{EditorScene::Home, "home"},
                                                                        {EditorScene::Project, "project"},
                                                                        {EditorScene::Export, "export"},
                                                                        {EditorScene::Shell, "shell"}};
        editor["screen"] = screenNames.at(ui.activeSceneType);
        // The build number Home's settings show (Constants::BuildVersion),
        // null when the bundle carries none.
        std::string buildVersion = Constants::BuildVersion();
        editor["version"] = buildVersion.empty() ? nlohmann::json(nullptr) : nlohmann::json(buildVersion);
        bool isHomeSettingsOpen = ui.activeSceneType == EditorScene::Home && ui.GetHomeScene().IsSettingsOpen();
        editor["popup"] = isAdjustPopupOpen ? "adjust"
                        : isExportPopupOpen ? "export"
                        : projectSettings.isOpen ? "project-settings"
                        : isHomeSettingsOpen ? "settings"
                        : (ui.commandPalette.IsOpen() ? "palette" : "none");
        // The system's folder picker Open Project shows, a window of its own.
        editor["openProjectDialog"] = Contexts::Get<TabService>()->IsChoosingFolder();
        // Home's project rows as drawn, each with its map's sum when a tab of
        // this window has it open (project-flow.md M3 b).
        if (ui.activeSceneType == EditorScene::Home)
        {
            editor["home"] = {{"rows", ui.GetHomeScene().DrawnRows()}};
        }
        // What the Export popup offers while it is up.
        if (isExportPopupOpen)
        {
            editor["exportPlatforms"] = exportPlatforms();
            editor["exportPlatform"] = exportPlatform;
            editor["exportKinds"] = exportKindsOffered();
        }

        // What the Project Settings popup holds while it is up.
        if (projectSettings.isOpen)
        {
            editor["projectSettings"] = ProjectSettingsState();
        }

        // The active project is written under projectMutex.
        ProjectService* projectService = Contexts::Get<ProjectService>();
        {
            std::lock_guard<std::mutex> lock(projectService->projectMutex);
            if (projectService->activeProjectDirectory.empty())
            {
                editor["project"] = nullptr;
            }
            else
            {
                editor["project"] = {{"title", projectService->activeProjectTitle},
                                     {"directory", projectService->activeProjectDirectory}};
            }
        }

        editor["history"] = {{"undo", undoStack.size()}, {"redo", redoStack.size()}};

        // What the Hierarchy holds and what drawing it cost the CPU over the
        // last 60 frames it was drawn (scene-objects.md M2).
        double hierarchyTotal = 0.0;
        double hierarchyMost = 0.0;
        for (double milliseconds : hierarchyMilliseconds)
        {
            hierarchyTotal += milliseconds;
            hierarchyMost = std::max(hierarchyMost, milliseconds);
        }
        nlohmann::json hierarchy = {{"objects", hierarchyObjects.size()},
                                    {"rows", hierarchyRows.size()},
                                    {"drawnRows", hierarchyDrawnRows},
                                    {"expanded", expandedObjects.size()}};
        if (!hierarchyMilliseconds.empty())
        {
            hierarchy["cpuMs"] = {{"mean", hierarchyTotal / (double)hierarchyMilliseconds.size()},
                                  {"max", hierarchyMost},
                                  {"samples", hierarchyMilliseconds.size()}};
        }
        editor["hierarchy"] = hierarchy;
        // What the editor's own actions took, the last of each (M0 f).
        auto known = [](double milliseconds)
        {
            return milliseconds >= 0.0 ? nlohmann::json(milliseconds) : nlohmann::json();
        };
        editor["timing"] = {{"openToLoadedMs", known(actionTiming.openToLoaded)},
                            {"openToFirstPictureMs", known(actionTiming.openToFirstPicture)},
                            {"openToAssetsMs", known(actionTiming.openToAssets)},
                            {"playMs", known(actionTiming.play)},
                            {"stopMs", known(actionTiming.stop)},
                            {"goHomeMs", known(actionTiming.goHome)},
                            {"saveMs", known(actionTiming.save)},
                            {"saves", actionTiming.saves}};
        // The viewport's pictures: drawn by the game, and shown again.
        editor["gamePicture"] = {{"drawn", stillPicture.drawn}, {"shownAgain", stillPicture.shownAgain}};

        ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();
        nlohmann::json buildState;
        buildState["busy"] = builder->IsBusy();
        // At its work, not only asking whether its module is kept: what the
        // Build and Game cards' bar waits for (parallel-project-builds.md D6).
        buildState["working"] = builder->IsWorking();
        size_t finished = 0;
        size_t needed = 0;
        if (builder->CompileProgress(finished, needed))
        {
            buildState["compiled"] = finished;
            buildState["needed"] = needed;
        }
        buildState["lastFailure"] = builder->LastFailure();
        buildState["trustPending"] = builder->PendingTrust().has_value();
        buildState["declined"] = builder->WasDeclined();
        editor["build"] = buildState;

        editor["modelling"] = ModellingPanelState();
        return editor;
    });

    // The project's map as it is worked out now (project-flow.md D8).
    registry->AddStateSection("flow", [this]()
    {
        UpdateProjectFlow(true);
        return ProjectFlowState();
    });

    // D9: a command that acts on the game, run while the map is shown, opens
    // the workspace it needs first; every source alike, a key, the palette,
    // an agent.
    registry->SetBeforeRun([this](const CommandSpec& spec, const nlohmann::json& args)
    {
        OpenWorkspaceFor(spec, args);
    });
}

void EditorUIProjectScene::BindKeys()
{
    auto bind = [this](int key, bool needsChordKey, KeyBinding::Shift shift, const std::string& command,
                       const std::string& argumentsJson, const std::string& keyName, bool needsAltKey = false)
    {
        KeyBinding binding;
        binding.key = key;
        binding.needsChordKey = needsChordKey;
        binding.needsAltKey = needsAltKey;
        binding.shift = shift;
        binding.command = command;
        binding.argumentsJson = argumentsJson;
        binding.label = std::string(needsChordKey ? std::string(ChordKeyLabel) + "+" : "") +
                        (needsAltKey ? std::string(AltKeyLabel) + "+" : "") +
                        (shift == KeyBinding::Shift::Held ? "Shift+" : "") + keyName;
        keyBindings.push_back(binding);
    };

    // Unadorned, the way every editor binds them: W moves, E rotates, R
    // scales, F frames. No chord, because there is nothing else a bare letter
    // could mean in a view that hands the game no input.
    bind(WKey, false, KeyBinding::Shift::Any, "set_gizmo_mode", "{\"mode\":\"move\"}", "W");
    bind(EKey, false, KeyBinding::Shift::Any, "set_gizmo_mode", "{\"mode\":\"rotate\"}", "E");
    bind(RKey, false, KeyBinding::Shift::Any, "set_gizmo_mode", "{\"mode\":\"scale\"}", "R");
    bind(FKey, false, KeyBinding::Shift::Any, "focus_selection", "{}", "F");
    // Delete, and Backspace, which is the key a Mac keyboard labels delete.
    bind(DeleteKey, false, KeyBinding::Shift::Any, "delete_object", "{}", "Delete");
    bind(BackspaceKey, false, KeyBinding::Shift::Any, "delete_object", "{}", "Backspace");
    bind(ZKey, true, KeyBinding::Shift::NotHeld, "undo", "{}", "Z");
    bind(ZKey, true, KeyBinding::Shift::Held, "redo", "{}", "Z");
#ifndef __APPLE__
    // Ctrl+Y is redo on Windows as well as Ctrl+Shift+Z.
    bind(YKey, true, KeyBinding::Shift::NotHeld, "redo", "{}", "Y");
#endif
    bind(BKey, true, KeyBinding::Shift::Any, "build", "{}", "B");
    bind(DKey, true, KeyBinding::Shift::NotHeld, "duplicate_object", "{}", "D");
    bind(KKey, true, KeyBinding::Shift::NotHeld, "show_command_palette", "{}", "K");
    // The top bar's speaker button. Shift, because Cmd+M is macOS's Minimize.
    bind(MKey, true, KeyBinding::Shift::Held, "set_audio_muted", "{}", "M");
    // The top bar's Untextured button, for a run that holds the pointer.
    bind(UKey, true, KeyBinding::Shift::Held, "set_untextured", "{}", "U");
    // A recording of the window, started and stopped: the editor has no
    // button for it (screen-recording.md M4). Shift, so bare R stays the
    // scale gizmo's and Cmd+R nobody's.
    bind(RKey, true, KeyBinding::Shift::Held, "toggle_recording", "{}", "R");
    // The modelling panel (modelling-pipeline.md M4), as the top bar's cube
    // opens and shuts it. Shift, as Cmd+O would read as opening a file.
    bind(OKey, true, KeyBinding::Shift::Held, "show_modelling_panel", "{}", "O");
    // The Game view's picture, saved as a PNG. Alt (Option on a Mac): Cmd+S
    // would read as saving the project, which the editor does after every
    // edit on its own.
    bind(SKey, false, KeyBinding::Shift::NotHeld, "save_game_screenshot", "{}", "S", true);
    // The project's map (project-flow.md D8), bare. Not while the game is
    // played, whose key it is then. The nodes' keys, 1 to 6, were taken out
    // on 2026-12-08 at the user's word ("1-6 tuşlarını da kaldır"): a node
    // opens from its card on the map, or by open_node.
    bind(MKey, false, KeyBinding::Shift::NotHeld, "show_flow", "{}", "M");
    keyBindings.back().isFlowKey = true;

    wasKeyBindingDown.assign(keyBindings.size(), false);

    // Each command's keys, as every listing shows them.
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    std::map<std::string, std::string> labels;
    for (const KeyBinding& binding : keyBindings)
    {
        if (registry->Find(binding.command) == nullptr)
        {
            LogService::Log("[Command] The key " + binding.label + " is bound to " + binding.command +
                            ", which nobody registered.");
            assert(false && "a key is bound to a command nobody registered");
            continue;
        }
        std::string& label = labels[binding.command];
        label += (label.empty() ? "" : ", ") + binding.label;
    }
    for (const auto& [command, label] : labels)
    {
        registry->SetShortcut(command, label);
    }

    // The palette shows, beside each entry, the keys bound to exactly its
    // arguments: "W" beside "Set gizmo mode: move".
    ui.commandPalette.SetShortcutLookup([this](const std::string& command, const std::string& argumentsJson)
    {
        nlohmann::json arguments = nlohmann::json::parse(argumentsJson);
        std::string label;
        for (const KeyBinding& binding : keyBindings)
        {
            if (binding.command == command && nlohmann::json::parse(binding.argumentsJson) == arguments)
            {
                label += (label.empty() ? "" : ", ") + binding.label;
            }
        }
        return label;
    });
}

void EditorUIProjectScene::ReadEditorShortcuts(bool mayRun)
{
    // While a field has focus the keys are the field's, not the scene's.
    if (mayRun && BendGUI::IsAnyInputActive())
    {
        std::fill(wasKeyBindingDown.begin(), wasKeyBindingDown.end(), false);
        return;
    }

    // The chord key is Command on macOS and Control elsewhere
    // (Input::Editor::IsCommandKeyDown).
    bool chordHeld = Input::Editor::IsCommandKeyDown();
    bool shiftHeld = Input::Editor::IsKeyDown(LeftShiftKey) || Input::Editor::IsKeyDown(RightShiftKey);
    bool altHeld = Input::Editor::IsKeyDown(LeftAltKey) || Input::Editor::IsKeyDown(RightAltKey);

    // The game being played has the bare keys the map's would take; the
    // map hides what the Scene view's bare keys act on.
    bool isGamePlayed = Input::IsGameInputAllowed();

    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    for (size_t index = 0; index < keyBindings.size(); ++index)
    {
        const KeyBinding& binding = keyBindings[index];
        bool shiftMatches = (binding.shift == KeyBinding::Shift::Any) ||
                            (binding.shift == KeyBinding::Shift::Held && shiftHeld) ||
                            (binding.shift == KeyBinding::Shift::NotHeld && !shiftHeld);
        // Alt is asked for by a binding that needs it and ignored by every
        // other, as it always was: W with Alt down still moves.
        bool altMatches = !binding.needsAltKey || altHeld;
        bool isDown = Input::Editor::IsKeyDown(binding.key) && chordHeld == binding.needsChordKey && shiftMatches &&
                      altMatches;
        if ((binding.isFlowKey && isGamePlayed) ||
            (IsFlowShown() && !binding.isFlowKey && !binding.needsChordKey && !binding.needsAltKey))
        {
            isDown = false;
        }

        // Once per press: held, F would put the camera back every frame under a
        // pan the user is making, and Cmd+Z would undo the whole history.
        if (mayRun && isDown && !wasKeyBindingDown[index])
        {
            registry->Execute(binding.command, nlohmann::json::parse(binding.argumentsJson), "key " + binding.label);
        }
        wasKeyBindingDown[index] = isDown;
    }
}

void EditorUIProjectScene::EnterOpenedProject()
{
    // What EditorUIHomeScene::EnterProject does for a click on a row.
    StopPlayMode();
    OpenProjectGame();
    ui.SetScene(EditorScene::Project);
}

void EditorUIProjectScene::WaitForBuild(CommandReply reply, const std::string& purpose)
{
    PendingCommand pending;
    pending.waits = PendingCommand::Waits::Build;
    pending.reply = reply;
    pending.purpose = purpose;
    pending.collectedBuildsAtStart = collectedBuildCount;
    pending.stoppedBuildsAtStart = stoppedBuildCount;

    // Nothing to wait for — a project whose module the engine carries opens at
    // once — is answered now, the same way.
    if (!AnswerIfBuildIsOver(pending))
    {
        pendingCommands.push_back(pending);
    }
}

bool EditorUIProjectScene::AnswerIfBuildIsOver(PendingCommand& pending)
{
    ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();
    if (builder->IsBusy())
    {
        return false;
    }

    // What every answer carries: which project, and how many objects its
    // game lists once it is in.
    nlohmann::json data;
    {
        ProjectService* projectService = Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService->projectMutex);
        if (!projectService->activeProjectDirectory.empty())
        {
            data["project"] = {{"title", projectService->activeProjectTitle},
                               {"directory", projectService->activeProjectDirectory}};
        }
    }

    std::string title = data.contains("project") ? "\"" + data["project"]["title"].get<std::string>() + "\"" : "it";
    std::string lead;
    if (pending.purpose == "open")
    {
        lead = "Opened " + title + ". ";
    }
    else if (pending.purpose == "new")
    {
        lead = "Made " + title + ". ";
    }

    bool builtSince = (collectedBuildCount > pending.collectedBuildsAtStart);
    IGame* game = Contexts::Get<GameHost>()->ActiveGame();
    bool hasGame = (game != nullptr) && dynamic_cast<UnbuiltGame*>(game) == nullptr;

    if (builtSince && !lastCollectedOpened)
    {
        pending.reply.Fail(lead + "It built, but its module did not open; the log says why.", data);
        return true;
    }
    if (builder->PendingTrust().has_value())
    {
        data["trustPending"] = true;
        pending.reply.Fail(lead + "Not built: its code is waiting on trust. trust_code builds it, decline_code "
                                  "leaves it unbuilt.",
                           data);
        return true;
    }
    if (builder->WasDeclined())
    {
        pending.reply.Fail(lead + "Not built: its code was declined.", data);
        return true;
    }
    if (!builder->LastFailure().empty())
    {
        data["diagnostics"] = builder->LastDiagnostics();
        pending.reply.Fail(lead + "Build failed: " + builder->LastFailure(), data);
        return true;
    }
    if (!builtSince && stoppedBuildCount > pending.stoppedBuildsAtStart)
    {
        pending.reply.Fail(lead + "The build was stopped; the game that was in stays.", data);
        return true;
    }
    if (!builtSince && !hasGame)
    {
        pending.reply.Fail(lead + "The build was given up: the project was left.", data);
        return true;
    }

    if (game != nullptr)
    {
        std::vector<std::string> names;
        game->ListObjects(names);
        data["objects"] = names.size();
    }
    if (builtSince)
    {
        data["seconds"] = lastCollectedSeconds;
        data["cached"] = lastCollectedWasCached;
    }
    // How long an open took to its game in; its first picture and its assets
    // follow in the log and in get_state's editor.timing (UpdateOpenTiming).
    if ((pending.purpose == "open" || pending.purpose == "new") && actionTiming.isOpenTimed)
    {
        actionTiming.isOpenTimed = false;
        std::chrono::duration<double, std::milli> loaded = std::chrono::steady_clock::now() - actionTiming.openAskedAt;
        actionTiming.openToLoaded = loaded.count();
        actionTiming.openToFirstPicture = -1.0;
        actionTiming.openToAssets = -1.0;
        actionTiming.awaitsFirstPicture = true;
        actionTiming.awaitsAssets = true;
        data["milliseconds"] = actionTiming.openToLoaded;
        LogService::Log("[Timing] " + pending.purpose + ": the game was in " +
                        FormatMilliseconds(actionTiming.openToLoaded) + " ms after it was asked.");
    }

    std::string outcome;
    if (!builtSince)
    {
        outcome = "Its game is in.";
    }
    else if (lastCollectedWasCached)
    {
        outcome = "Its module was built already, and its game is in.";
    }
    else
    {
        char seconds[32];
        std::snprintf(seconds, sizeof(seconds), "%.2f", lastCollectedSeconds);
        outcome = std::string("Built in ") + seconds + " s, and its game is in.";
    }
    pending.reply.Succeed(lead + outcome, data);
    return true;
}

bool EditorUIProjectScene::AnswerIfExportRunIsReady(PendingCommand& pending)
{
    ExportRunner* runner = Contexts::Get<ExportRunner>();
    ExportRunner::Status run = runner->ReadStatus();
    if (run.run != pending.exportRun)
    {
        pending.reply.Fail("Another run of the export took its place.");
        return true;
    }

    nlohmann::json lastLines = ExportRunner::LastLogLines(run.dataDirectory, 20);
    std::string logFile = ExportRunner::LogFileOf(run.dataDirectory);
    if (pending.waits == PendingCommand::Waits::ExportRunListening)
    {
        if (run.isListening)
        {
            pending.reply.Succeed("Running " + run.application + (run.isStartedHeld ? " (held)" : "") +
                                      ": its agent server listens on 127.0.0.1:" + std::to_string(run.port) +
                                      ", pid " + std::to_string(run.processId) +
                                      ". attach that pid in the MCP server to drive it; stop_export ends it.",
                                  {{"pid", run.processId},
                                   {"port", run.port},
                                   {"startedHeld", run.isStartedHeld},
                                   {"application", run.application},
                                   {"dataDirectory", run.dataDirectory},
                                   {"logFile", logFile}});
            return true;
        }
        if (run.hasExited)
        {
            std::string why = run.startFailure.empty()
                                  ? "The player exited with " + std::to_string(run.exitCode) +
                                        " before its agent server listened; its log's last lines are in data."
                                  : "The player could not start: " + run.startFailure;
            pending.reply.Fail(why, {{"exitCode", run.exitCode}, {"logFile", logFile}, {"lastLines", lastLines}});
            return true;
        }
        double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - pending.startedAt).count();
        if (waited >= 60.0)
        {
            std::string ignored;
            runner->RequestStop(ignored);
            pending.reply.Fail("The player did not listen within 60 s, so it is being stopped: an export whose "
                               "runtime has no agent server (one made before the project asked for it), or one "
                               "that hangs at boot.",
                               {{"pid", run.processId}, {"logFile", logFile}, {"lastLines", lastLines}});
            return true;
        }
        return false;
    }

    if (!run.hasExited)
    {
        return false;
    }
    pending.reply.Succeed("The player exited with " + std::to_string(run.exitCode) +
                              (run.wasForced ? ", ended after it did not quit within 15 s." : "."),
                          {{"exitCode", run.exitCode},
                           {"forced", run.wasForced},
                           {"savesWritten", ExportRunner::CountSaves(run.dataDirectory)},
                           {"dataDirectory", run.dataDirectory},
                           {"logFile", logFile},
                           {"lastLines", lastLines}});
    return true;
}

void EditorUIProjectScene::UpdateOpenTiming()
{
    if (!actionTiming.awaitsFirstPicture && !actionTiming.awaitsAssets)
    {
        return;
    }
    // A project left before its picture or its assets were in is not timed.
    if (ui.activeSceneType != EditorScene::Project || Contexts::Get<GameHost>()->ActiveGame() == nullptr)
    {
        actionTiming.awaitsFirstPicture = false;
        actionTiming.awaitsAssets = false;
        return;
    }
    std::chrono::duration<double, std::milli> since = std::chrono::steady_clock::now() - actionTiming.openAskedAt;
    // This runs after the frame's scene was drawn (EditorUI::Render): the
    // first time it runs after the game came in, the project's screen has
    // been drawn with it once.
    if (actionTiming.awaitsFirstPicture)
    {
        actionTiming.awaitsFirstPicture = false;
        actionTiming.openToFirstPicture = since.count();
        LogService::Log("[Timing] open: the first picture was drawn " +
                        FormatMilliseconds(actionTiming.openToFirstPicture) + " ms after it was asked.");
    }
    AssetService* assets = Contexts::Get<AssetService>();
    if (actionTiming.awaitsAssets && assets->MeshesLoading() == 0 && assets->TexturesLoading() == 0)
    {
        actionTiming.awaitsAssets = false;
        actionTiming.openToAssets = since.count();
        LogService::Log("[Timing] open: its meshes and textures were in " +
                        FormatMilliseconds(actionTiming.openToAssets) + " ms after it was asked (" +
                        std::to_string(assets->MeshesLoaded()) + " meshes, " +
                        std::to_string(assets->TexturesLoaded()) + " textures).");
    }
}

void EditorUIProjectScene::UpdatePendingCommands()
{
    UpdateOpenTiming();
    // What a thread handed back for this one (place_model's object), run before the waits below.
    std::vector<std::function<void()>> handedBack;
    {
        std::lock_guard<std::mutex> guard(mainThreadWork->lock);
        handedBack.swap(mainThreadWork->waiting);
    }
    for (std::function<void()>& work : handedBack)
    {
        work();
    }

    ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();

    for (size_t index = 0; index < pendingCommands.size();)
    {
        PendingCommand& pending = pendingCommands[index];
        bool isAnswered = false;

        if (pending.waits == PendingCommand::Waits::Export)
        {
            EditorUIExportScene::Outcome outcome = EditorUIExportScene::ReadOutcome();
            if (outcome.run != pending.exportRun || outcome.isOver)
            {
                nlohmann::json data = {{"path", outcome.path},
                                       {"bytes", outcome.bytes},
                                       {"signatureVerified", outcome.isSignatureVerified},
                                       {"kind", outcome.isDevelopment ? "dev" : "prod"},
                                       {"development", outcome.isDevelopment},
                                       {"agentServer", outcome.hasAgentServer},
                                       {"cancelled", outcome.wasCancelled}};
                if (!outcome.archivePath.empty())
                {
                    data["archive"] = outcome.archivePath;
                    data["archiveBytes"] = outcome.archiveBytes;
                }
                if (outcome.run != pending.exportRun)
                {
                    pending.reply.Fail("Another export took its place.");
                }
                else if (pending.purpose == "cancel")
                {
                    // cancel_export did what it asked when the export stopped.
                    if (outcome.wasCancelled)
                    {
                        pending.reply.Succeed(outcome.message, data);
                    }
                    else
                    {
                        pending.reply.Fail("It ended before it could stop: " + outcome.message, data);
                    }
                }
                else if (outcome.succeeded)
                {
                    pending.reply.Succeed(outcome.message, data);
                }
                else
                {
                    pending.reply.Fail(outcome.message, data);
                }
                isAnswered = true;
            }
        }
        else if (pending.waits == PendingCommand::Waits::ExportRunListening ||
                 pending.waits == PendingCommand::Waits::ExportRunExited)
        {
            isAnswered = AnswerIfExportRunIsReady(pending);
        }
        else
        {
            isAnswered = AnswerIfBuildIsOver(pending);
        }

        if (isAnswered)
        {
            pendingCommands.erase(pendingCommands.begin() + index);
        }
        else
        {
            ++index;
        }
    }
}
