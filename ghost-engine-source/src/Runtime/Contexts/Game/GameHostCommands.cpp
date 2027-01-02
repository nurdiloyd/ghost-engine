#include "Contexts/Game/GameHostCommands.h"

#include "Contexts/Contexts.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/FrameCapture.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Game/PhysicsTiming.h"
#include "Contexts/Game/PhysicsWorld.h"
#include "Contexts/Game/RasterDebug.h"
#include "Contexts/Game/RenderTiming.h"
#include "Contexts/Services/FrameTiming.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"
#include "Infrastructure/Input.h"
#include "Infrastructure/TextureLoader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <vector>

namespace
{
    // What a game's command may be called (GameCommand::name): with "game_" in
    // front it is a registry name and a tool name, ^[a-z][a-z0-9_]{0,63}$.
    bool IsGameCommandName(const std::string& name)
    {
        if (name.empty() || name.size() > 59 || name[0] < 'a' || name[0] > 'z')
        {
            return false;
        }
        for (char character : name)
        {
            bool isLetter = character >= 'a' && character <= 'z';
            bool isDigit = character >= '0' && character <= '9';
            if (!isLetter && !isDigit && character != '_')
            {
                return false;
            }
        }
        return true;
    }

    // Why a game's command cannot be registered as it is listed, or "" when it
    // can, with its schema read into `outInputSchema`.
    std::string GameCommandProblem(const GameCommand& gameCommand, nlohmann::json& outInputSchema)
    {
        if (!IsGameCommandName(gameCommand.name))
        {
            return "its name is not ^[a-z][a-z0-9_]{0,58}$";
        }
        if (gameCommand.description.empty())
        {
            return "it has no description";
        }
        if (gameCommand.inputSchemaJson.empty())
        {
            outInputSchema = nlohmann::json();
            return "";
        }

        outInputSchema = nlohmann::json::parse(gameCommand.inputSchemaJson, nullptr, false);
        if (outInputSchema.is_discarded() || !outInputSchema.is_object() || !outInputSchema.contains("type")
            || outInputSchema["type"] != "object")
        {
            return "its input schema is not a JSON Schema object ({\"type\":\"object\", ...})";
        }
        return "";
    }

    // One call into the active game's RunCommand, its answer turned into the
    // reply. Whatever the game throws is its own failure, not the frame's.
    void RunGameCommand(GameHost& gameHost, const std::string& gameCommandName, const nlohmann::json& args,
                        CommandReply reply)
    {
        IGame* activeGame = gameHost.ActiveGame();
        if (activeGame == nullptr)
        {
            reply.Fail("No game is open.");
            return;
        }

        std::string argumentsJson = args.is_object() ? args.dump() : "{}";
        std::string message;
        std::string dataJson;
        bool succeeded = false;
        try
        {
            succeeded = activeGame->RunCommand(gameCommandName, argumentsJson, message, dataJson);
        }
        catch (const std::exception& exception)
        {
            reply.Fail(std::string("The game's command threw: ") + exception.what());
            return;
        }
        catch (...)
        {
            reply.Fail("The game's command threw.");
            return;
        }

        nlohmann::json data = nlohmann::json::object();
        if (!dataJson.empty())
        {
            data = nlohmann::json::parse(dataJson, nullptr, false);
            if (data.is_discarded() || !data.is_object())
            {
                reply.Fail("The game answered data that is not a JSON object.", {{"answer", dataJson}});
                return;
            }
        }

        if (message.empty())
        {
            message = succeeded ? "Done." : "The game did not do it.";
        }
        if (succeeded)
        {
            reply.Succeed(message, data);
        }
        else
        {
            reply.Fail(message, data);
        }
    }

    nlohmann::json VectorJson(const glm::vec3& vector)
    {
        return nlohmann::json::array({vector.x, vector.y, vector.z});
    }

    nlohmann::json RotationJson(const glm::quat& rotation)
    {
        return {{"x", rotation.x}, {"y", rotation.y}, {"z", rotation.z}, {"w", rotation.w}};
    }

    // An argument of three numbers, [x, y, z]: false, with why, for anything
    // else. The schema says it is an array; its length and its items are
    // checked here.
    bool ReadVectorArgument(const nlohmann::json& args, const char* key, glm::vec3& outVector, std::string& outProblem)
    {
        const nlohmann::json& value = args[key];
        if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() ||
            !value[2].is_number())
        {
            outProblem = std::string("`") + key + "` is three numbers, [x, y, z].";
            return false;
        }
        outVector = glm::vec3(value[0].get<float>(), value[1].get<float>(), value[2].get<float>());
        return true;
    }

    // An argument that is a unit quaternion, {"x", "y", "z", "w"}, as
    // read_animator gives a joint's: false, with why, for one that is not
    // four numbers. Its length is the game's to refuse.
    bool ReadRotationArgument(const nlohmann::json& args, const char* key, glm::quat& outRotation,
                              std::string& outProblem)
    {
        const nlohmann::json& value = args[key];
        const char* parts[4] = {"x", "y", "z", "w"};
        for (const char* part : parts)
        {
            if (!value.is_object() || !value.contains(part) || !value[part].is_number())
            {
                outProblem = std::string("`") + key + "` is a quaternion, {\"x\", \"y\", \"z\", \"w\"}.";
                return false;
            }
        }
        // glm takes w first.
        outRotation = glm::quat(value["w"].get<float>(), value["x"].get<float>(), value["y"].get<float>(),
                                value["z"].get<float>());
        return true;
    }

    nlohmann::json ReachJson(const ObjectJointReach& reach)
    {
        nlohmann::json json = {{"joint", reach.joint},
                               {"target", VectorJson(reach.target)},
                               {"weight", reach.weight},
                               {"middle", reach.middleJoint},
                               {"root", reach.rootJoint}};
        if (reach.hasPole)
        {
            json["pole"] = VectorJson(reach.pole);
        }
        if (reach.hasRotation)
        {
            json["rotation"] = RotationJson(reach.rotation);
        }
        return json;
    }

    nlohmann::json WriteJson(const ObjectJointWrite& write)
    {
        nlohmann::json json = {{"joint", write.joint}, {"weight", write.weight}};
        if (write.hasRotation)
        {
            json["rotation"] = RotationJson(write.rotation);
            json["added"] = write.isAdded;
        }
        if (write.hasScale)
        {
            json["scale"] = VectorJson(write.scale);
        }
        if (write.hasTint)
        {
            json["tint"] = VectorJson(write.tint);
        }
        return json;
    }

    nlohmann::json SpringJson(const ObjectJointSpring& spring)
    {
        return {{"joint", spring.joint},
                {"swings", spring.swingsPerSecond},
                {"damping", spring.damping},
                {"share", spring.share},
                {"reach", VectorJson(spring.reach)},
                {"tip", VectorJson(spring.tip)},
                {"offset", VectorJson(spring.offset)}};
    }

    // Where a reach landed, read back as the next frame poses it: the joint's
    // place in the world, how far it is from its target, and the chain that
    // turned for it — its root and middle, where they are, how far the chain
    // reaches and how far the target is from its root.
    nlohmann::json ReachLanding(const IGame& game, const std::string& name, const ObjectJointReach& asked)
    {
        nlohmann::json landing = nlohmann::json::object();
        ObjectAnimator animator;
        if (!game.ReadAnimator(name, animator))
        {
            return landing;
        }
        const ObjectJointReach* held = nullptr;
        for (const ObjectJointReach& reach : animator.reaches)
        {
            if (reach.joint == asked.joint)
            {
                held = &reach;
            }
        }
        ObjectTransform end;
        ObjectTransform middle;
        ObjectTransform root;
        if (held == nullptr || !game.ReadJoint(name, asked.joint, end) ||
            !game.ReadJoint(name, held->middleJoint, middle) || !game.ReadJoint(name, held->rootJoint, root))
        {
            return landing;
        }
        float distance = glm::length(end.position - asked.target);
        landing = {{"joint", asked.joint},
                   {"position", VectorJson(end.position)},
                   {"rotation", RotationJson(end.rotation)},
                   {"distanceFromTarget", distance},
                   {"reached", distance < 0.001f},
                   {"middle", held->middleJoint},
                   {"middlePosition", VectorJson(middle.position)},
                   {"root", held->rootJoint},
                   {"rootPosition", VectorJson(root.position)},
                   {"chainLength", glm::length(middle.position - root.position) +
                                       glm::length(end.position - middle.position)},
                   {"targetDistance", glm::length(asked.target - root.position)}};
        return landing;
    }
}

std::string GameViewName(GameView view)
{
    return (view == GameView::Scene) ? "scene" : "game";
}

bool GameViewFromName(const std::string& name, GameView& outView)
{
    if (name == "scene")
    {
        outView = GameView::Scene;
        return true;
    }
    if (name == "game")
    {
        outView = GameView::Game;
        return true;
    }
    return false;
}

std::string GizmoModeName(GizmoMode mode)
{
    switch (mode)
    {
    case GizmoMode::Rotate:
        return "rotate";
    case GizmoMode::Scale:
        return "scale";
    case GizmoMode::Move:
    default:
        return "move";
    }
}

bool GizmoModeFromName(const std::string& name, GizmoMode& outMode)
{
    if (name == "move")
    {
        outMode = GizmoMode::Move;
        return true;
    }
    if (name == "rotate")
    {
        outMode = GizmoMode::Rotate;
        return true;
    }
    if (name == "scale")
    {
        outMode = GizmoMode::Scale;
        return true;
    }
    return false;
}

namespace
{
    // A hash of where every object the game lists is, by name: its position,
    // rotation and scale to the bit, the names in order. Two held runs of the
    // same steps from the same start that give one hash stepped the same way
    // (jolt-physics.md M0). FNV-1a, 64 bits, as sixteen hex digits.
    std::string HashOfGameObjects(GameHost& gameHost)
    {
        constexpr std::uint64_t kOffsetBasis = 14695981039346656037ull;
        constexpr std::uint64_t kPrime = 1099511628211ull;

        std::uint64_t hash = kOffsetBasis;
        auto mix = [&hash, kPrime](const void* bytes, std::size_t count)
        {
            const unsigned char* cursor = static_cast<const unsigned char*>(bytes);
            for (std::size_t index = 0; index < count; ++index)
            {
                hash ^= cursor[index];
                hash *= kPrime;
            }
        };

        IGame* activeGame = gameHost.ActiveGame();
        if (activeGame != nullptr)
        {
            std::vector<std::string> names;
            activeGame->ListObjects(names);
            std::sort(names.begin(), names.end());
            for (const std::string& name : names)
            {
                ObjectTransform transform;
                if (!activeGame->ReadTransform(name, transform))
                {
                    continue;
                }
                float numbers[10] = {transform.position.x, transform.position.y, transform.position.z,
                                     transform.rotation.x, transform.rotation.y, transform.rotation.z,
                                     transform.rotation.w, transform.scale.x,    transform.scale.y,
                                     transform.scale.z};
                mix(name.data(), name.size());
                mix(numbers, sizeof(numbers));
            }
        }

        char text[17];
        std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(hash));
        return std::string(text);
    }
}

nlohmann::json DescribeGameObjects(GameHost& gameHost)
{
    // The inspector's own questions, asked of whichever game is running, so a
    // native game that answers them answers here too and one that does not
    // gives an empty list rather than an error.
    IGame* activeGame = gameHost.ActiveGame();

    nlohmann::json objects = nlohmann::json::array();
    if (activeGame != nullptr)
    {
        std::vector<std::string> names;
        activeGame->ListObjects(names);
        for (const std::string& name : names)
        {
            ObjectTransform transform;
            if (!activeGame->ReadTransform(name, transform))
            {
                continue;
            }

            nlohmann::json object;
            object["name"] = name;
            object["position"] = VectorJson(transform.position);
            // Named, as the scene JSON spells it, rather than an array: a
            // quaternion's component order is exactly what gets misremembered.
            object["rotation"] = {{"x", transform.rotation.x}, {"y", transform.rotation.y},
                                  {"z", transform.rotation.z}, {"w", transform.rotation.w}};
            object["scale"] = VectorJson(transform.scale);
            // Every number above is the world's; a child names its parent.
            std::string parent;
            if (activeGame->ReadParent(name, parent))
            {
                object["parent"] = parent;
            }
            if (activeGame->IsRunObject(name))
            {
                object["run"] = true;
            }
            objects.push_back(object);
        }
    }

    nlohmann::json described;
    described["running"] = gameHost.IsRunning();
    described["objects"] = objects;
    return described;
}

