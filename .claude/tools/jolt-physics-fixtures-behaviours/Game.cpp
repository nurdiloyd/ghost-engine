// The fixtures project's game (jolt-physics-fixtures.py): the engine's world,
// and a heightfield for the object named "Dunes" when a scene has one, since a
// heightfield is a game's to make. 129 samples a side, half a metre apart,
// round the origin (513 when the scene also has an object named "Big"):
// rolling dunes, or level at 2 m when it has one named "Flat". With an object
// named "Pit", the ground within 3 m of the origin is lowered by 1.5 m at the
// 120th step of Play.
//
// And what a game's own C++ asks of the bodies (sands-engine.md E94 to E97),
// as commands the script runs: ground tiles of heights worked out here
// (game_tile_add, game_tile_lower, game_tile_remove, game_tile_costs,
// game_tile_churn), the bodies held (game_hold), a body by its handle
// (game_place, game_impulse, game_push, game_body, game_wake, game_sleep,
// game_kinematic), the questions (game_cast, game_overlap) and the touches a
// frame's steps began (game_touches).
//
// And a vehicle by its chassis' handle (E99 to E102): driven (game_drive),
// its wheels' grip scaled (game_grip), read with what it did since it was
// last read (game_vehicle: the path it went, its fastest, the fewest of its
// wheels that touched, the most it leaned, the most its height changed in a
// step), and a body struck at a point or spun (game_kick, game_spin).
#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#endif