namespace
{
    std::string LowerCase(const std::string& text)
    {
        std::string lowered = text;
        std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char character)
        {
            return static_cast<char>(std::tolower(character));
        });
        return lowered;
    }

    // list_objects' filters, for a game that lists thousands (a player's
    // agent asks for "the sacks" or "what is within 10 m", not everything):
    // `contains` keeps the names holding it, case aside; `near` [x, z] with
    // `radius` keeps those within it on the ground, nearest first; `limit`
    // keeps the first so many. With none of them the list is whole, as before.
    // `total` says how many matched before the limit.
    bool FilterGameObjects(nlohmann::json& described, const nlohmann::json& arguments, std::string& outProblem)
    {
        std::string contains = LowerCase(arguments.value("contains", std::string()));
        bool hasNear = arguments.contains("near");
        double nearX = 0.0;
        double nearZ = 0.0;
        if (hasNear)
        {
            const nlohmann::json& near = arguments["near"];
            if (!near.is_array() || near.size() != 2 || !near[0].is_number() || !near[1].is_number())
            {
                outProblem = "near is [x, z] in metres.";
                return false;
            }
            nearX = near[0].get<double>();
            nearZ = near[1].get<double>();
        }
        double radius = arguments.value("radius", 0.0);
        if (radius < 0.0)
        {
            outProblem = "radius is 0 (no bound) or more, in metres.";
            return false;
        }
        int limit = arguments.value("limit", 0);
        if (limit < 0)
        {
            outProblem = "limit is 0 (all) or more.";
            return false;
        }

        struct Kept
        {
            nlohmann::json object;
            double distance = 0.0;
        };
        std::vector<Kept> kept;
        for (const nlohmann::json& object : described["objects"])
        {
            if (!contains.empty() &&
                LowerCase(object.value("name", std::string())).find(contains) == std::string::npos)
            {
                continue;
            }
            Kept entry;
            entry.object = object;
            if (hasNear)
            {
                const nlohmann::json& position = object["position"];
                double acrossX = position[0].get<double>() - nearX;
                double acrossZ = position[2].get<double>() - nearZ;
                entry.distance = std::sqrt(acrossX * acrossX + acrossZ * acrossZ);
                if (radius > 0.0 && entry.distance > radius)
                {
                    continue;
                }
                entry.object["distance"] = std::round(entry.distance * 100.0) / 100.0;
            }
            kept.push_back(entry);
        }
        if (hasNear)
        {
            std::stable_sort(kept.begin(), kept.end(), [](const Kept& first, const Kept& second)
            {
                return first.distance < second.distance;
            });
        }
        described["total"] = kept.size();
        nlohmann::json objects = nlohmann::json::array();
        for (const Kept& entry : kept)
        {
            if (limit > 0 && static_cast<int>(objects.size()) >= limit)
            {
                break;
            }
            objects.push_back(entry.object);
        }
        described["objects"] = objects;
        return true;
    }
}

void RegisterGameHostCommands(GameHost& gameHost)
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    GameHost* host = &gameHost;

    CommandSpec listObjects;
    listObjects.name = "list_objects";
    listObjects.description =
        "List the objects the open game has, with each one's position, rotation (a unit quaternion) and scale "
        "(half-extents along its own axes), all the world's, its parent and whether it is the run's. With no "
        "argument every object; `contains` keeps the names holding it (case aside), `near` [x, z] keeps those "
        "within `radius` metres on the ground, nearest first, each with its distance, and `limit` the first so "
        "many; `total` says how many matched before the limit. Changes nothing.";
    listObjects.category = "state";
    listObjects.readsOnly = true;
    listObjects.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"contains", {{"type", "string"}, {"description", "Keep the names holding this, case aside."}}},
          {"near",
           {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 2}, {"maxItems", 2},
            {"description", "[x, z] in metres: nearest first, each with its distance on the ground."}}},
          {"radius", {{"type", "number"}, {"minimum", 0},
                      {"description", "With near, only those within so many metres; 0 or left out, no bound."}}},
          {"limit", {{"type", "integer"}, {"minimum", 0},
                     {"description", "At most so many; 0 or left out, all."}}}}}};
    registry->Register(listObjects, [host](const nlohmann::json& arguments, CommandReply reply)
    {
        nlohmann::json described = DescribeGameObjects(*host);
        std::string problem;
        if (!FilterGameObjects(described, arguments, problem))
        {
            reply.Fail(problem);
            return;
        }
        std::string sentence = std::to_string(described["objects"].size()) + " object(s)";
        if (described["total"].get<size_t>() != described["objects"].size())
        {
            sentence += " of " + std::to_string(described["total"].get<size_t>()) + " that match";
        }
        reply.Succeed(sentence + ".", described);
    });

    // --- Skeletal animation (skeletal-animation.md M5) ---

    CommandSpec playClip;
    playClip.name = "play_clip";
    playClip.description =
        "Play a clip on an object whose MeshRenderer draws a rigged .glb or .gltf and which has an Animator: from "
        "its start, crossing from what was shown over `fadeSeconds` of the run (0 cuts to it), at `speed` (1 as "
        "made, below 0 backwards), looping or holding its last frame. The run's world only, as a game's PlayClip: "
        "Stop puts back the scene's clip. A clip's time moves only while the game plays, so pause, play_clip, "
        "step_frames gives the same pose every time. An empty clip is the rest pose. Answers what it plays.";
    playClip.category = "run";
    playClip.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"object", {{"type", "string"}, {"description", "The object's name."}}},
          {"clip", {{"type", "string"}, {"description", "The clip's name, as its file gives it."}}},
          {"fadeSeconds", {{"type", "number"}, {"minimum", 0}, {"description", "0 when left out."}}},
          {"speed", {{"type", "number"}, {"description", "1 when left out."}}},
          {"loop", {{"type", "boolean"}, {"description", "true when left out."}}}}},
        {"required", {"object", "clip"}}};
    registry->Register(playClip, [host](const nlohmann::json& args, CommandReply reply)
    {
        IGame* activeGame = host->ActiveGame();
        if (activeGame == nullptr)
        {
            reply.Fail("No game is open.");
            return;
        }
        std::string name = args.value("object", std::string());
        std::string clip = args.value("clip", std::string());
        std::string problem;
        if (!activeGame->PlayClip(name, clip, args.value("fadeSeconds", 0.0f), args.value("speed", 1.0f),
                                  args.value("loop", true), problem))
        {
            reply.Fail(problem);
            return;
        }
        ObjectAnimator animator;
        activeGame->ReadAnimator(name, animator);
        reply.Succeed("\"" + name + "\" plays \"" + clip + "\".",
                      {{"clip", animator.clip},
                       {"seconds", animator.seconds},
                       {"clipSeconds", animator.clipSeconds},
                       {"speed", animator.speed},
                       {"loop", animator.loop},
                       {"isFading", animator.isFading}});
    });

    CommandSpec readAnimator;
    readAnimator.name = "read_animator";
    readAnimator.description =
        "Read an object's Animator: the clip it plays and whether its mesh has it, the seconds into it and its "
        "length, its speed and looping, whether it ended and whether a fade is under way, every clip and joint "
        "its mesh's rig has, and the joints held on points (`reaches`, each with the middle and root joints its "
        "chain turns) and written over the clip (`writes`), as reach_joint and write_joint set them, and those "
        "hung on springs (`springs`, spring_joint's, each with its `offset` along the joint's own axes now). With "
        "`joints`, also where each of those joints is in the world now (position, a unit quaternion, and its "
        "scale times the object's), the reaches and writes applied: what a prop held in a hand is put at, and "
        "how a reach is checked. Changes nothing.";
    readAnimator.category = "state";
    readAnimator.readsOnly = true;
    readAnimator.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"object", {{"type", "string"}, {"description", "The object's name."}}},
          {"joints",
           {{"type", "array"},
            {"items", {{"type", "string"}}},
            {"description", "Joints (the rig's nodes) by name, to read where they are."}}}}},
        {"required", {"object"}}};
    registry->Register(readAnimator, [host](const nlohmann::json& args, CommandReply reply)
    {
        IGame* activeGame = host->ActiveGame();
        if (activeGame == nullptr)
        {
            reply.Fail("No game is open.");
            return;
        }
        std::string name = args.value("object", std::string());
        ObjectAnimator animator;
        if (!activeGame->ReadAnimator(name, animator))
        {
            reply.Fail("\"" + name + "\" is no object with an Animator.");
            return;
        }
        nlohmann::json data = {{"clip", animator.clip},
                               {"hasClip", animator.hasClip},
                               {"seconds", animator.seconds},
                               {"clipSeconds", animator.clipSeconds},
                               {"speed", animator.speed},
                               {"loop", animator.loop},
                               {"isFinished", animator.isFinished},
                               {"isFading", animator.isFading},
                               {"clips", animator.clips},
                               {"joints", animator.joints}};
        // The joints held and written over the clip (inverse-kinematics.md M3).
        nlohmann::json reaches = nlohmann::json::array();
        for (const ObjectJointReach& reach : animator.reaches)
        {
            reaches.push_back(ReachJson(reach));
        }
        nlohmann::json writes = nlohmann::json::array();
        for (const ObjectJointWrite& write : animator.writes)
        {
            writes.push_back(WriteJson(write));
        }
        nlohmann::json springs = nlohmann::json::array();
        for (const ObjectJointSpring& spring : animator.springs)
        {
            springs.push_back(SpringJson(spring));
        }
        data["reaches"] = reaches;
        data["writes"] = writes;
        data["springs"] = springs;
        if (args.contains("joints") && args["joints"].is_array())
        {
            nlohmann::json placed = nlohmann::json::object();
            for (const nlohmann::json& joint : args["joints"])
            {
                if (!joint.is_string())
                {
                    continue;
                }
                ObjectTransform transform;
                if (!activeGame->ReadJoint(name, joint.get<std::string>(), transform))
                {
                    placed[joint.get<std::string>()] = nullptr;
                    continue;
                }
                placed[joint.get<std::string>()] = {
                    {"position", VectorJson(transform.position)},
                    {"rotation",
                     {{"x", transform.rotation.x},
                      {"y", transform.rotation.y},
                      {"z", transform.rotation.z},
                      {"w", transform.rotation.w}}},
                    {"scale", VectorJson(transform.scale)}};
            }
            data["placed"] = placed;
        }
        reply.Succeed("\"" + name + "\" plays \"" + animator.clip + "\".", data);
    });

    // --- Joints held and written over the clip (inverse-kinematics.md M3) ---

    const nlohmann::json turnSchema = {
        {"type", "object"},
        {"properties",
         {{"x", {{"type", "number"}}}, {"y", {{"type", "number"}}}, {"z", {{"type", "number"}}}, {"w", {{"type", "number"}}}}}};

    CommandSpec reachJoint;
    reachJoint.name = "reach_joint";
    reachJoint.description =
        "Hold a joint of an object's rigged mesh (a hand) on a point in the world, as a game's ReachJoint does: "
        "the two joints above it (its parent and grandparent, an elbow and a shoulder, or `middle` and `root`) "
        "turn after the clip so it gets there, the middle bending toward `pole` when given and as the clip bent "
        "it when not, the joint turned to `rotation` (a world quaternion) when given. Out of reach the arm points "
        "straight at the target. `weight` mixes the clip's pose (0) with the reach's (1). Kept until set again "
        "or cleared (clear_joints), solved every frame against where the object is then; the run's world only, "
        "gone at Stop. The object needs an Animator (one with no clip stands in its rest). Answers where the "
        "joint landed, how far from the target, and the chain: its root and middle, their places, how far it "
        "reaches and how far the target is from its root.";
    reachJoint.category = "run";
    reachJoint.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"object", {{"type", "string"}, {"description", "The object's name."}}},
          {"joint", {{"type", "string"}, {"description", "The joint held, the end of the chain (\"R_Hand\")."}}},
          {"target", {{"type", "array"}, {"items", {{"type", "number"}}}, {"description", "[x, y, z] in the world."}}},
          {"pole",
           {{"type", "array"},
            {"items", {{"type", "number"}}},
            {"description", "[x, y, z] in the world the middle joint (the elbow) bends toward."}}},
          {"rotation",
           {{"type", "object"},
            {"properties", turnSchema["properties"]},
            {"description", "The joint's turn in the world, a unit quaternion {x, y, z, w}."}}},
          {"weight", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}, {"description", "1 when left out."}}},
          {"middle", {{"type", "string"}, {"description", "The middle joint; the joint's parent when left out."}}},
          {"root", {{"type", "string"}, {"description", "The root joint; the middle's parent when left out."}}}}},
        {"required", {"object", "joint", "target"}}};
    registry->Register(reachJoint, [host](const nlohmann::json& args, CommandReply reply)
    {
        IGame* activeGame = host->ActiveGame();
        if (activeGame == nullptr)
        {
            reply.Fail("No game is open.");
            return;
        }
        std::string name = args.value("object", std::string());
        ObjectJointReach reach;
        reach.joint = args.value("joint", std::string());
        reach.weight = args.value("weight", 1.0f);
        reach.middleJoint = args.value("middle", std::string());
        reach.rootJoint = args.value("root", std::string());
        std::string problem;
        if (!ReadVectorArgument(args, "target", reach.target, problem))
        {
            reply.Fail(problem);
            return;
        }
        if (args.contains("pole"))
        {
            reach.hasPole = true;
            if (!ReadVectorArgument(args, "pole", reach.pole, problem))
            {
                reply.Fail(problem);
                return;
            }
        }
        if (args.contains("rotation"))
        {
            reach.hasRotation = true;
            if (!ReadRotationArgument(args, "rotation", reach.rotation, problem))
            {
                reply.Fail(problem);
                return;
            }
        }
        if (!activeGame->ReachJoint(name, reach, problem))
        {
            reply.Fail(problem);
            return;
        }
        nlohmann::json landing = ReachLanding(*activeGame, name, reach);
        if (landing.empty())
        {
            reply.Succeed("\"" + name + "\" holds \"" + reach.joint + "\"; its chain is not in its rig yet.", landing);
            return;
        }
        char distance[32];
        std::snprintf(distance, sizeof(distance), "%.6f", landing["distanceFromTarget"].get<float>());
        reply.Succeed("\"" + name + "\" holds \"" + reach.joint + "\" " + distance + " m from its target, turning \"" +
                          landing["root"].get<std::string>() + "\" and \"" + landing["middle"].get<std::string>() +
                          "\".",
                      landing);
    });

    CommandSpec writeJoint;
    writeJoint.name = "write_joint";
    writeJoint.description =
        "Write a joint of an object's rigged mesh over its clip, as a game's WriteJoint does: its `rotation` (a "
        "quaternion in its parent's space) in place of the clip's turn, or with `added` after it (turned by that "
        "from where the clip has it, about its own axes: a finger curled), and its `scale` (three numbers, or one "
        "for all three) in place of the clip's: 0 gathers what hangs from it to its point, a first-person head "
        "hidden; and its `tint` (linear red, green and blue) colours what the joint itself carries. `weight` mixes "
        "the clip's (0) with the write's (1). Kept until set again or cleared (clear_joints); the run's world only, gone at Stop. Writes come before reaches. The object needs an "
        "Animator. Answers where the joint is in the world after it.";
    writeJoint.category = "run";
    writeJoint.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"object", {{"type", "string"}, {"description", "The object's name."}}},
          {"joint", {{"type", "string"}, {"description", "The joint written (\"Head\")."}}},
          {"rotation",
           {{"type", "object"},
            {"properties", turnSchema["properties"]},
            {"description", "A unit quaternion {x, y, z, w} in the joint's parent's space."}}},
          {"added", {{"type", "boolean"}, {"description", "Turn after the clip's turn; false when left out."}}},
          {"scale", {{"description", "[x, y, z], or one number for all three."}}},
          {"tint", {{"description", "[r, g, b], linear, times the material's own colour."}}},
          {"weight", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}, {"description", "1 when left out."}}}}},
        {"required", {"object", "joint"}}};
    registry->Register(writeJoint, [host](const nlohmann::json& args, CommandReply reply)
    {
        IGame* activeGame = host->ActiveGame();
        if (activeGame == nullptr)
        {
            reply.Fail("No game is open.");
            return;
        }
        std::string name = args.value("object", std::string());
        ObjectJointWrite write;
        write.joint = args.value("joint", std::string());
        write.isAdded = args.value("added", false);
        write.weight = args.value("weight", 1.0f);
        std::string problem;
        if (args.contains("rotation"))
        {
            write.hasRotation = true;
            if (!ReadRotationArgument(args, "rotation", write.rotation, problem))
            {
                reply.Fail(problem);
                return;
            }
        }
        if (args.contains("scale"))
        {
            write.hasScale = true;
            if (args["scale"].is_number())
            {
                write.scale = glm::vec3(args["scale"].get<float>());
            }
            else if (!ReadVectorArgument(args, "scale", write.scale, problem))
            {
                reply.Fail("`scale` is three numbers, [x, y, z], or one number.");
                return;
            }
        }
        if (args.contains("tint"))
        {
            write.hasTint = true;
            if (!ReadVectorArgument(args, "tint", write.tint, problem))
            {
                reply.Fail("`tint` is three numbers, [r, g, b].");
                return;
            }
        }
        if (!write.hasRotation && !write.hasScale && !write.hasTint)
        {
            reply.Fail("Give a `rotation`, a `scale`, a `tint` or some of them.");
            return;
        }
        if (!activeGame->WriteJoint(name, write, problem))
        {
            reply.Fail(problem);
            return;
        }
        ObjectTransform transform;
        nlohmann::json data = {{"joint", write.joint}};
        if (activeGame->ReadJoint(name, write.joint, transform))
        {
            data["position"] = VectorJson(transform.position);
            data["rotation"] = RotationJson(transform.rotation);
            data["scale"] = VectorJson(transform.scale);
        }
        reply.Succeed("\"" + name + "\" writes \"" + write.joint + "\" over its clip.", data);
    });

    CommandSpec clearJoints;
    clearJoints.name = "clear_joints";
    clearJoints.description =
        "Let go of an object's joints held on points (reach_joint) and written over its clip (write_joint): those "
        "named in `joints`, or every one when it is left out. The clip's pose comes back. Answers how many are "
        "still held and written.";
    clearJoints.category = "run";
    clearJoints.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"object", {{"type", "string"}, {"description", "The object's name."}}},
          {"joints",
           {{"type", "array"},
            {"items", {{"type", "string"}}},
            {"description", "Joints by name; every one when left out."}}}}},
        {"required", {"object"}}};
    registry->Register(clearJoints, [host](const nlohmann::json& args, CommandReply reply)
    {
        IGame* activeGame = host->ActiveGame();
        if (activeGame == nullptr)
        {
            reply.Fail("No game is open.");
            return;
        }
        std::string name = args.value("object", std::string());
        std::vector<std::string> joints;
        if (args.contains("joints"))
        {
            for (const nlohmann::json& joint : args["joints"])
            {
                if (joint.is_string())
                {
                    joints.push_back(joint.get<std::string>());
                }
            }
        }
        std::string problem;
        if (!activeGame->ClearJoints(name, joints, problem))
        {
            reply.Fail(problem);
            return;
        }
        ObjectAnimator animator;
        activeGame->ReadAnimator(name, animator);
        reply.Succeed("\"" + name + "\" lets go of " + (joints.empty() ? std::string("every joint") : "those joints") +
                          ".",
                      {{"reaches", animator.reaches.size()}, {"writes", animator.writes.size()}});
    });

    CommandSpec springJoint;
    springJoint.name = "spring_joint";
    springJoint.description =
        "Hang a joint of an object's rigged mesh on a spring, as a game's SpringJoint does, so that what it carries "
        "comes after the rest (a belly, a moustache, a hose): it rests where the clip has the joint and is swung by "
        "the joint's own motion in the world. `swings` a second, `damping` (how much of a swing is lost), `share` "
        "(how much of the motion it feels), `reach` ([x, y, z] metres along the joint's own axes it never passes) "
        "and `tip` (a point in the joint's space: the joint is turned so the tip swings; left out, it is moved). "
        "What is left out is as the spring has it. Kept until set again or let go (`off`, which with no joint lets "
        "go of every one); the run's world only, gone at Stop, and a game that sets its own writes over it. "
        "read_animator lists them with how far each is out.";
    springJoint.category = "run";
    springJoint.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"object", {{"type", "string"}, {"description", "The object's name."}}},
          {"joint", {{"type", "string"}, {"description", "The joint hung (\"Belly\")."}}},
          {"swings", {{"type", "number"}, {"description", "Swings a second by itself; 2.5 to begin with."}}},
          {"damping", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}, {"description", "0.3 to begin with."}}},
          {"share", {{"type", "number"}, {"minimum", 0}, {"description", "1 to begin with, all of it."}}},
          {"reach", {{"description", "[x, y, z] metres, or one number for all three."}}},
          {"tip",
           {{"type", "array"}, {"items", {{"type", "number"}}}, {"description", "[x, y, z] in the joint's space."}}},
          {"off", {{"type", "boolean"}, {"description", "Let go of it."}}}}},
        {"required", {"object"}}};
    registry->Register(springJoint, [host](const nlohmann::json& args, CommandReply reply)
    {
        IGame* activeGame = host->ActiveGame();
        if (activeGame == nullptr)
        {
            reply.Fail("No game is open.");
            return;
        }
        const std::string name = args.value("object", std::string());
        ObjectJointSpring spring;
        spring.joint = args.value("joint", std::string());
        std::string problem;
        if (args.value("off", false))
        {
            if (!activeGame->ClearSprings(name, spring.joint, problem))
            {
                reply.Fail(problem);
                return;
            }
            reply.Succeed("\"" + name + "\" lets go of " +
                          (spring.joint.empty() ? std::string("every spring") : "the spring of \"" + spring.joint + "\"") +
                          ".");
            return;
        }
        ObjectAnimator animator;
        activeGame->ReadAnimator(name, animator);
        for (const ObjectJointSpring& hung : animator.springs)
        {
            if (hung.joint == spring.joint)
            {
                spring = hung;
            }
        }
        spring.swingsPerSecond = args.value("swings", spring.swingsPerSecond);
        spring.damping = args.value("damping", spring.damping);
        spring.share = args.value("share", spring.share);
        if (args.contains("reach"))
        {
            if (args["reach"].is_number())
            {
                spring.reach = glm::vec3(args["reach"].get<float>());
            }
            else if (!ReadVectorArgument(args, "reach", spring.reach, problem))
            {
                reply.Fail("`reach` is three numbers, [x, y, z], or one number.");
                return;
            }
        }
        if (args.contains("tip") && !ReadVectorArgument(args, "tip", spring.tip, problem))
        {
            reply.Fail(problem);
            return;
        }
        if (!activeGame->SpringJoint(name, spring, problem))
        {
            reply.Fail(problem);
            return;
        }
        reply.Succeed("\"" + name + "\" hangs \"" + spring.joint + "\" on a spring.", SpringJson(spring));
    });

    // --- The game's gizmos (sands-engine.md E53) ---

    CommandSpec setGizmos;
    setGizmos.name = "set_gizmos";
    setGizmos.description =
        "Show or hide the game's gizmos — the lines a game draws over its world to show what is not drawn "
        "(IGame::DrawGizmos), as the Gizmos button beside the shading buttons does for the view shown — in "
        "the Scene view, the Game view or both. On in the Scene view and off in the Game view until asked. "
        "A view left out keeps what it had. Answers both, and how many lines the game drew last.";
    setGizmos.category = "camera";
    setGizmos.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"sceneView", {{"type", "boolean"}, {"description", "Gizmos in the Scene view."}}},
          {"gameView", {{"type", "boolean"}, {"description", "Gizmos in the Game view."}}}}}};
    registry->Register(setGizmos, [host](const nlohmann::json& args, CommandReply reply)
    {
        if (args.contains("sceneView"))
        {
            host->ShowGizmos(GameView::Scene, args.value("sceneView", true));
        }
        if (args.contains("gameView"))
        {
            host->ShowGizmos(GameView::Game, args.value("gameView", false));
        }
        bool isSceneShown = host->AreGizmosShown(GameView::Scene);
        bool isGameShown = host->AreGizmosShown(GameView::Game);
        std::string message = std::string("Gizmos ") + (isSceneShown ? "on" : "off") + " in the Scene view, " +
                              (isGameShown ? "on" : "off") + " in the Game view.";
        reply.Succeed(message, {{"sceneView", isSceneShown},
                                {"gameView", isGameShown},
                                {"lines", host->LastGizmoLineCount()},
                                {"dropped", host->LastGizmoDroppedCount()}});
    });

    CommandSpec toggleGizmos;
    toggleGizmos.name = "toggle_gizmos";
    toggleGizmos.description = "Turn the game's gizmos on or off in the view shown, Scene or Game, as the Gizmos "
                               "button beside the shading buttons does. Answers where they are shown now.";
    toggleGizmos.category = "camera";
    registry->Register(toggleGizmos, [host](const nlohmann::json&, CommandReply reply)
    {
        GameView view = host->ActiveView();
        host->ShowGizmos(view, !host->AreGizmosShown(view));
        bool isShown = host->AreGizmosShown(view);
        reply.Succeed(std::string("Gizmos ") + (isShown ? "on" : "off") + " in the " + GameViewName(view) +
                          " view.",
                      {{"view", GameViewName(view)},
                       {"sceneView", host->AreGizmosShown(GameView::Scene)},
                       {"gameView", host->AreGizmosShown(GameView::Game)}});
    });

    CommandSpec setUntextured;
    setUntextured.name = "set_untextured";
    setUntextured.description =
        "Draw the project's world with no paint on it, or in its own colours again, as the top bar's Untextured button "
        "does: every mesh, the ground and the dust in one matte light grey, under the game's own light, shadows, "
        "occlusion, air and tone curve, to judge shapes, proportions and light apart from colours. Scene view and Game "
        "view alike, running or held. Glass is solid and a glow is none; what an image's alpha cuts away stays cut "
        "away; the sky, the sea, the lamps' light, signs' letters, outlines, the ink and the UI are as they were. `relief` keeps what "
        "stands in for triangles: normal maps, baked creases, micro detail and the ground's ripples and grains; "
        "without it (the way it starts) only shapes are drawn. untextured flips it when left out, unless relief is given, which then turns it on; "
        "relief left out stays as it was. Not saved. Answers both.";
    setUntextured.category = "camera";
    setUntextured.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"untextured",
           {{"type", "boolean"}, {"description", "true for the plain grey, false for the world's own colours."}}},
          {"relief",
           {{"type", "boolean"}, {"description", "true to keep the relief no triangle has, false for shapes alone."}}}}}};
    registry->Register(setUntextured, [](const nlohmann::json& args, CommandReply reply)
    {
        const bool isUntextured = args.value("untextured", args.contains("relief") || !GameHost::IsUntextured());
        GameHost::SetUntextured(isUntextured, args.value("relief", GameHost::HasUntexturedRelief()));
        reply.Succeed(isUntextured ? "The world is drawn untextured." : "The world is drawn in its own colours.",
                      {{"untextured", GameHost::IsUntextured()}, {"relief", GameHost::HasUntexturedRelief()}});
    });

    // --- Holding the run (agent-tools.md M2) ---

    CommandSpec pause;
    pause.name = "pause";
    pause.description = "Hold the running game still, as the Pause button does: it is drawn and the editor works, "
                        "but nothing in it moves and its clock stands. Asked while nothing runs, the next play "
                        "starts held, so a run can be stepped from its first step. Stop ends the hold.";
    pause.category = "run";
    registry->Register(pause, [host](const nlohmann::json&, CommandReply reply)
    {
        nlohmann::json data = {{"paused", true}, {"running", host->IsRunning()},
                               {"simulatedSeconds", host->SimulatedSeconds()}};
        if (host->IsPaused())
        {
            reply.Succeed("Already paused.", data);
            return;
        }
        host->Pause();
        reply.Succeed(host->IsRunning() ? "Paused." : "Paused: the next play starts held.", data);
    });

    CommandSpec resume;
    resume.name = "resume";
    resume.description = "Let a held game go on at the frame rate, as the Pause button does when it is down. "
                         "Steps still owed are dropped.";
    resume.category = "run";
    registry->Register(resume, [host](const nlohmann::json&, CommandReply reply)
    {
        if (!host->IsPaused())
        {
            reply.Succeed("Not paused.", {{"paused", false}, {"running", host->IsRunning()}});
            return;
        }
        host->Resume();
        reply.Succeed(host->IsRunning() ? "Resumed." : "Resumed: the next play starts running.",
                      {{"paused", false}, {"running", host->IsRunning()}});
    });

    CommandSpec stepFrames;
    stepFrames.name = "step_frames";
    stepFrames.description = "Step the running game `count` times, holding it first, as the Step button does once: "
                             "each step is one frame in which the game is handed exactly one physics step (1/60 s), "
                             "so the same steps from the same start give the same numbers. Answers once they have "
                             "run, with the game time since play; the game is left held.";
    stepFrames.category = "run";
    stepFrames.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"count",
           {{"type", "integer"},
            {"minimum", 1},
            {"maximum", 600},
            {"description", "How many steps; 1 when left out."}}}}}};
    registry->Register(
        stepFrames,
        [host](const nlohmann::json& args, CommandReply reply)
        {
            int count = args.value("count", 1);
            host->StepFrames(count, [host, count, reply](int stepsTaken, bool finished) mutable
            {
                nlohmann::json data = {{"steps", stepsTaken},
                                       {"simulatedSeconds", host->SimulatedSeconds()},
                                       {"paused", host->IsPaused()},
                                       {"running", host->IsRunning()}};
                if (finished)
                {
                    reply.Succeed("Stepped " + std::to_string(stepsTaken) + (stepsTaken == 1 ? " time" : " times") +
                                      "; held.",
                                  data);
                    return;
                }
                reply.Fail("Stepped " + std::to_string(stepsTaken) + " of " + std::to_string(count) +
                               ": the run stopped, resumed or was stepped anew first.",
                           data);
            });
        },
        [host]()
        {
            return host->IsRunning() ? std::string() : std::string("Nothing is running: play first.");
        });

    CommandSpec measureRender;
    measureRender.name = "measure_render";
    measureRender.description =
        "Measure what the game's picture costs over the frames drawn in the next `seconds` (default 2): GPU and "
        "CPU milliseconds from the target's clear to its resolve, and the interval between frames, each as "
        "median, p95, max and mean, with how many frames took longer than two 60 Hz frames (33 ms) and than "
        "83 ms, where physics stops keeping up. Answers when the window is over. Every frame of the window is "
        "timed on the GPU, which on Apple's GL keeps the CPU and the GPU from working at once (about 2 ms of a "
        "busy frame); with `gpu` false none is, and the frames are as a player has them, without GPU numbers. "
        "With `finish`, every frame of the window waits for the GPU before and after, so its CPU time is the "
        "GPU's real time: what checks the GPU number, at the cost of the frame rate. With the whole, `passes`: "
        "the window's last frame pass by pass in the order drawn (cloud volume, sky, ground layers, sun shadows "
        "and each cascade, opaque, instanced, ground, ambient occlusion, mirage, see-through, puffs, post, ui "
        "layer, gizmos and overlay, resolve and present), each with its `depth` (1 a part of the pass before "
        "it), the `drawCalls` and `vertices` handed to the GPU in it, its `gpuMs` and its `cpuMs` (the CPU's time "
        "from the pass's start to its end, what a frame's CPU spike is found by) over the window, and the "
        "frame's `drawCalls` and `vertices` in all, and `cpuOutsidePassesMs`, the draw's CPU outside every pass "
        "of depth 0; `passTimes` false where the driver keeps no timestamp (a "
        "Mac's OpenGL), and the passes are then counted and not timed. Changes nothing; get_state's game.render "
        "has the last second, with the last frame's passes, and the GPU times of one frame in 32.";
    measureRender.category = "state";
    measureRender.readsOnly = true;
    measureRender.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"seconds", {{"type", "number"}, {"description", "How long to measure, 0.25 to 120 (default 2)."}}},
          {"finish", {{"type", "boolean"}, {"description", "Wait for the GPU around every frame (default false)."}}},
          {"gpu",
           {{"type", "boolean"},
            {"description", "Time every frame on the GPU (default true); false measures the frames untimed."}}}}}};
    registry->Register(measureRender, [](const nlohmann::json& args, CommandReply reply)
    {
        double seconds = args.value("seconds", 2.0);
        if (seconds < 0.25 || seconds > 120.0)
        {
            reply.Fail("seconds must be between 0.25 and 120.");
            return;
        }

        std::string reason;
        if (!RenderTiming::StartMeasurement(seconds, args.value("finish", false), args.value("gpu", true), reply,
                                            reason))
        {
            reply.Fail(reason);
        }
    }, [host]()
    {
        return host->ActiveGame() == nullptr ? std::string("No game is open.") : std::string();
    });

    CommandSpec measureFrame;
    measureFrame.name = "measure_frame";
    measureFrame.description =
        "Measure what the application's whole frame costs over the frames of the next `seconds` (default 2), "
        "the editor's UI and everything around the game's picture (editor-performance.md M0): each frame's "
        "`workMs` (from the last swap's end to the frame's hand-over), `presentMs` (a tab handing its picture "
        "to its window's shell), `swapMs` (the swap, with its wait for the display) and `intervalMs`, as "
        "median, p95, max and mean, with the frames over 12.5, 25 and 50 ms (shown twice at least at 120, 60 "
        "and 30 Hz); `sections`, the frame's parts as "
        "nested scope timers in the order first met (each service's Update by its class, the editor's parts by "
        "name: the agent's events, the scene and its top bar, Hierarchy, Inspector, "
        "map, Modelling, the game's picture and its overlay, BendGUI's end of frame), each with its `depth` "
        "and `parent`, its CPU milliseconds over the frames it ran in, its mean over every frame, and its GL "
        "calls a frame (draw calls, uniform calls, programs bound, buffer uploads and their bytes, texture "
        "uploads, counted only while this measures); `sectionsMs`, the top-level sections' sum, and "
        "`outsideSectionsMs`, the work outside them; `gpu`, the GPU's elapsed time from the frame's start to "
        "its hand-over (`frameMs`), the game's picture within it (`gameMs`), the rest (`uiMs`) and the "
        "hand-over (`presentMs`), every frame stamped with GL_TIMESTAMP, which includes whatever the GPU "
        "waited for the CPU in that span (none where the driver keeps no timestamp, a Mac); `process`, the "
        "process's CPU time over every thread a frame and as a share of one core, and its private bytes before "
        "and after; `counts`, what the editor hands in a frame (BendGUI's panels, text strings, characters "
        "measured, wrapped texts and lines); `window`, the window's size in points and pixels. With `vsync` "
        "false the swap does not wait for the display during the window, and the frame runs as fast as it is "
        "made; the wait is put back after. Changes nothing else; get_state's `frame` has the last second.";
    measureFrame.category = "state";
    measureFrame.readsOnly = true;
    measureFrame.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"seconds", {{"type", "number"}, {"description", "How long to measure, 0.25 to 120 (default 2)."}}},
          {"vsync",
           {{"type", "boolean"},
            {"description", "Wait for the display at the swap (default true); false measures the frame unpaced."}}}}}};
    registry->Register(measureFrame, [](const nlohmann::json& args, CommandReply reply)
    {
        double seconds = args.value("seconds", 2.0);
        if (seconds < 0.25 || seconds > 120.0)
        {
            reply.Fail("seconds must be between 0.25 and 120.");
            return;
        }

        std::string reason;
        if (!FrameTiming::StartMeasurement(seconds, args.value("vsync", true), reply, reason))
        {
            reply.Fail(reason);
        }
    });

    // The application's whole frame over the last second (FrameTiming).
    registry->AddStateSection("frame", []()
    {
        return FrameTiming::Describe();
    });

    CommandSpec measurePhysics;
    measurePhysics.name = "measure_physics";
    measurePhysics.description =
        "Measure what the physics step costs over `steps` held steps (default 60): holds the running game, steps "
        "it that many times at once, in the frame that asks and with none drawn between, each one 1/60 s "
        "substep, and answers each part's microseconds a substep (the "
        "behaviours, the solver's step, the children placed after it, the collisions dispatched, and the whole) "
        "as median, p95, max and mean, with what the last substep stepped (colliders, rigidbodies, how many the "
        "solver may move, how many of those sleep, the pairs touching) and `hash`, a hash of every object's "
        "position, rotation and scale after the last step: the same steps from the same start give the same "
        "hash, or the step is not deterministic. The game is left held. get_state's game.physics has the last "
        "second of substeps and the sums since the editor began.";
    measurePhysics.category = "run";
    measurePhysics.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"steps",
           {{"type", "integer"},
            {"minimum", 1},
            {"maximum", 100000},
            {"description", "How many steps; 60 when left out."}}}}}};
    registry->Register(
        measurePhysics,
        [host](const nlohmann::json& args, CommandReply reply)
        {
            int count = args.value("steps", 60);
            if (count < 1 || count > 100000)
            {
                reply.Fail("steps must be between 1 and 100000.");
                return;
            }
            PhysicsTiming::BeginWindow();
            int stepsTaken = host->StepNow(count);
            nlohmann::json data = PhysicsTiming::EndWindow();
            if (stepsTaken == 0)
            {
                reply.Fail("Nothing is running: play first.");
                return;
            }
            data["steps"] = stepsTaken;
            data["simulatedSeconds"] = host->SimulatedSeconds();
            data["hash"] = HashOfGameObjects(*host);
            reply.Succeed("Measured " + std::to_string(stepsTaken) + (stepsTaken == 1 ? " step" : " steps") +
                              "; held.",
                          data);
        },
        [host]()
        {
            return host->IsRunning() ? std::string() : std::string("Nothing is running: play first.");
        });