#include "Contexts/Game/Heightfield.h"
#include "Contexts/Game/SceneGame.h"
#include "Contexts/Game/SceneService.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class Game : public SceneGame
{
public:
    void Update(float deltaTime, const GameFrame& frame) override
    {
        bool hasDunes = Scene().IsAlive(Scene().FindObject("Dunes"));
        if (hasDunes && dunes == nullptr)
        {
            MakeDunes();
        }
        if (dunes != nullptr && frame.isPlaying && Scene().IsAlive(Scene().FindObject("Pit")))
        {
            ++steps;
            if (steps == 120)
            {
                DigPit();
            }
        }
        if (frame.isPlaying)
        {
            ++frames;
            // A push is given again every frame it lasts, before the steps.
            for (Push& push : pushes)
            {
                if (push.framesLeft <= 0)
                {
                    continue;
                }
                --push.framesLeft;
                Scene().AddForce(push.object, push.force);
                Scene().AddTorque(push.object, push.torque);
            }
        }
        SceneGame::Update(deltaTime, frame);
        if (frame.isPlaying)
        {
            Watch();
            for (const BodyTouch& touch : Scene().TouchesBegun())
            {
                nlohmann::json told;
                told["frame"] = frames;
                told["first"] = Scene().NameOf(touch.first);
                told["second"] = touch.tile.IsNull() ? Scene().NameOf(touch.second) : TileName(touch.tile);
                told["point"] = {touch.point.x, touch.point.y, touch.point.z};
                told["normal"] = {touch.normal.x, touch.normal.y, touch.normal.z};
                told["speed"] = touch.speed;
                told["isTrigger"] = touch.isTrigger;
                touches.push_back(told);
            }
        }
    }

    void ListCommands(std::vector<GameCommand>& outCommands) const override
    {
        auto add = [&outCommands](const char* name, const char* description, const char* properties, bool readsOnly)
        {
            GameCommand command;
            command.name = name;
            command.description = description;
            command.inputSchemaJson = std::string("{\"type\":\"object\",\"properties\":{") + properties + "}}";
            command.readsOnly = readsOnly;
            outCommands.push_back(command);
        };
        const char* number = "{\"type\":\"number\"}";
        const char* vector = "{\"type\":\"array\",\"items\":{\"type\":\"number\"}}";
        std::string tile = std::string("\"originX\":") + number + ",\"originZ\":" + number + ",\"samples\":" + number +
                           ",\"metres\":" + number + ",\"lowest\":" + number + ",\"range\":" + number +
                           ",\"shape\":{\"type\":\"string\"},\"height\":" + number + ",\"slopeX\":" + number +
                           ",\"slopeZ\":" + number + ",\"centreX\":" + number + ",\"centreZ\":" + number +
                           ",\"curvature\":" + number + ",\"friction\":" + number + ",\"layer\":{\"type\":\"string\"}";
        std::string object = "\"object\":{\"type\":\"string\"}";
        add("tile_add", "Fixtures: a ground tile of heights worked out from the world's x and z (shape plane, bowl or "
                        "dunes), handed to the physics world; answers its number.",
            tile.c_str(), false);
        add("tile_lower", "Fixtures: a rectangle of a tile's samples lowered by metres and written again.",
            (std::string("\"tile\":") + number + ",\"minX\":" + number + ",\"minZ\":" + number + ",\"maxX\":" +
             number + ",\"maxZ\":" + number + ",\"metres\":" + number).c_str(),
            false);
        add("tile_remove", "Fixtures: a tile let go.", (std::string("\"tile\":") + number).c_str(), false);
        add("tile_costs", "Fixtures: a tile made, written whole, written by a 10 by 10 rectangle and let go, each "
                          "`rounds` times, in microseconds.",
            (tile + ",\"rounds\":" + number).c_str(), false);
        add("tile_churn", "Fixtures: `tiles` tiles made and let go `rounds` times, with the process's memory before, "
                          "after the first round and after the last.",
            (tile + ",\"tiles\":" + number + ",\"rounds\":" + number).c_str(), false);
        add("hold", "Fixtures: the bodies held, or let go.", "\"held\":{\"type\":\"boolean\"}", false);
        add("place", "Fixtures: a body put somewhere with its velocities (SceneService::PlaceBody).",
            (object + ",\"position\":" + vector + ",\"rotation\":" + vector + ",\"velocity\":" + vector +
             ",\"angularVelocity\":" + vector).c_str(),
            false);
        add("impulse", "Fixtures: an impulse on a body.", (object + ",\"impulse\":" + vector).c_str(), false);
        add("push", "Fixtures: a force and a torque on a body, given again each of `frames` frames.",
            (object + ",\"force\":" + vector + ",\"torque\":" + vector + ",\"frames\":" + number).c_str(), false);
        add("body", "Fixtures: a body as the world has it (SceneService::ReadBody), and its object's Transform.",
            object.c_str(), true);
        add("wake", "Fixtures: a body woken.", object.c_str(), false);
        add("sleep", "Fixtures: a body put to sleep.", object.c_str(), false);
        add("kinematic", "Fixtures: a body made kinematic, or dynamic again.",
            (object + ",\"kinematic\":{\"type\":\"boolean\"}").c_str(), false);
        add("cast", "Fixtures: a ray, a ball or a box cast (kind), answered by handle: the object's name or the "
                    "tile's number, the distance, the point and the normal.",
            (std::string("\"kind\":{\"type\":\"string\"},\"origin\":") + vector + ",\"direction\":" + vector +
             ",\"maxDistance\":" + number + ",\"radius\":" + number + ",\"halfExtents\":" + vector +
             ",\"layer\":{\"type\":\"string\"},\"ignore\":{\"type\":\"string\"}").c_str(),
            true);
        add("overlap", "Fixtures: what a ball (radius) or a box (halfExtents) overlaps, answered by handle.",
            (std::string("\"center\":") + vector + ",\"radius\":" + number + ",\"halfExtents\":" + vector +
             ",\"layer\":{\"type\":\"string\"},\"ignore\":{\"type\":\"string\"}").c_str(),
            true);
        add("touches", "Fixtures: the touches the frames' steps began since the last call, and the frames the game "
                       "has played.",
            "", false);
        add("drive", "Fixtures: a vehicle's pedal, steering, brake and hand brake, by its chassis' handle, held until "
                     "written again.",
            (object + ",\"throttle\":" + number + ",\"steering\":" + number + ",\"brake\":" + number +
             ",\"handbrake\":{\"type\":\"boolean\"}").c_str(),
            false);
        add("grip", "Fixtures: the scale on the grip of a wheel (object: a wheel) or of every wheel of a vehicle "
                    "(object: its chassis), along and across.",
            (object + ",\"along\":" + number + ",\"across\":" + number).c_str(), false);
        add("vehicle", "Fixtures: a vehicle as the last step left it (SceneService::ReadVehicle) with its body, and "
                       "what it did since this was last asked with `reset`: the metres it went, its fastest, the "
                       "fewest of its wheels that touched, the most it leaned and the most its height changed in a "
                       "step.",
            (object + ",\"reset\":{\"type\":\"boolean\"}").c_str(), false);
        add("kick", "Fixtures: an impulse at a point of the world on a body (AddImpulseAt).",
            (object + ",\"impulse\":" + vector + ",\"point\":" + vector).c_str(), false);
        add("spin", "Fixtures: an angular impulse on a body (AddAngularImpulse).",
            (object + ",\"impulse\":" + vector).c_str(), false);
    }

    bool RunCommand(const std::string& name, const std::string& argumentsJson, std::string& outMessage,
                    std::string& outDataJson) override
    {
        nlohmann::json arguments = nlohmann::json::parse(argumentsJson, nullptr, false);
        if (arguments.is_discarded() || !arguments.is_object())
        {
            arguments = nlohmann::json::object();
        }
        nlohmann::json data = nlohmann::json::object();
        bool isDone = Run(name, arguments, outMessage, data);
        outDataJson = data.dump();
        return isDone;
    }

protected:
    // Every tile is the old world's after a load or a Stop.
    void OnAuthoredSceneChanged() override
    {
        tiles.clear();
        pushes.clear();
        touches.clear();
        watched = Watched();
    }

private:
    struct Tile
    {
        GroundTileHandle handle;
        GroundTileSpec spec;
        std::vector<std::uint16_t> grid;
    };

    // What a vehicle did since it was last read with `reset`.
    struct Watched
    {
        SceneObjectHandle object;
        bool hasLast = false;
        glm::vec3 last = glm::vec3(0.0f);
        double metres = 0.0;
        float fastest = 0.0f;
        int fewestTouching = 99;
        float mostLeanDegrees = 0.0f;
        float mostHeightChange = 0.0f;
        long long framesWatched = 0;
    };

    void Watch()
    {
        BodyReading body;
        VehicleReading vehicle;
        if (!Scene().IsAlive(watched.object) || !Scene().ReadBody(watched.object, body) ||
            !Scene().ReadVehicle(watched.object, vehicle))
        {
            return;
        }
        if (watched.hasLast)
        {
            watched.metres += glm::length(body.position - watched.last);
            watched.mostHeightChange = std::max(watched.mostHeightChange, std::abs(body.position.y - watched.last.y));
        }
        watched.hasLast = true;
        watched.last = body.position;
        watched.fastest = std::max(watched.fastest, glm::length(body.velocity));
        int touching = 0;
        for (const WheelReading& wheel : vehicle.wheels)
        {
            touching += wheel.isTouching ? 1 : 0;
        }
        watched.fewestTouching = std::min(watched.fewestTouching, touching);
        glm::vec3 up = body.rotation * glm::vec3(0.0f, 1.0f, 0.0f);
        watched.mostLeanDegrees = std::max(
            watched.mostLeanDegrees, glm::degrees(std::acos(std::min(std::max(up.y, -1.0f), 1.0f))));
        ++watched.framesWatched;
    }

    struct Push
    {
        SceneObjectHandle object;
        glm::vec3 force = glm::vec3(0.0f);
        glm::vec3 torque = glm::vec3(0.0f);
        int framesLeft = 0;
    };

    static glm::vec3 VectorOf(const nlohmann::json& arguments, const char* key, const glm::vec3& otherwise)
    {
        if (!arguments.contains(key) || !arguments[key].is_array() || arguments[key].size() != 3)
        {
            return otherwise;
        }
        return glm::vec3(arguments[key][0].get<float>(), arguments[key][1].get<float>(), arguments[key][2].get<float>());
    }

    static double MicrosecondsSince(std::chrono::steady_clock::time_point from)
    {
        return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count();
    }

    static double Median(std::vector<double> samples)
    {
        if (samples.empty())
        {
            return 0.0;
        }
        std::sort(samples.begin(), samples.end());
        return samples[samples.size() / 2];
    }

    // The process's private bytes, 0 where this is not asked of Windows.
    static double PrivateBytes()
    {
#if defined(_WIN32)
        PROCESS_MEMORY_COUNTERS_EX counters;
        counters.cb = sizeof(counters);
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                    sizeof(counters)))
        {
            return static_cast<double>(counters.PrivateUsage);
        }