#ifdef GHOST_DEBUG_HOOKS
    CommandSpec physicsSelfTest;
    physicsSelfTest.name = "physics_selftest";
    physicsSelfTest.description =
        "Step Jolt Physics on a world of its own, with no scene (a test hook): `boxes` half-metre boxes (default "
        "400) dropped in 5 by 5 columns on a ground and stepped `steps` times (default 240), each one 1/60 s, "
        "over Jolt's thread pool or, with `threads` false, on the calling thread alone. Answers each step's "
        "microseconds as median, p95, max and mean, how many bodies are awake after, the world's `hash` (the "
        "same call twice gives the same hash, on the pool or off it, or the step is not deterministic), how far "
        "a lone falling box strays from v -= g dt, x += v dt over 120 steps, in millimetres, and what the "
        "library was built as; and of a limp figure (`figure`) run into by a body of 450 kg at 8 m/s: when it "
        "lies still, how far off, how far its joints came apart at the worst and what the body lost of its "
        "speed, which is nothing. It holds the frame that asks for as long as it steps. With `keep` the pile's world "
        "is left standing afterwards, for toggle_physics_debug to draw, until the next self-test; without it "
        "the one kept before is dropped. Changes nothing of the scene.";
    physicsSelfTest.category = "state";
    physicsSelfTest.readsOnly = true;
    physicsSelfTest.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"boxes", {{"type", "integer"}, {"minimum", 0}, {"maximum", 60000}, {"description", "Default 400."}}},
          {"steps", {{"type", "integer"}, {"minimum", 1}, {"maximum", 6000}, {"description", "Default 240."}}},
          {"threads", {{"type", "boolean"}, {"description", "Step over the thread pool (default true)."}}},
          {"keep", {{"type", "boolean"}, {"description", "Leave the pile standing to be drawn (default false)."}}}}}};
    registry->Register(physicsSelfTest, [](const nlohmann::json& args, CommandReply reply)
    {
        int boxes = args.value("boxes", 400);
        int steps = args.value("steps", 240);
        if (boxes < 0 || boxes > 60000 || steps < 1 || steps > 6000)
        {
            reply.Fail("boxes must be 0 to 60000 and steps 1 to 6000.");
            return;
        }
        nlohmann::json data =
            PhysicsRuntime::SelfTest(boxes, steps, args.value("threads", true), args.value("keep", false));
        reply.Succeed("Stepped " + std::to_string(boxes) + " boxes " + std::to_string(steps) + " times.", data);
    });

#endif

    // An editor's, in every build that has Jolt's debug renderer (every editor
    // since jolt-physics.md D3 was widened on 2026-12-13), and the Scene view's
    // Physics button, left of Gizmos, does the same.
    CommandSpec togglePhysicsDebug;
    togglePhysicsDebug.name = "toggle_physics_debug";
    togglePhysicsDebug.description =
        "Turn Jolt Physics' own debug drawing on or off in the Scene view, as the Physics button left of Gizmos "
        "does, or set it with `show`: every body of every physics world standing in wireframe, as the shape the "
        "solver holds, coloured by whether it sleeps, and the contacts the last step found. Drawn as gizmos are, "
        "faint where the world hides it. A step draws its contacts while this is on, which costs the step: leave "
        "it off to measure. Answers whether it is shown and how many lines the last frame drew.";
    togglePhysicsDebug.category = "camera";
    togglePhysicsDebug.inputSchema = {
        {"type", "object"},
        {"properties", {{"show", {{"type", "boolean"}, {"description", "On or off; left out, the other of now."}}}}}};
    registry->Register(
        togglePhysicsDebug,
        [host](const nlohmann::json& args, CommandReply reply)
        {
            PhysicsRuntime::ShowDebug(args.value("show", !PhysicsRuntime::IsDebugShown()));
            bool isShown = PhysicsRuntime::IsDebugShown();
            reply.Succeed(std::string("Physics debug drawing ") + (isShown ? "on." : "off."),
                          {{"shown", isShown}, {"lines", host->LastPhysicsDebugLineCount()}});
        },
        []()
        {
            return PhysicsRuntime::HasDebugRenderer() ? std::string()
                                                      : std::string("This build has no Jolt debug renderer.");
        });

    CommandSpec captureFrames;
    captureFrames.name = "capture_frames";
    captureFrames.description =
        "Write the game's picture of the next `count` frames, each as GameHost resolved it (the game, its overlay "
        "and the editor's, before the HUD), into `directory` as frame-0000.png and on, while the game is stepped "
        "by exactly 1/60 s a frame whatever the wall clock says, so the same capture of a moving game is the same "
        "frames (path-tracing.md M4). Answers when the last is written, which takes the better part of a second a "
        "frame in a Debug build; a change of the picture's size, a reload, a view switch or Stop ends it with "
        "why. The answer's firstRunningFrame is the first frame drawn while the game ran (-1 for none), which "
        "lines up two captures that pressed Play during them. Holds the game's step while it runs, and changes "
        "nothing else.";
    captureFrames.category = "state";
    // Not a read: it holds the step the game moves by while it runs.
    captureFrames.readsOnly = false;
    captureFrames.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"count", {{"type", "integer"}, {"description", "Frames to write, 1 to 600."}}},
          {"directory", {{"type", "string"}, {"description", "Where, an absolute path; made when it is not there."}}}}},
        {"required", {"count", "directory"}}};
    registry->Register(captureFrames, [](const nlohmann::json& args, CommandReply reply)
    {
        int count = args["count"].get<int>();
        std::string directory = args["directory"].get<std::string>();
        if (count < 1 || count > 600)
        {
            reply.Fail("count is 1 to 600.");
            return;
        }
        if (directory.empty() || !std::filesystem::path(directory).is_absolute())
        {
            reply.Fail("directory is an absolute path.");
            return;
        }
        std::string why;
        if (!FrameCapture::Start(static_cast<unsigned int>(count), directory, reply, why))
        {
            reply.Fail(why);
        }
    }, [host]()
    {
        return host->ActiveGame() == nullptr ? std::string("No game is open.") : std::string();
    });

    CommandSpec waitForAssets;
    waitForAssets.name = "wait_for_assets";
    waitForAssets.description =
        "Answer once every mesh and texture the game's picture has asked for is in. A project's mesh files are "
        "read and its images decoded off the main thread and drawn as they arrive (a mesh as nothing until it "
        "is read, then in its own colour until its textures are in), so a screenshot taken right after "
        "open_project, a reload or a new view may show some still missing; one taken after this answers shows "
        "them all, and the sky, whose first atmosphere is built off the main thread too. Answers when nothing "
        "is loading and a picture was drawn whole since it was asked, with how many are loaded; fails if the "
        "project closes first. capture_frames and render_frames wait for them "
        "by themselves. Changes nothing.";
    waitForAssets.category = "state";
    waitForAssets.readsOnly = true;
    waitForAssets.inputSchema = {{"type", "object"}, {"properties", nlohmann::json::object()}};
    registry->Register(waitForAssets, [](const nlohmann::json& args, CommandReply reply)
    {
        Contexts::Get<AssetService>()->AnswerWhenAssetsLoaded(reply);
    }, [host]()
    {
        return host->ActiveGame() == nullptr ? std::string("No game is open.") : std::string();
    });

    registry->AddStateSection("game", [host]()
    {
        nlohmann::json game;
        IGame* activeGame = host->ActiveGame();
        game["module"] = (activeGame != nullptr) ? nlohmann::json(activeGame->Name()) : nlohmann::json();
        game["running"] = host->IsRunning();
        game["paused"] = host->IsPaused();
        // Still making its world over frames, neither updated nor drawn
        // (IGame::ContinueLoading, game-loads-aside.md D1).
        game["loading"] = host->IsGameLoading();
        game["stepsOwed"] = host->StepsOwed();
        game["simulatedSeconds"] = host->SimulatedSeconds();
        game["saveDirectory"] = host->SaveDirectory();
        game["view"] = GameViewName(host->ActiveView());
        // In window points, top-left origin, as /input takes them: a point at
        // (u, v) across and down the view is x + u * width, y + v * height.
        const GameViewport& viewport = host->LastViewport();
        game["viewport"] = {{"x", viewport.panelX},
                            {"y", viewport.panelY},
                            {"width", viewport.panelWidth},
                            {"height", viewport.panelHeight}};
        game["selection"] = host->SelectedObject().empty() ? nlohmann::json() : nlohmann::json(host->SelectedObject());
        game["gizmoMode"] = GizmoModeName(host->ActiveGizmoMode());
        // The game's own gizmos (sands-engine.md E53): where they are shown,
        // and the lines the last frame that drew them had.
        game["gizmos"] = {{"sceneView", host->AreGizmosShown(GameView::Scene)},
                          {"gameView", host->AreGizmosShown(GameView::Game)},
                          {"lines", host->LastGizmoLineCount()},
                          {"dropped", host->LastGizmoDroppedCount()}};
        // Whether the world is drawn with no paint on it (set_untextured).
        game["untextured"] = {{"on", GameHost::IsUntextured()}, {"relief", GameHost::HasUntexturedRelief()}};
        // Mouse look (sands-engine.md E1a): whether the game asked for the
        // pointer last frame, and whether the host gave it.
        game["pointerCaptureRequested"] = Input::Editor::WasPointerCaptureRequested();
        game["pointerCaptured"] = Input::Editor::IsPointerCaptured();
        // The gamepad as the last frame published it (sands-engine.md E1b):
        // the buttons that are down and the axes off their rest.
        {
            const GamepadState& pad = Input::Editor::Gamepad();
            nlohmann::json down = nlohmann::json::array();
            for (int button = 0; button < static_cast<int>(GamepadButton::Count); ++button)
            {
                if (pad.buttons[button])
                {
                    down.push_back(Input::GamepadButtonName(static_cast<GamepadButton>(button)));
                }
            }
            nlohmann::json axes = nlohmann::json::object();
            for (int axis = 0; axis < static_cast<int>(GamepadAxis::Count); ++axis)
            {
                if (pad.axes[axis] != 0.0f)
                {
                    axes[Input::GamepadAxisName(static_cast<GamepadAxis>(axis))] = pad.axes[axis];
                }
            }
            float rumbleLow = 0.0f;
            float rumbleHigh = 0.0f;
            Input::ReadGamepadRumble(rumbleLow, rumbleHigh);
            game["gamepad"] = {{"connected", pad.isConnected},
                               {"kind", Input::GamepadKindName(Input::LastGamepadKind())},
                               {"down", down},
                               {"axes", axes},
                               {"rumble", {rumbleLow, rumbleHigh}}};
        }
        // The project's meshes and textures (AssetService): those in, and
        // those asked for and still being read off the main thread.
        AssetService* assets = Contexts::Get<AssetService>();
        game["assets"] = {{"meshesLoaded", assets->MeshesLoaded()},
                          {"meshesLoading", assets->MeshesLoading()},
                          {"meshVertices", assets->MeshVerticesLoaded()},
                          {"meshIndices", assets->MeshIndicesLoaded()},
                          {"meshesClosed", assets->MeshesClosed()},
                          {"texturesLoaded", assets->TexturesLoaded()},
                          {"texturesLoading", assets->TexturesLoading()}};
        // What the image textures take on the GPU (sands-engine.md E65): every
        // one the TextureLoader holds, a project's and the runtime's own, by
        // format and the largest of them, each with its whole mip chain.
        {
            constexpr size_t kLargestShown = 12;
            constexpr double kBytesPerMegabyte = 1024.0 * 1024.0;
            size_t heldTextures = 0;
            size_t heldBytes = 0;
            nlohmann::json byFormat = nlohmann::json::array();
            for (const TextureLoader::FormatTotal& total : TextureLoader::HeldByFormat())
            {
                heldTextures += total.textures;
                heldBytes += total.bytes;
                byFormat.push_back({{"format", total.format},
                                    {"textures", total.textures},
                                    {"megabytes", static_cast<double>(total.bytes) / kBytesPerMegabyte}});
            }
            nlohmann::json largest = nlohmann::json::array();
            for (const TextureLoader::HeldTexture& held : TextureLoader::LargestHeld(kLargestShown))
            {
                largest.push_back({{"label", held.label},
                                   {"format", held.format},
                                   {"size", {held.width, held.height}},
                                   {"megabytes", static_cast<double>(held.bytes) / kBytesPerMegabyte}});
            }
            game["assets"]["textureMemory"] = {{"textures", heldTextures},
                                               {"bytes", heldBytes},
                                               {"megabytes", static_cast<double>(heldBytes) / kBytesPerMegabyte},
                                               {"byFormat", byFormat},
                                               {"largest", largest}};
        }
        // How long the game's picture takes (path-tracing.md M0).
        game["render"] = RenderTiming::Describe();
        // What the physics step costs and what it steps (jolt-physics.md M0).
        game["physics"] = PhysicsTiming::Describe();
        // The library the bodies move to, as it was built (PhysicsWorld.h).
        game["physics"]["library"] = PhysicsRuntime::Describe();
        game["physics"]["library"]["debugLines"] = host->LastPhysicsDebugLineCount();
        // How the last raster frame drew the objects (scene-objects.md M3)
        // and their particles (M4).
        const RasterObjectCounts& objects = LastRasterObjects();
        game["render"]["objects"] = {{"alone", objects.alone},
                                     {"instanced", objects.instanced},
                                     {"hidden", objects.hidden},
                                     {"instancedGroups", objects.instancedGroups},
                                     {"depthFirst", objects.depthFirst},
                                     {"atLevel", objects.atLevel}};
        game["render"]["particles"] = {{"systems", objects.particleSystems},
                                       {"meshParticles", objects.meshParticles},
                                       {"puffs", objects.puffs},
                                       {"streaks", objects.streaks}};
        // The UI layer's parts that blurred what was behind them (game-ui.md
        // M8).
        game["render"]["ui"] = {{"backdropBlurs", objects.backdropBlurs}};
        // The scene's lamps and whether a compute pass sorted them into the
        // view's clusters (graphics-quality.md M4).
        game["render"]["lamps"] = {{"count", objects.lamps},
                                   {"clustered", objects.areLampsClustered},
                                   {"casting", objects.lampShadowLamps},
                                   {"shadowTilesDrawn", objects.lampShadowTilesDrawn}};
        // The cells outlined in the ground layers' lines' windows drawn
        // (sands-engine.md E55).
        game["render"]["groundLines"] = {{"outlinedCells", objects.groundLineCells}};
        // A heightfield's ground (sands-engine.md E58): the nodes the picture
        // drew of it after its cull and their triangles, and each of the
        // sun's cascades'. A count, so it is the same at the same held frame
        // and a change of what is drawn shows in it where a millisecond's
        // would be lost in the noise. `fine` is its fine window's: of those
        // nodes the fine ones, the picture's and each cascade's; the texels
        // of the window's first level baked and sent in that frame and the
        // rectangles they lay in, each inside one square; the microseconds
        // the bake and the sending took; the detail samples that have a
        // share, 0 while nothing reads the window; and how far from the eye
        // the fine nodes reach.
        game["render"]["heightfield"] = {{"nodes", objects.heightfieldNodes},
                                         {"triangles", objects.heightfieldTriangles},
                                         {"castNodes", objects.heightfieldCastNodes},
                                         {"castTriangles", objects.heightfieldCastTriangles},
                                         {"fine",
                                          {{"nodes", objects.heightfieldFineNodes},
                                           {"castNodes", objects.heightfieldFineCastNodes},
                                           {"texels", objects.heightfieldFineTexels},
                                           {"squares", objects.heightfieldFineSquares},
                                           {"bakeMicroseconds", objects.heightfieldFineBakeMicroseconds},
                                           {"sendMicroseconds", objects.heightfieldFineSendMicroseconds},
                                           {"present", objects.heightfieldFinePresent},
                                           {"reachMetres", objects.heightfieldFineReachMetres}}}};
        game["render"]["decals"] = {{"shown", objects.decals}, {"images", objects.decalImages}};
        // The heightfields the last frame drew and how many of them by a
        // program of their own (GroundProgram.h), the variants of it linked,
        // and whether one is being compiled now.
        game["render"]["groundProgram"] = {{"draws", objects.groundDraws},
                                           {"byOwnProgram", objects.groundDrawsByOwnProgram},
                                           {"variants", objects.groundPrograms},
                                           {"compiling", GLProgram::IsCompilingAhead()}};
        // What a raster frame's setting up has cost the CPU, summed since
        // the process began (sands-engine.md E82): two reads price the
        // frames between them.
        const RasterWorkTotals& work = RasterWork();
        game["render"]["work"] = {
            {"frames", work.frames},
            {"placeObjectsMicroseconds", work.placeObjectsMicroseconds},
            {"placeParticlesMicroseconds", work.placeParticlesMicroseconds},
            {"placeHeightfieldsMicroseconds", work.placeHeightfieldsMicroseconds},
            {"castersMicroseconds", work.castersMicroseconds},
            {"heightfieldSamplesMicroseconds", work.heightfieldSamplesMicroseconds},
            {"heightfieldDetailBakeMicroseconds", work.heightfieldDetailBakeMicroseconds},
            {"heightfieldDetailSendMicroseconds", work.heightfieldDetailSendMicroseconds},
            {"heightfieldDetailMeasureMicroseconds", work.heightfieldDetailMeasureMicroseconds},
            {"heightfieldFineMicroseconds", work.heightfieldFineMicroseconds},
            {"heightfieldChooseMicroseconds", work.heightfieldChooseMicroseconds},
            {"heightfieldDetailChunks", work.heightfieldDetailChunks},
            {"heightfieldDetailRectangles", work.heightfieldDetailRectangles},
            {"heightfieldDetailTexels", work.heightfieldDetailTexels},
            {"groundLayerMicroseconds", work.groundLayerMicroseconds},
            {"groundLayerTexelMicroseconds", work.groundLayerTexelMicroseconds},
            {"groundLayerMarkMicroseconds", work.groundLayerMarkMicroseconds},
            {"groundLayerCoverageMicroseconds", work.groundLayerCoverageMicroseconds},
            {"groundLayerCoverageMeasureMicroseconds", work.groundLayerCoverageMeasureMicroseconds},
            {"groundLayerReadMicroseconds", work.groundLayerReadMicroseconds},
            {"groundLayerStraightenMicroseconds", work.groundLayerStraightenMicroseconds},
            {"groundLayerSendMicroseconds", work.groundLayerSendMicroseconds},
            {"groundLayerStraightTexels", work.groundLayerStraightTexels},
            {"groundLayerChunks", work.groundLayerChunks},
            {"groundLayerTexels", work.groundLayerTexels},
            {"groundLayerMarkChunks", work.groundLayerMarkChunks},
            {"groundLayerMarkTexels", work.groundLayerMarkTexels},
            {"lampShadowMicroseconds", work.lampShadowMicroseconds}};
        // The programs GLProgram linked, and the stages it compiled, that the
        // driver refused, by the names they were made under (E58): none
        // while it took them all.
        game["render"]["failedPrograms"] = GLProgram::FailedPrograms();
        // The textures each program GLProgram linked reads, by the same
        // names (E58). A link that succeeds does not say a stage is within
        // the driver's texture units, so this count is what a stage is held
        // to: samplerLimit, what this driver gives one (32 or more on
        // Windows, graphics-quality.md D2).
        nlohmann::json samplers = nlohmann::json::object();
        for (const GLProgram::SamplerCount& counted : GLProgram::SamplerCounts())
        {
            samplers[counted.debugLabel] = counted.samplers;
        }
        game["render"]["samplers"] = samplers;
        game["render"]["samplerLimit"] = GLProgram::SamplerLimit();
        // The programs the last process linked, compiled on a thread of
        // their own as this one started (GLProgram::BeginWarmUp):
        // how many, how many are still compiling (the world is not drawn
        // until none is), how many the driver refused, how many were made from
        // a kept binary, and how long it took.
        GLProgram::WarmUpState warmUp = GLProgram::ReadWarmUp();
        game["render"]["programWarmUp"] = {{"available", warmUp.isAvailable},
                                           {"programs", warmUp.programs},
                                           {"pending", warmUp.pending},
                                           {"refused", warmUp.failed},
                                           {"fromBinaries", warmUp.fromBinaries},
                                           {"seconds", warmUp.seconds}};
        // The objects drawn in their Animator's pose (skeletal-animation.md
        // M4): how many, by how many joints, how many skinned again this
        // frame and their vertices, and the CPU milliseconds of posing and of
        // handing the skinning to the GPU.
        game["render"]["animation"] = {{"posed", objects.posed},
                                       {"joints", objects.posedJoints},
                                       {"reaches", objects.reaches},
                                       {"writes", objects.writes},
                                       {"skinned", objects.skinned},
                                       {"skinnedVertices", objects.skinnedVertices},
                                       {"poseMilliseconds", objects.poseMilliseconds},
                                       {"skinMilliseconds", objects.skinMilliseconds}};

        const EditorCamera& camera = host->SceneViewCamera();
        game["sceneCamera"] = {{"focus", VectorJson(camera.FocusPoint())},
                               {"eye", VectorJson(camera.EyePosition())},
                               {"yawDegrees", camera.YawDegrees()},
                               {"pitchDegrees", camera.PitchDegrees()},
                               {"distance", camera.Distance()},
                               {"zoomPercentage", camera.ZoomPercentage()}};
        return game;
    });