#endif
        return 0.0;
    }

    std::string TileName(GroundTileHandle handle) const
    {
        for (std::size_t index = 0; index < tiles.size(); ++index)
        {
            if (tiles[index].handle.tile == handle.tile && tiles[index].handle.world == handle.world)
            {
                return "tile:" + std::to_string(index);
            }
        }
        return "tile:?";
    }

    // A tile's spec and its grid from a command's arguments: heights from
    // the world's x and z, so two tiles side by side agree on the row they
    // share. `plane` is height + slopeX x + slopeZ z; `bowl` rises from
    // height at (centreX, centreZ) by curvature r^2 / 2; `dunes` is the
    // heightfield's dunes above.
    static void DescribeTile(const nlohmann::json& arguments, GroundTileSpec& outSpec, std::vector<std::uint16_t>& outGrid)
    {
        int side = arguments.value("samples", 33);
        outSpec.samplesX = side;
        outSpec.samplesZ = side;
        outSpec.sampleMetres = arguments.value("metres", 0.5f);
        outSpec.originX = arguments.value("originX", 0.0f);
        outSpec.originZ = arguments.value("originZ", 0.0f);
        outSpec.lowest = arguments.value("lowest", 0.0f);
        outSpec.range = arguments.value("range", 10.0f);
        outSpec.friction = arguments.value("friction", 0.5f);
        outSpec.layer = arguments.value("layer", std::string());

        std::string shape = arguments.value("shape", std::string("plane"));
        float height = arguments.value("height", 2.0f);
        float slopeX = arguments.value("slopeX", 0.0f);
        float slopeZ = arguments.value("slopeZ", 0.0f);
        float centreX = arguments.value("centreX", 0.0f);
        float centreZ = arguments.value("centreZ", 0.0f);
        float curvature = arguments.value("curvature", 0.05f);
        outGrid.assign(static_cast<std::size_t>(side) * static_cast<std::size_t>(side), 0);
        for (int z = 0; z < side; ++z)
        {
            for (int x = 0; x < side; ++x)
            {
                double worldX = static_cast<double>(outSpec.originX) +
                                static_cast<double>(outSpec.sampleMetres) * static_cast<double>(x);
                double worldZ = static_cast<double>(outSpec.originZ) +
                                static_cast<double>(outSpec.sampleMetres) * static_cast<double>(z);
                double metres = height + slopeX * worldX + slopeZ * worldZ;
                if (shape == "bowl")
                {
                    double acrossX = worldX - centreX;
                    double acrossZ = worldZ - centreZ;
                    metres = height + 0.5 * curvature * (acrossX * acrossX + acrossZ * acrossZ);
                }
                else if (shape == "dunes")
                {
                    metres = 3.0 + 1.5 * std::sin(0.35 * worldX) * std::cos(0.3 * worldZ);
                }
                double share = std::min(std::max((metres - outSpec.lowest) / outSpec.range, 0.0), 1.0);
                outGrid[static_cast<std::size_t>(z) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)] =
                    static_cast<std::uint16_t>(std::lround(share * 65535.0));
            }
        }
    }

    void DescribeHit(const BodyHit& hit, nlohmann::json& outData) const
    {
        outData["object"] = Scene().NameOf(hit.object);
        outData["tile"] = hit.tile.IsNull() ? std::string() : TileName(hit.tile);
        outData["distance"] = hit.distance;
        outData["point"] = {hit.point.x, hit.point.y, hit.point.z};
        outData["normal"] = {hit.normal.x, hit.normal.y, hit.normal.z};
    }

    bool Run(const std::string& name, const nlohmann::json& arguments, std::string& outMessage, nlohmann::json& outData)
    {
        if (name == "tile_add")
        {
            Tile tile;
            DescribeTile(arguments, tile.spec, tile.grid);
            tile.handle = Scene().AddGroundTile(tile.spec, tile.grid.data());
            if (tile.handle.IsNull())
            {
                outMessage = "The tile was not made.";
                return false;
            }
            tiles.push_back(tile);
            outData["tile"] = tiles.size() - 1;
            outData["tiles"] = Scene().GroundTileCount();
            outMessage = "Made tile " + std::to_string(tiles.size() - 1) + ".";
            return true;
        }
        if (name == "tile_lower" || name == "tile_remove")
        {
            int index = arguments.value("tile", -1);
            if (index < 0 || index >= static_cast<int>(tiles.size()))
            {
                outMessage = "No such tile.";
                return false;
            }
            Tile& tile = tiles[static_cast<std::size_t>(index)];
            if (name == "tile_remove")
            {
                bool isRemoved = Scene().RemoveGroundTile(tile.handle);
                outData["tiles"] = Scene().GroundTileCount();
                outMessage = isRemoved ? "Let go." : "It was gone already.";
                return isRemoved;
            }
            HeightfieldRectangle rectangle;
            rectangle.minX = arguments.value("minX", 0);
            rectangle.minZ = arguments.value("minZ", 0);
            rectangle.maxX = arguments.value("maxX", tile.spec.samplesX - 1);
            rectangle.maxZ = arguments.value("maxZ", tile.spec.samplesZ - 1);
            float metres = arguments.value("metres", 1.0f);
            for (int z = std::max(rectangle.minZ, 0); z <= std::min(rectangle.maxZ, tile.spec.samplesZ - 1); ++z)
            {
                for (int x = std::max(rectangle.minX, 0); x <= std::min(rectangle.maxX, tile.spec.samplesX - 1); ++x)
                {
                    std::uint16_t& sample = tile.grid[static_cast<std::size_t>(z) *
                                                          static_cast<std::size_t>(tile.spec.samplesX) +
                                                      static_cast<std::size_t>(x)];
                    float lowered = static_cast<float>(sample) / 65535.0f * tile.spec.range - metres;
                    sample = static_cast<std::uint16_t>(
                        std::lround(std::min(std::max(lowered, 0.0f), tile.spec.range) / tile.spec.range * 65535.0f));
                }
            }
            bool isWritten = Scene().WriteGroundTile(tile.handle, tile.grid.data(), rectangle);
            outMessage = isWritten ? "Written." : "The rectangle was refused.";
            return isWritten;
        }
        if (name == "tile_costs")
        {
            GroundTileSpec spec;
            std::vector<std::uint16_t> grid;
            DescribeTile(arguments, spec, grid);
            int rounds = std::max(arguments.value("rounds", 20), 1);
            std::vector<double> made;
            std::vector<double> writtenWhole;
            std::vector<double> writtenSmall;
            std::vector<double> letGo;
            HeightfieldRectangle whole;
            whole.minX = 0;
            whole.minZ = 0;
            whole.maxX = spec.samplesX - 1;
            whole.maxZ = spec.samplesZ - 1;
            HeightfieldRectangle small;
            small.minX = spec.samplesX / 2;
            small.minZ = spec.samplesZ / 2;
            small.maxX = std::min(small.minX + 9, spec.samplesX - 1);
            small.maxZ = std::min(small.minZ + 9, spec.samplesZ - 1);
            for (int round = 0; round < rounds; ++round)
            {
                std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
                GroundTileHandle handle = Scene().AddGroundTile(spec, grid.data());
                made.push_back(MicrosecondsSince(started));
                if (handle.IsNull())
                {
                    outMessage = "The tile was not made.";
                    return false;
                }
                started = std::chrono::steady_clock::now();
                Scene().WriteGroundTile(handle, grid.data(), whole);
                writtenWhole.push_back(MicrosecondsSince(started));
                started = std::chrono::steady_clock::now();
                Scene().WriteGroundTile(handle, grid.data(), small);
                writtenSmall.push_back(MicrosecondsSince(started));
                started = std::chrono::steady_clock::now();
                Scene().RemoveGroundTile(handle);
                letGo.push_back(MicrosecondsSince(started));
            }
            outData["samples"] = spec.samplesX;
            outData["rounds"] = rounds;
            outData["madeMicroseconds"] = Median(made);
            outData["writtenWholeMicroseconds"] = Median(writtenWhole);
            outData["writtenTenByTenMicroseconds"] = Median(writtenSmall);
            outData["letGoMicroseconds"] = Median(letGo);
            outMessage = "Measured.";
            return true;
        }
        if (name == "tile_churn")
        {
            GroundTileSpec spec;
            std::vector<std::uint16_t> grid;
            DescribeTile(arguments, spec, grid);
            int count = std::max(arguments.value("tiles", 40), 1);
            int rounds = std::max(arguments.value("rounds", 1000), 1);
            double before = PrivateBytes();
            double afterFirst = 0.0;
            double highest = 0.0;
            std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
            std::vector<GroundTileHandle> handles;
            for (int round = 0; round < rounds; ++round)
            {
                handles.clear();
                for (int index = 0; index < count; ++index)
                {
                    GroundTileSpec placed = spec;
                    placed.originX = spec.originX + static_cast<float>(index % 8) * spec.sampleMetres *
                                                        static_cast<float>(spec.samplesX - 1);
                    placed.originZ = spec.originZ + static_cast<float>(index / 8) * spec.sampleMetres *
                                                        static_cast<float>(spec.samplesZ - 1);
                    handles.push_back(Scene().AddGroundTile(placed, grid.data()));
                }
                highest = std::max(highest, PrivateBytes());
                for (GroundTileHandle handle : handles)
                {
                    Scene().RemoveGroundTile(handle);
                }
                if (round == 0)
                {
                    afterFirst = PrivateBytes();
                }
            }
            outData["tiles"] = count;
            outData["rounds"] = rounds;
            outData["seconds"] = MicrosecondsSince(started) / 1000000.0;
            outData["megabytesBefore"] = before / 1048576.0;
            outData["megabytesAfterFirstRound"] = afterFirst / 1048576.0;
            outData["megabytesAfterLastRound"] = PrivateBytes() / 1048576.0;
            outData["megabytesHighestWithTilesStanding"] = highest / 1048576.0;
            outData["tilesLeft"] = Scene().GroundTileCount();
            outMessage = "Churned.";
            return true;
        }
        if (name == "hold")
        {
            Scene().HoldBodies(arguments.value("held", true));
            outData["held"] = Scene().AreBodiesHeld();
            outMessage = Scene().AreBodiesHeld() ? "Held." : "Let go.";
            return true;
        }
        if (name == "touches")
        {
            outData["frames"] = frames;
            outData["touches"] = touches;
            touches = nlohmann::json::array();
            outMessage = "Told.";
            return true;
        }
        if (name == "cast")
        {
            std::string kind = arguments.value("kind", std::string("ray"));
            glm::vec3 origin = VectorOf(arguments, "origin", glm::vec3(0.0f));
            glm::vec3 direction = VectorOf(arguments, "direction", glm::vec3(0.0f, -1.0f, 0.0f));
            float maxDistance = arguments.value("maxDistance", 100.0f);
            unsigned int layers = arguments.contains("layer") ? Scene().LayerMask(arguments.value("layer", std::string()))
                                                              : SceneService::AllLayers;
            SceneObjectHandle ignored = Scene().FindObject(arguments.value("ignore", std::string()));
            BodyHit hit;
            bool isMet = false;
            if (kind == "ball")
            {
                isMet = Scene().SphereCast(origin, arguments.value("radius", 0.25f), direction, maxDistance, hit, layers,
                                           ignored);
            }
            else if (kind == "box")
            {
                isMet = Scene().BoxCast(origin, VectorOf(arguments, "halfExtents", glm::vec3(0.25f)),
                                        glm::quat(1.0f, 0.0f, 0.0f, 0.0f), direction, maxDistance, hit, layers, ignored);
            }
            else
            {
                isMet = Scene().Raycast(origin, direction, maxDistance, hit, layers, ignored);
            }
            outData["met"] = isMet;
            if (isMet)
            {
                DescribeHit(hit, outData);
            }
            outMessage = isMet ? "Met." : "Nothing met.";
            return true;
        }
        if (name == "overlap")
        {
            glm::vec3 center = VectorOf(arguments, "center", glm::vec3(0.0f));
            unsigned int layers = arguments.contains("layer") ? Scene().LayerMask(arguments.value("layer", std::string()))
                                                              : SceneService::AllLayers;
            SceneObjectHandle ignored = Scene().FindObject(arguments.value("ignore", std::string()));
            std::vector<BodyHit> hits;
            if (arguments.contains("halfExtents"))
            {
                Scene().OverlapBox(center, VectorOf(arguments, "halfExtents", glm::vec3(0.5f)),
                                   glm::quat(1.0f, 0.0f, 0.0f, 0.0f), hits, layers, ignored);
            }
            else
            {
                Scene().OverlapSphere(center, arguments.value("radius", 0.5f), hits, layers, ignored);
            }
            nlohmann::json met = nlohmann::json::array();
            for (const BodyHit& hit : hits)
            {
                met.push_back(hit.tile.IsNull() ? Scene().NameOf(hit.object) : TileName(hit.tile));
            }
            outData["met"] = met;
            outMessage = "Asked.";
            return true;
        }

        // The rest are an object's body.
        SceneObjectHandle object = Scene().FindObject(arguments.value("object", std::string()));
        if (!Scene().IsAlive(object))
        {
            outMessage = "No such object.";
            return false;
        }
        bool isDone = false;
        if (name == "place")
        {
            TransformComponent stands;
            Scene().ReadTransform(object, stands);
            glm::quat rotation(stands.rotation.w, stands.rotation.x, stands.rotation.y, stands.rotation.z);
            if (arguments.contains("rotation") && arguments["rotation"].is_array() && arguments["rotation"].size() == 4)
            {
                rotation = glm::quat(arguments["rotation"][3].get<float>(), arguments["rotation"][0].get<float>(),
                                     arguments["rotation"][1].get<float>(), arguments["rotation"][2].get<float>());
            }
            isDone = Scene().PlaceBody(object, VectorOf(arguments, "position", glm::vec3(stands.x, stands.y, stands.z)),
                                       rotation, VectorOf(arguments, "velocity", glm::vec3(0.0f)),
                                       VectorOf(arguments, "angularVelocity", glm::vec3(0.0f)));
        }
        else if (name == "impulse")
        {
            isDone = Scene().AddImpulse(object, VectorOf(arguments, "impulse", glm::vec3(0.0f)));
        }
        else if (name == "push")
        {
            Push push;
            push.object = object;
            push.force = VectorOf(arguments, "force", glm::vec3(0.0f));
            push.torque = VectorOf(arguments, "torque", glm::vec3(0.0f));
            push.framesLeft = arguments.value("frames", 60);
            pushes.push_back(push);
            isDone = true;
        }
        else if (name == "drive")
        {
            isDone = Scene().DriveVehicle(object, arguments.value("throttle", 0.0f), arguments.value("steering", 0.0f),
                                          arguments.value("brake", 0.0f), arguments.value("handbrake", false));
        }
        else if (name == "grip")
        {
            float along = arguments.value("along", 1.0f);
            float across = arguments.value("across", 1.0f);
            VehicleReading vehicle;
            if (Scene().ReadVehicle(object, vehicle))
            {
                isDone = !vehicle.wheels.empty();
                for (const WheelReading& wheel : vehicle.wheels)
                {
                    isDone = Scene().SetWheelGrip(wheel.wheel, along, across) && isDone;
                }
            }
            else
            {
                isDone = Scene().SetWheelGrip(object, along, across);
            }
        }
        else if (name == "vehicle")
        {
            VehicleReading vehicle;
            isDone = Scene().ReadVehicle(object, vehicle);
            if (isDone)
            {
                outData["vehicle"] = vehicle.vehicle;
                outData["speedAlong"] = vehicle.speedAlong;
                outData["speedAcross"] = vehicle.speedAcross;
                nlohmann::json wheels = nlohmann::json::array();
                for (const WheelReading& wheel : vehicle.wheels)
                {
                    nlohmann::json read;
                    read["wheel"] = Scene().NameOf(wheel.wheel);
                    read["isTouching"] = wheel.isTouching;
                    read["touched"] = wheel.touchedTile.IsNull() ? Scene().NameOf(wheel.touchedObject)
                                                                 : TileName(wheel.touchedTile);
                    read["point"] = {wheel.point.x, wheel.point.y, wheel.point.z};
                    read["normal"] = {wheel.normal.x, wheel.normal.y, wheel.normal.z};
                    read["ride"] = wheel.ride;
                    read["slipAlong"] = wheel.slipAlong;
                    read["slipAcross"] = wheel.slipAcross;
                    read["turnSpeed"] = wheel.turnSpeed;
                    read["steerAngle"] = wheel.steerAngle;
                    wheels.push_back(read);
                }
                outData["wheels"] = wheels;
            }
            BodyReading body;
            if (Scene().ReadBody(object, body))
            {
                outData["position"] = {body.position.x, body.position.y, body.position.z};
                outData["rotation"] = {body.rotation.x, body.rotation.y, body.rotation.z, body.rotation.w};
                outData["velocity"] = {body.velocity.x, body.velocity.y, body.velocity.z};
                outData["isAwake"] = body.isAwake;
            }
            if (watched.object.entity == object.entity && watched.object.world == object.world)
            {
                outData["since"] = {{"metres", watched.metres},
                                    {"fastest", watched.fastest},
                                    {"fewestWheelsTouching", watched.fewestTouching == 99 ? 0 : watched.fewestTouching},
                                    {"mostLeanDegrees", watched.mostLeanDegrees},
                                    {"mostHeightChangeInAStep", watched.mostHeightChange},
                                    {"frames", watched.framesWatched}};
            }
            if (arguments.value("reset", false) || watched.object.entity != object.entity ||
                watched.object.world != object.world)
            {
                watched = Watched();
                watched.object = object;
            }
        }
        else if (name == "kick")
        {
            isDone = Scene().AddImpulseAt(object, VectorOf(arguments, "impulse", glm::vec3(0.0f)),
                                          VectorOf(arguments, "point", glm::vec3(0.0f)));
        }
        else if (name == "spin")
        {
            isDone = Scene().AddAngularImpulse(object, VectorOf(arguments, "impulse", glm::vec3(0.0f)));
        }
        else if (name == "wake")
        {
            isDone = Scene().WakeBody(object);
        }
        else if (name == "sleep")
        {
            isDone = Scene().SleepBody(object);
        }
        else if (name == "kinematic")
        {
            isDone = Scene().SetBodyKinematic(object, arguments.value("kinematic", true));
        }
        else if (name == "body")
        {
            BodyReading reading;
            isDone = Scene().ReadBody(object, reading);
            if (isDone)
            {
                outData["position"] = {reading.position.x, reading.position.y, reading.position.z};
                outData["rotation"] = {reading.rotation.x, reading.rotation.y, reading.rotation.z, reading.rotation.w};
                outData["velocity"] = {reading.velocity.x, reading.velocity.y, reading.velocity.z};
                outData["angularVelocity"] = {reading.angularVelocity.x, reading.angularVelocity.y,
                                              reading.angularVelocity.z};
                outData["isAwake"] = reading.isAwake;
            }
            TransformComponent drawn;
            Scene().ReadTransform(object, drawn);
            outData["drawn"] = {drawn.x, drawn.y, drawn.z};
        }
        outData["frames"] = frames;
        outMessage = isDone ? "Done." : "Refused.";
        return isDone;
    }

    std::vector<Tile> tiles;
    std::vector<Push> pushes;
    Watched watched;
    nlohmann::json touches = nlohmann::json::array();
    long long frames = 0;

    static constexpr float kSampleMetres = 0.5f;
    static constexpr float kRange = 10.0f;

    float OriginOf() const
    {
        return -0.5f * kSampleMetres * static_cast<float>(side - 1);
    }

    void MakeDunes()
    {
        side = Scene().IsAlive(Scene().FindObject("Big")) ? 513 : 129;
        bool isFlat = Scene().IsAlive(Scene().FindObject("Flat"));
        HeightfieldSpec spec;
        spec.samplesX = side;
        spec.samplesZ = side;
        spec.sampleMetres = kSampleMetres;
        spec.originX = OriginOf();
        spec.originZ = OriginOf();
        spec.lowest = 0.0f;
        spec.range = kRange;
        dunes = Scene().SetHeightfield("Dunes", spec);
        if (dunes == nullptr)
        {
            return;
        }
        grid.assign(static_cast<std::size_t>(side) * static_cast<std::size_t>(side), 0);
        for (int z = 0; z < side; ++z)
        {
            for (int x = 0; x < side; ++x)
            {
                float worldX = OriginOf() + kSampleMetres * static_cast<float>(x);
                float worldZ = OriginOf() + kSampleMetres * static_cast<float>(z);
                float height = isFlat ? 2.0f : 3.0f + 1.5f * std::sin(0.35f * worldX) * std::cos(0.3f * worldZ);
                grid[static_cast<std::size_t>(z) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)] =
                    static_cast<std::uint16_t>(std::lround(height / kRange * 65535.0f));
            }
        }
        HeightfieldRectangle whole;
        whole.minX = 0;
        whole.minZ = 0;
        whole.maxX = side - 1;
        whole.maxZ = side - 1;
        dunes->WriteSamples(whole, grid.data());
    }

    void DigPit()
    {
        int middle = (side - 1) / 2;
        int reach = static_cast<int>(3.0f / kSampleMetres);
        HeightfieldRectangle pit;
        pit.minX = middle - reach;
        pit.minZ = middle - reach;
        pit.maxX = middle + reach;
        pit.maxZ = middle + reach;
        for (int z = pit.minZ; z <= pit.maxZ; ++z)
        {
            for (int x = pit.minX; x <= pit.maxX; ++x)
            {
                std::uint16_t& sample =
                    grid[static_cast<std::size_t>(z) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)];
                float lowered = static_cast<float>(sample) / 65535.0f * kRange - 1.5f;
                sample = static_cast<std::uint16_t>(std::lround(std::max(lowered, 0.0f) / kRange * 65535.0f));
            }
        }
        dunes->WriteSamples(pit, grid.data());
    }

    std::shared_ptr<Heightfield> dunes;
    std::vector<std::uint16_t> grid;
    int side = 0;
    int steps = 0;
};

GHOST_SCENE_GAME_MODULE(Game, "Game")