#ifdef GHOST_AGENT_SERVER
    // What a raster frame may leave out, to measure what each part costs
    // (sands-engine.md E18). Only where the agent server is: a shipping
    // export never draws less than its picture.
    CommandSpec setRasterDebug;
    setRasterDebug.name = "set_raster_debug";
    setRasterDebug.description =
        "For measuring what a raster frame's parts cost (measure_render before and after): turn off `sunShadows` "
        "(the sun's shadow looked up; off, everything is lit, the cascades still drawn), `softShadows` (a physical sky's "
        "sun as a disk, percentage-closer soft shadows; off, the point sun's nine-tap filter), `shadowMapSize` (the "
        "texels across each of the sun's shadow maps, 1024 to 8192; 0, the engine's own, 4096), "
        "`aerialPerspective` (the air between the camera and what it sees), `haze` and `clouds` (a scene's haze over "
        "distance and its clouds, in the sky and their shadows), `decals` (the pictures painted on surfaces), `skyPaint` and `distanceTint` (a scene's painted "
        "sky and its tint over distance; off, the atmosphere's sky and the far world in its own colours), `air` "
        "(a scene's one air between the eye and what it sees, Sands E89; off, its haze and tint as before), `stars` "
        "(a sky's stars; off, none), `nightSky` (its Milky Way and its moon; off, neither), `bloom`, `heatShimmer` and `mirage` (the camera's bloom in a raster frame, the "
        "heat's shimmer and its mirage), `grain` (the camera's grain over the picture), `ink` (the camera's ink line round what stands), `shadeGrain` (the grain in a light ramp's shade), `skyGrain` (the grain in the sky) or `meshImages` (every material's "
        "texture, normal map and metal-roughness map; off, its colours alone), or what is drawn into the sun's "
        "cascades: `objectsCast`, `instancesCast`, `heightfieldsCast`, `shadowMeshes` (an object's shadow mesh in "
        "place of its own in the cascades and the lamps' maps; off, each casts the mesh it is drawn with), or `heightfieldsCastAsDrawn` (each cascade "
        "draws a heightfield at the levels the picture draws the ground it shadows; off, no finer than half its "
        "samples), or `heightfieldDetail` (a heightfield's detail and its levels finer than its samples; off, its "
        "samples alone), `heightfieldCubic` (its heights between the detail's samples by Catmull-Rom; off, bilinear), "
        "`heightfieldSpread` (its levels coarser than the detail read the detail's heights spread over their quads, "
        "so a wall across the grid is a slope and not a zigzag; off, each point its own sample), "
        "`terrainShadows` (a heightfield's shadow past the cascades, a dune's on the next and a far ridge's on "
        "the ground near by; off, the cascades alone), `dustShadows` (the shade dust casts on the ground, on what "
        "stands in it and on itself; off, none), `floorMirror` (what a polished floor mirrors of what stands round it; "
        "off, the sky alone), `screenWeather` (the mist, the drops and the sand a game lays on the screen itself; off, "
        "none), `contactShadows` (the shadow of what stands on or just "
        "over a surface, read a short way toward the sun through the frame's depth; off, none), `cullBackFaces` (a closed mesh's back faces left out; off, all drawn), "
        "`nearestFirst` (what is opaque drawn nearest first, so what is hidden is not lit; off, in the scene's order), "
        "`depthFirst` (how many of those, the nearest, have their depth laid down before any is lit, so a mesh's own "
        "hidden parts are not lit either, 0 to 4096; 0, none), `reversedDepth` (the picture's depth "
        "near at 1 and far at 0, finer far away; off, the GL's own), `uiAtWindowPixels` (a game's UI drawn at "
        "the window's own pixels when the picture is shown larger than it is drawn; off, made larger with it), `glassShine` (the bands of shine painted on glass, times this: 0 none, 1 as its files say), `cubeFill` (the fill taken from the world cube, the light from every way a face "
        "looks; off, the scene's own fill), `lampGlow` and `sunShafts` (the scene's own sun shafts, and the haze's light: each lamp's glow along the view, and the sun's thrown forward "
        "where its cascades say it reaches; off, none), `worldCube` (the ground, the objects and the sea round the camera drawn into that cube, a face a frame, so a "
        "reflection shows the world, under the horizon too; off, the sky alone), `skyCube` (a "
        "metal and a sky reflection reflect a physical sky as it stands all round; off, the fill's one colour), "
        "`ambientOcclusionSlices` and `ambientOcclusionSteps` (the slices the occlusion takes through a texel, 1 "
        "to 8, and its steps along each side of one, 2 to 12), `ambientOcclusionHalfSize` (it is worked out at half the "
        "target's size, as it was; off, a texel a pixel), `ambientOcclusionPower` (what it raises a point's "
        "open share to, 1 to 4: more is darker and narrower), `ambientOcclusionCut` (the least a point is crowded and "
        "darkened at all, 0 to 0.45: more, and a band is thinner), `ambientOcclusionReach` (the widest its radius is "
        "drawn, a share of the picture's height, 0.01 to 0.1), `ambientOcclusionLeastPixels` (the fewest texels "
        "of the screen a band is drawn across, 0 to 8: a narrower one fades; 0, any), `ambientOcclusionPerSample` "
        "(it is laid on a sample of the target at a time, each the occlusion of its own surface; off, a pixel's one "
        "value), `ambientOcclusionFirstLook` (it is worked out in full only where a rough first look found something; "
        "off, everywhere), `ambientOcclusionBetween` (the points weighed between each step and the one before, 0 to "
        "4), `ambientOcclusionAtTexels` (its steps read at texels' middles and not between), `ambientOcclusionBlur` "
        "(its blur; off, each texel's own estimate), `ambientOcclusionPattern` (the texels its pattern repeats over, 2 "
        "or 4) and `ambientOcclusionBias` (what its bias is times, 0 to 2), `ambientOcclusionSun` (the share of the "
        "sun's light the occlusion takes, 0 to 1; 0, the fill's alone, as it was), "
        "`heightfieldFine` (its fine window drawn, as nodes of their own and a ground layer on it cut by what of it "
        "stands, and near the camera read a pixel at a time, banked and in its own banks' shadow; off, from its detail, "
        "the window still kept and sent) with `heightfieldFineRepeats` (how many times those fine nodes are drawn, 1 "
        "to 64, to price them: the repeats pass no pixel) and `heightfieldFineMarch` (a pixel near a bank follows its "
        "view ray to the banked ground; off, two steps from where the mesh is, the mesh's own outline) "
        "or `heightfieldPixelNormals` (lit per pixel from the rises baked beside its detail; off, from its normal at "
        "the vertices) or `heightfieldSmoothNormals` (lit where it has no detail from a cubic spline through its "
        "samples in twos, a slope with no step of the samples' lattice in it; off, from the samples half a sample "
        "either way, a brink's light a line that steps with the lattice), or `floorHeldToPixel` (a ground layer's floor's relief and polish held to what a pixel can draw of a joint; off, each "
        "cut at a pixel's one reading, which flickers as the view moves), or `groundMarks` (a ground layer's marks; off, unmarked), or `groundLines` (a ground layer's lines and its outline; off, "
        "none), or `groundContours` (a ground layer's contour lines; off, none), or `groundProgram` (a heightfield "
        "drawn by a program of its own with what its scene leaves out compiled out; off, by the object program, the "
        "same picture), or `ambientOcclusion` (the "
        "scene's ambient occlusion; off, none), or `skinning` (an Animator's pose skinned and drawn; off, every rigged "
        "mesh in its rest pose), or `textureCompression` (a mesh's own maps block compressed as they load, a colour map BC1 or BC3, a metal-roughness map and a normal map BC5; off, every texture loaded from then on RGBA8, one already in kept as it is until the project is opened again); and on again. Each is optional; everything on is the picture a game ships. "
        "`checkSkinning` on reads the next pose skinned back from the GPU, logs its largest difference from the "
        "CPU's skin of it (read_log, \"[SkinningPass]\") and turns itself off. "
        "`wireframe` on draws every opaque mesh as its triangles' edges, lit as it is, to see what a surface is drawn "
        "in (a heightfield's levels, a model's faces). "
        "`ambientOcclusionOnly` on draws the picture as that occlusion alone, white where nothing crowds a point, to "
        "see what it does. `mirageAlone` on draws the ground a scene's mirage reads as its parts: red the share "
        "mirrored, green how flat the ground reads for it (1 flat, 0 a slope that faces the view), blue how much of "
        "what is mirrored there is farther than the ground. `materialView` draws each surface as one of its material's "
        "numbers, unlit, in the screen's own colours: `metallic`, `roughness`, `transmission` or `coat` in eleven "
        "steps, a step a tenth (0 black, 0.1 purple, 0.2 blue, 0.3 sky, 0.4 teal, 0.5 green, 0.6 lime, 0.7 yellow, "
        "0.8 orange, 0.9 red, 1 white), or `channels` (red the metallic, green the roughness, blue the coat), the "
        "occlusion, contact shadows, bloom, shimmer, mirage, grain and ink left out meanwhile; `off` the picture. "
        "Not saved. Answers what is on.";
    setRasterDebug.category = "state";
    setRasterDebug.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"sunShadows", {{"type", "boolean"}}},
          {"softShadows", {{"type", "boolean"}}},
          {"shadowMapSize", {{"type", "integer"}, {"minimum", 0}, {"maximum", 8192}}},
          {"aerialPerspective", {{"type", "boolean"}}},
          {"haze", {{"type", "boolean"}}},
          {"clouds", {{"type", "boolean"}}},
          {"decals", {{"type", "boolean"}}},
          {"skyPaint", {{"type", "boolean"}}},
          {"distanceTint", {{"type", "boolean"}}},
          {"air", {{"type", "boolean"}}},
          {"mist", {{"type", "boolean"}}},
          {"stars", {{"type", "boolean"}}},
          {"nightSky", {{"type", "boolean"}}},
          {"bloom", {{"type", "boolean"}}},
          {"heatShimmer", {{"type", "boolean"}}},
          {"grain", {{"type", "boolean"}}},
          {"ink", {{"type", "boolean"}}},
          {"shadeGrain", {{"type", "boolean"}}},
          {"skyGrain", {{"type", "boolean"}}},
          {"mirage", {{"type", "boolean"}}},
          {"mirageAlone", {{"type", "boolean"}}},
          {"meshImages", {{"type", "boolean"}}},
          {"objectsCast", {{"type", "boolean"}}},
          {"instancesCast", {{"type", "boolean"}}},
          {"shadowMeshes", {{"type", "boolean"}}},
          {"heightfieldsCast", {{"type", "boolean"}}},
          {"heightfieldsCastAsDrawn", {{"type", "boolean"}}},
          {"heightfieldDetail", {{"type", "boolean"}}},
          {"heightfieldCubic", {{"type", "boolean"}}},
          {"heightfieldSpread", {{"type", "boolean"}}},
          {"terrainShadows", {{"type", "boolean"}}},
          {"dustShadows", {{"type", "boolean"}}},
          {"contactShadows", {{"type", "boolean"}}},
          {"floorMirror", {{"type", "boolean"}}},
          {"screenWeather", {{"type", "boolean"}}},
          {"skyCube", {{"type", "boolean"}}},
          {"worldCube", {{"type", "boolean"}}},
          {"cubeFill", {{"type", "boolean"}}},
          {"glassShine", {{"type", "number"}}},
          {"lampGlow", {{"type", "boolean"}}},
          {"sunShafts", {{"type", "boolean"}}},
          {"cullBackFaces", {{"type", "boolean"}}},
          {"nearestFirst", {{"type", "boolean"}}},
          {"depthFirst", {{"type", "integer"}, {"minimum", 0}, {"maximum", 4096}}},
          {"reversedDepth", {{"type", "boolean"}}},
          {"uiAtWindowPixels", {{"type", "boolean"}}},
          {"ambientOcclusionSun", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
          {"ambientOcclusionSlices", {{"type", "integer"}, {"minimum", 1}, {"maximum", 8}}},
          {"ambientOcclusionSteps", {{"type", "integer"}, {"minimum", 2}, {"maximum", 12}}},
          {"ambientOcclusionPower", {{"type", "number"}, {"minimum", 1}, {"maximum", 4}}},
          {"ambientOcclusionCut", {{"type", "number"}, {"minimum", 0}, {"maximum", 0.45}}},
          {"ambientOcclusionAtTexels", {{"type", "boolean"}}},
          {"ambientOcclusionBlur", {{"type", "boolean"}}},
          {"ambientOcclusionPattern", {{"type", "integer"}, {"enum", {2, 4}}}},
          {"ambientOcclusionLeastPixels", {{"type", "number"}, {"minimum", 0}, {"maximum", 8}}},
          {"ambientOcclusionPerSample", {{"type", "boolean"}}},
          {"ambientOcclusionBias", {{"type", "number"}, {"minimum", 0}, {"maximum", 2}}},
          {"ambientOcclusionBetween", {{"type", "integer"}, {"minimum", 0}, {"maximum", 4}}},
          {"ambientOcclusionFirstLook", {{"type", "boolean"}}},
          {"ambientOcclusionHalfSize", {{"type", "boolean"}}},
          {"ambientOcclusionReach", {{"type", "number"}, {"minimum", 0.01}, {"maximum", 0.1}}},
          {"heightfieldFine", {{"type", "boolean"}}},
          {"heightfieldFineRepeats",
           {{"type", "integer"},
            {"minimum", 1},
            {"maximum", RasterDebugSettings::MostHeightfieldFineRepeats}}},
          {"heightfieldFineMarch", {{"type", "boolean"}}},
          {"heightfieldPixelNormals", {{"type", "boolean"}}},
          {"heightfieldSmoothNormals", {{"type", "boolean"}}},
          {"floorHeldToPixel", {{"type", "boolean"}}},
          {"wireframe", {{"type", "boolean"}}},
          {"groundMarks", {{"type", "boolean"}}},
          {"groundLines", {{"type", "boolean"}}},
          {"groundContours", {{"type", "boolean"}}},
          {"groundProgram", {{"type", "boolean"}}},
          {"ambientOcclusion", {{"type", "boolean"}}},
          {"ambientOcclusionOnly", {{"type", "boolean"}}},
          {"skinning", {{"type", "boolean"}}},
          {"checkSkinning", {{"type", "boolean"}}},
          {"textureCompression", {{"type", "boolean"}}},
          {"materialView",
           {{"type", "string"},
            {"enum", {"off", "metallic", "roughness", "transmission", "coat", "channels"}}}}}}};
    registry->Register(setRasterDebug, [](const nlohmann::json& args, CommandReply reply)
    {
        RasterDebugSettings& debug = RasterDebug();
        debug.sunShadows = args.value("sunShadows", debug.sunShadows);
        debug.softShadows = args.value("softShadows", debug.softShadows);
        debug.shadowMapSize = args.value("shadowMapSize", debug.shadowMapSize);
        debug.shadowMapSize = (debug.shadowMapSize <= 0) ? 0 : std::clamp(debug.shadowMapSize, 1024, 8192);
        debug.aerialPerspective = args.value("aerialPerspective", debug.aerialPerspective);
        debug.haze = args.value("haze", debug.haze);
        debug.clouds = args.value("clouds", debug.clouds);
        debug.decals = args.value("decals", debug.decals);
        debug.skyPaint = args.value("skyPaint", debug.skyPaint);
        debug.distanceTint = args.value("distanceTint", debug.distanceTint);
        debug.air = args.value("air", debug.air);
        debug.mist = args.value("mist", debug.mist);
        debug.stars = args.value("stars", debug.stars);
        debug.nightSky = args.value("nightSky", debug.nightSky);
        debug.bloom = args.value("bloom", debug.bloom);
        debug.heatShimmer = args.value("heatShimmer", debug.heatShimmer);
        debug.grain = args.value("grain", debug.grain);
        debug.ink = args.value("ink", debug.ink);
        debug.shadeGrain = args.value("shadeGrain", debug.shadeGrain);
        debug.skyGrain = args.value("skyGrain", debug.skyGrain);
        debug.mirage = args.value("mirage", debug.mirage);
        debug.mirageAlone = args.value("mirageAlone", debug.mirageAlone);
        debug.meshImages = args.value("meshImages", debug.meshImages);
        debug.objectsCast = args.value("objectsCast", debug.objectsCast);
        debug.instancesCast = args.value("instancesCast", debug.instancesCast);
        debug.shadowMeshes = args.value("shadowMeshes", debug.shadowMeshes);
        debug.heightfieldsCast = args.value("heightfieldsCast", debug.heightfieldsCast);
        debug.heightfieldsCastAsDrawn = args.value("heightfieldsCastAsDrawn", debug.heightfieldsCastAsDrawn);
        debug.heightfieldDetail = args.value("heightfieldDetail", debug.heightfieldDetail);
        debug.heightfieldCubic = args.value("heightfieldCubic", debug.heightfieldCubic);
        debug.heightfieldSpread = args.value("heightfieldSpread", debug.heightfieldSpread);
        debug.terrainShadows = args.value("terrainShadows", debug.terrainShadows);
        debug.dustShadows = args.value("dustShadows", debug.dustShadows);
        debug.contactShadows = args.value("contactShadows", debug.contactShadows);
        debug.floorMirror = args.value("floorMirror", debug.floorMirror);
        debug.screenWeather = args.value("screenWeather", debug.screenWeather);
        debug.skyCube = args.value("skyCube", debug.skyCube);
        debug.worldCube = args.value("worldCube", debug.worldCube);
        debug.cubeFill = args.value("cubeFill", debug.cubeFill);
        debug.glassShine = args.value("glassShine", debug.glassShine);
        debug.lampGlow = args.value("lampGlow", debug.lampGlow);
        debug.sunShafts = args.value("sunShafts", debug.sunShafts);
        debug.cullBackFaces = args.value("cullBackFaces", debug.cullBackFaces);
        debug.nearestFirst = args.value("nearestFirst", debug.nearestFirst);
        debug.depthFirst = std::clamp(args.value("depthFirst", debug.depthFirst), 0, 4096);
        debug.reversedDepth = args.value("reversedDepth", debug.reversedDepth);
        debug.uiAtWindowPixels = args.value("uiAtWindowPixels", debug.uiAtWindowPixels);
        debug.ambientOcclusionSun = std::clamp(args.value("ambientOcclusionSun", debug.ambientOcclusionSun), 0.0f, 1.0f);
        debug.ambientOcclusionSlices =
            std::clamp(args.value("ambientOcclusionSlices", debug.ambientOcclusionSlices), 1, 8);
        debug.ambientOcclusionSteps = std::clamp(args.value("ambientOcclusionSteps", debug.ambientOcclusionSteps), 2, 12);
        debug.ambientOcclusionHalfSize = args.value("ambientOcclusionHalfSize", debug.ambientOcclusionHalfSize);
        debug.ambientOcclusionCut = std::clamp(args.value("ambientOcclusionCut", debug.ambientOcclusionCut), 0.0f, 0.45f);
        debug.ambientOcclusionAtTexels = args.value("ambientOcclusionAtTexels", debug.ambientOcclusionAtTexels);
        debug.ambientOcclusionBlur = args.value("ambientOcclusionBlur", debug.ambientOcclusionBlur);
        debug.ambientOcclusionPattern = (args.value("ambientOcclusionPattern", debug.ambientOcclusionPattern) == 2) ? 2 : 4;
        debug.ambientOcclusionLeastPixels =
            std::clamp(args.value("ambientOcclusionLeastPixels", debug.ambientOcclusionLeastPixels), 0.0f, 8.0f);
        debug.ambientOcclusionPerSample = args.value("ambientOcclusionPerSample", debug.ambientOcclusionPerSample);
        debug.ambientOcclusionBias = std::clamp(args.value("ambientOcclusionBias", debug.ambientOcclusionBias), 0.0f, 2.0f);
        debug.ambientOcclusionBetween = std::clamp(args.value("ambientOcclusionBetween", debug.ambientOcclusionBetween), 0, 4);
        debug.ambientOcclusionFirstLook = args.value("ambientOcclusionFirstLook", debug.ambientOcclusionFirstLook);
        debug.ambientOcclusionPower =
            std::clamp(args.value("ambientOcclusionPower", debug.ambientOcclusionPower), 1.0f, 4.0f);
        debug.ambientOcclusionReach = std::clamp(args.value("ambientOcclusionReach", debug.ambientOcclusionReach), 0.01f, 0.1f);
        debug.heightfieldFine = args.value("heightfieldFine", debug.heightfieldFine);
        // Held to what the renderer draws, so the answer says what is drawn.
        debug.heightfieldFineRepeats = std::clamp(args.value("heightfieldFineRepeats", debug.heightfieldFineRepeats),
                                                  1, RasterDebugSettings::MostHeightfieldFineRepeats);
        debug.heightfieldFineMarch = args.value("heightfieldFineMarch", debug.heightfieldFineMarch);
        debug.heightfieldPixelNormals = args.value("heightfieldPixelNormals", debug.heightfieldPixelNormals);
        debug.heightfieldSmoothNormals = args.value("heightfieldSmoothNormals", debug.heightfieldSmoothNormals);
        debug.floorHeldToPixel = args.value("floorHeldToPixel", debug.floorHeldToPixel);
        debug.wireframe = args.value("wireframe", debug.wireframe);
        debug.groundMarks = args.value("groundMarks", debug.groundMarks);
        debug.groundLines = args.value("groundLines", debug.groundLines);
        debug.groundContours = args.value("groundContours", debug.groundContours);
        debug.groundProgram = args.value("groundProgram", debug.groundProgram);
        debug.ambientOcclusion = args.value("ambientOcclusion", debug.ambientOcclusion);
        debug.ambientOcclusionOnly = args.value("ambientOcclusionOnly", debug.ambientOcclusionOnly);
        debug.skinning = args.value("skinning", debug.skinning);
        debug.checkSkinning = args.value("checkSkinning", debug.checkSkinning);
        debug.textureCompression = args.value("textureCompression", debug.textureCompression);
        static const char* const materialViewNames[] = {"off", "metallic", "roughness", "transmission", "coat",
                                                        "channels"};
        if (args.contains("materialView") && args["materialView"].is_string())
        {
            const std::string asked = args["materialView"].get<std::string>();
            int found = -1;
            for (int index = 0; index <= RasterDebugSettings::MaterialViewChannels; ++index)
            {
                if (asked == materialViewNames[index])
                {
                    found = index;
                }
            }
            if (found < 0)
            {
                reply.Fail("materialView is one of off, metallic, roughness, transmission, coat or channels.");
                return;
            }
            debug.materialView = found;
        }
        reply.Succeed("The raster frame is drawn so.", {{"sunShadows", debug.sunShadows},
                                                        {"softShadows", debug.softShadows},
                                                        {"shadowMapSize", debug.shadowMapSize},
                                                        {"aerialPerspective", debug.aerialPerspective},
                                                        {"haze", debug.haze},
                                                        {"clouds", debug.clouds},
                                                        {"decals", debug.decals},
                                                        {"skyPaint", debug.skyPaint},
                                                        {"distanceTint", debug.distanceTint},
                                                        {"air", debug.air},
                                                        {"mist", debug.mist},
                                                        {"stars", debug.stars},
                                                        {"nightSky", debug.nightSky},
                                                        {"bloom", debug.bloom},
                                                        {"heatShimmer", debug.heatShimmer},
                                                        {"grain", debug.grain},
                                                        {"ink", debug.ink},
                                                        {"shadeGrain", debug.shadeGrain},
                                                        {"skyGrain", debug.skyGrain},
                                                        {"mirage", debug.mirage},
                                                        {"mirageAlone", debug.mirageAlone},
                                                        {"meshImages", debug.meshImages},
                                                        {"objectsCast", debug.objectsCast},
                                                        {"instancesCast", debug.instancesCast},
                                                        {"shadowMeshes", debug.shadowMeshes},
                                                        {"heightfieldsCast", debug.heightfieldsCast},
                                                        {"heightfieldsCastAsDrawn", debug.heightfieldsCastAsDrawn},
                                                        {"heightfieldDetail", debug.heightfieldDetail},
                                                        {"heightfieldCubic", debug.heightfieldCubic},
                                                        {"heightfieldSpread", debug.heightfieldSpread},
                                                        {"terrainShadows", debug.terrainShadows},
                                                        {"dustShadows", debug.dustShadows},
                                                        {"contactShadows", debug.contactShadows},
                                                        {"floorMirror", debug.floorMirror},
                                                        {"screenWeather", debug.screenWeather},
                                                        {"skyCube", debug.skyCube},
                                                        {"worldCube", debug.worldCube},
                                                        {"cubeFill", debug.cubeFill},
                                                        {"glassShine", debug.glassShine},
                                                        {"lampGlow", debug.lampGlow},
                                                        {"sunShafts", debug.sunShafts},
                                                        {"cullBackFaces", debug.cullBackFaces},
                                                        {"nearestFirst", debug.nearestFirst},
                                                        {"depthFirst", debug.depthFirst},
                                                        {"reversedDepth", debug.reversedDepth},
                                                        {"uiAtWindowPixels", debug.uiAtWindowPixels},
                                                        {"ambientOcclusionSun", debug.ambientOcclusionSun},
                                                        {"ambientOcclusionSlices", debug.ambientOcclusionSlices},
                                                        {"ambientOcclusionSteps", debug.ambientOcclusionSteps},
                                                        {"ambientOcclusionPower", debug.ambientOcclusionPower},
                                                        {"ambientOcclusionCut", debug.ambientOcclusionCut},
                                                        {"ambientOcclusionAtTexels", debug.ambientOcclusionAtTexels},
                                                        {"ambientOcclusionBlur", debug.ambientOcclusionBlur},
                                                        {"ambientOcclusionPattern", debug.ambientOcclusionPattern},
                                                        {"ambientOcclusionLeastPixels", debug.ambientOcclusionLeastPixels},
                                                        {"ambientOcclusionPerSample", debug.ambientOcclusionPerSample},
                                                        {"ambientOcclusionBias", debug.ambientOcclusionBias},
                                                        {"ambientOcclusionBetween", debug.ambientOcclusionBetween},
                                                        {"ambientOcclusionFirstLook", debug.ambientOcclusionFirstLook},
                                                        {"ambientOcclusionHalfSize", debug.ambientOcclusionHalfSize},
                                                        {"ambientOcclusionReach", debug.ambientOcclusionReach},
                                                        {"heightfieldFine", debug.heightfieldFine},
                                                        {"heightfieldFineRepeats", debug.heightfieldFineRepeats},
                                                        {"heightfieldFineMarch", debug.heightfieldFineMarch},
                                                        {"heightfieldPixelNormals", debug.heightfieldPixelNormals},
                                                        {"heightfieldSmoothNormals", debug.heightfieldSmoothNormals},
                                                        {"floorHeldToPixel", debug.floorHeldToPixel},
                                                        {"wireframe", debug.wireframe},
                                                        {"groundMarks", debug.groundMarks},
                                                        {"groundLines", debug.groundLines},
                                                        {"groundContours", debug.groundContours},
                                                        {"groundProgram", debug.groundProgram},
                                                        {"ambientOcclusion", debug.ambientOcclusion},
                                                        {"ambientOcclusionOnly", debug.ambientOcclusionOnly},
                                                        {"skinning", debug.skinning},
                                                        {"textureCompression", debug.textureCompression},
                                                        {"materialView", materialViewNames[debug.materialView]}});
    });
#endif
}

std::vector<std::string> RegisterGameCommands(GameHost& gameHost)
{
    std::vector<std::string> registeredNames;
    IGame* game = gameHost.ActiveGame();
    if (game == nullptr)
    {
        return registeredNames;
    }

    std::vector<GameCommand> gameCommands;
    game->ListCommands(gameCommands);

    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    GameHost* host = &gameHost;
    for (const GameCommand& gameCommand : gameCommands)
    {
        nlohmann::json inputSchema;
        std::string problem = GameCommandProblem(gameCommand, inputSchema);
        std::string registeredName = "game_" + gameCommand.name;
        if (problem.empty()
            && std::find(registeredNames.begin(), registeredNames.end(), registeredName) != registeredNames.end())
        {
            problem = "the game lists it twice";
        }
        if (!problem.empty())
        {
            LogService::Log("[GameHost] The game's command \"" + gameCommand.name + "\" was left out: " + problem
                            + ".");
            continue;
        }

        CommandSpec spec;
        spec.name = registeredName;
        spec.description = gameCommand.description;
        spec.category = "game";
        spec.inputSchema = inputSchema;
        spec.readsOnly = gameCommand.readsOnly;
        std::string gameCommandName = gameCommand.name;
        registry->Register(spec, [host, gameCommandName](const nlohmann::json& args, CommandReply reply)
        {
            RunGameCommand(*host, gameCommandName, args, reply);
        });
        registeredNames.push_back(registeredName);
    }

    if (!registeredNames.empty())
    {
        std::string namesLine;
        for (const std::string& name : registeredNames)
        {
            namesLine += (namesLine.empty() ? "" : ", ") + name;
        }
        LogService::Log("[GameHost] The game's commands: " + namesLine);
    }
    return registeredNames;
}

void UnregisterGameCommands(const std::vector<std::string>& registeredNames)
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    for (const std::string& name : registeredNames)
    {
        registry->Unregister(name);
    }
}
