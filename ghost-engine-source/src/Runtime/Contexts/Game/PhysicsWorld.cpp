// Jolt.h before any other of Jolt's headers, as Jolt asks.
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MutableCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Ragdoll/Ragdoll.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
#include <Jolt/RegisterTypes.h>
#ifdef JPH_DEBUG_RENDERER
#include <Jolt/Physics/Constraints/ContactConstraintManager.h>
#include <Jolt/Renderer/DebugRendererSimple.h>
#endif

#include "Contexts/Game/PhysicsWorld.h"
#include "Contexts/Game/WorldConstants.h"
#include "Contexts/Services/LogService.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace
{
    // A body a character's push moves: a dynamic one lighter than what the
    // force it pushes with would hold up (`pushedInverseMass`, gravity over
    // that force; a character that pushes with none moves nothing). Such a
    // body is pushed along by a character that walks into it, and is
    // neither a stair nor a slope to it (MoveCharacterWithStairs,
    // StillCarrier::OnContactSolve).
    bool IsMovedByPush(const JPH::Body& body, float pushedInverseMass)
    {
        return body.IsDynamic() && body.GetMotionProperties()->GetInverseMass() > pushedInverseMass;
    }

    // One limb of a limp figure (AddRagdoll): the only bodies here that are
    // filed under a group of their own.
    bool IsLimb(const JPH::Body& body)
    {
        return body.GetCollisionGroup().GetGroupFilter() != nullptr;
    }

    // What a body is filed under, for Jolt: its layer of the scene's, and
    // within it whether nothing moves it, something does, or it has no
    // Collider and so meets nothing. Two still bodies are never tested
    // against each other, whatever their layers.
    namespace BodyClass
    {
        constexpr JPH::ObjectLayer Still = 0;
        constexpr JPH::ObjectLayer Moving = 1;
        constexpr JPH::ObjectLayer Untouching = 2;
        constexpr JPH::ObjectLayer Count = 3;
    }

    JPH::ObjectLayer ObjectLayerOf(int sceneLayer, JPH::ObjectLayer bodyClass)
    {
        return static_cast<JPH::ObjectLayer>(sceneLayer * BodyClass::Count + bodyClass);
    }

    namespace BroadPhaseLayers
    {
        constexpr JPH::BroadPhaseLayer Still(0);
        constexpr JPH::BroadPhaseLayer Moving(1);
        constexpr JPH::uint Count = 2;
    }

    // Which of the scene's layers meet: bit j of masks[i] says i meets j.
    class LayerPairFilter final : public JPH::ObjectLayerPairFilter
    {
    public:
        std::uint32_t masks[PhysicsWorld::MaximumLayers];

        LayerPairFilter()
        {
            for (std::uint32_t& mask : masks)
            {
                mask = 0xffffffffu;
            }
        }

        bool ShouldCollide(JPH::ObjectLayer first, JPH::ObjectLayer second) const override
        {
            JPH::ObjectLayer firstClass = first % BodyClass::Count;
            JPH::ObjectLayer secondClass = second % BodyClass::Count;
            if (firstClass == BodyClass::Untouching || secondClass == BodyClass::Untouching)
            {
                return false;
            }
            if (firstClass == BodyClass::Still && secondClass == BodyClass::Still)
            {
                return false;
            }
            int firstLayer = first / BodyClass::Count;
            int secondLayer = second / BodyClass::Count;
            return (masks[firstLayer] & (1u << secondLayer)) != 0;
        }
    };

    class BroadPhaseLayerMap final : public JPH::BroadPhaseLayerInterface
    {
    public:
        JPH::uint GetNumBroadPhaseLayers() const override
        {
            return BroadPhaseLayers::Count;
        }

        JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override
        {
            return (layer % BodyClass::Count == BodyClass::Still) ? BroadPhaseLayers::Still : BroadPhaseLayers::Moving;
        }
    };

    class LayerAgainstBroadPhaseFilter final : public JPH::ObjectVsBroadPhaseLayerFilter
    {
    public:
        bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broadPhaseLayer) const override
        {
            JPH::ObjectLayer bodyClass = layer % BodyClass::Count;
            if (bodyClass == BodyClass::Untouching)
            {
                return false;
            }
            return bodyClass == BodyClass::Moving || broadPhaseLayer == BroadPhaseLayers::Moving;
        }
    };

    // How many times Jolt collides and solves within one step of the engine's:
    // two, so 1/120 s each. With one, ten half-metre boxes set exactly on one
    // another sway and come down within ten seconds, whatever the iteration
    // counts, the slop or the speculative distance (jolt-physics.md, M1 b's
    // table); with two they stand within 5 mm and sleep.
    constexpr int kCollisionSteps = 2;
    // How many collision steps pass between two tests of one wheel of a
    // vehicle whose body sleeps: thirty, a quarter of a second, a wheel a
    // step in turn. Jolt's own number is one, every wheel at every step
    // awake or asleep, which is a shape cast at the ground for a vehicle
    // nothing moves: Sands' test ground, four vehicles standing and three
    // of them asleep, stepped in 2.8 ms where 0.06 with none (its plan's
    // G87 p). Nothing a sleeping vehicle's test finds wakes it, the ground
    // being a still body; what is written into the ground under it wakes it
    // (UpdateGround, UpdateGroundTiles), a body that moves under a wheel
    // wakes it by Jolt's own islands, and awake its wheels are tested at
    // every step as before. Between two tests a sleeping vehicle's wheel
    // stands as the last one found it (WheelCast::PredictContactProperties).
    constexpr JPH::uint kSleepingWheelTestSteps = 30;
    constexpr float kAwakeWheelTestRadii = 0.25f;
    constexpr int kMostAwakeWheelTestSteps = 4;
    // The speed along a vehicle's facing, metres a second, from which its
    // rolling drag slows its wheels' turning and no longer holds them with
    // its brake (PhysicsWorld::DriveVehicle): a wheel of 0.3 m turns once
    // in some six seconds at it, too slowly to be seen stood still.
    constexpr float kRollsFreeFrom = 0.3f;
    // How much of a vehicle's mass its wheels' turning holds, all of them
    // together (PhysicsWorld::AddVehicle).
    constexpr float kWheelsInertiaShare = 0.001f;
    // How near two vertices are one, where an edge shared by two triangles
    // is told from a real one (Jolt's enhanced internal edge removal).
    constexpr float kSharedVertexMetres = 0.002f;

    // The memory a step works in, taken once: Jolt hands it out and takes it
    // back within each Update.
    constexpr JPH::uint kStepMemoryBytes = 64 * 1024 * 1024;

    // What Jolt says, from whichever thread it says it: a step's jobs run on
    // the pool's threads, and no thread but the main one logs (CLAUDE.md,
    // "Threading contract"). Queued here and written by the main thread.
    std::mutex saidMutex;
    std::vector<std::string> said;

    void Say(const std::string& line)
    {
        std::lock_guard<std::mutex> lock(saidMutex);
        said.push_back(line);
    }

    void WriteWhatWasSaid()
    {
        std::vector<std::string> lines;
        {
            std::lock_guard<std::mutex> lock(saidMutex);
            lines.swap(said);
        }
        for (const std::string& line : lines)
        {
            LogService::Log("[Physics] " + line);
        }
    }

    void TraceFromJolt(const char* format, ...)
    {
        va_list arguments;
        va_start(arguments, format);
        char buffer[1024];
        std::vsnprintf(buffer, sizeof(buffer), format, arguments);
        va_end(arguments);
        Say(buffer);
    }

#ifdef JPH_ENABLE_ASSERTS
    // Said, and gone on from: answering true would stop at a breakpoint, which
    // with no debugger attached is the editor gone with nothing in its log.
    bool AssertFromJolt(const char* expression, const char* message, const char* file, JPH::uint line)
    {
        Say(std::string("Jolt's assert failed: ") + expression + ((message != nullptr) ? std::string(" (") + message + ")" : std::string()) +
            " at " + file + ":" + std::to_string(line));
        return false;
    }
#endif

    int PoolThreadCount()
    {
        unsigned int cores = std::thread::hardware_concurrency();
        if (cores <= 2)
        {
            return 1;
        }
        return static_cast<int>(std::min<unsigned int>(cores - 2, 8));
    }

#ifdef JPH_DEBUG_RENDERER
    // Jolt's debug renderer, as lines for EditorOverlay::DrawGizmoLines: a
    // triangle is its three edges, a text is nothing. Jolt reaches it through
    // DebugRenderer::sInstance, one a process, from the main thread
    // (DrawBodies) and, for a step's contacts, from the pool's threads, so
    // what it writes into is under a mutex.
    class LineCollector final : public JPH::DebugRendererSimple
    {
    public:
        // Where the lines go until the next call; null drops them.
        void WriteInto(std::vector<GizmoVertex>* vertices)
        {
            std::lock_guard<std::mutex> lock(targetMutex);
            target = vertices;
        }

        void DrawLine(JPH::RVec3Arg from, JPH::RVec3Arg to, JPH::ColorArg color) override
        {
            std::lock_guard<std::mutex> lock(targetMutex);
            if (target == nullptr || target->size() >= GameGizmos::MostLines * 2)
            {
                return;
            }
            std::uint32_t packed = static_cast<std::uint32_t>(color.r) | (static_cast<std::uint32_t>(color.g) << 8) |
                                   (static_cast<std::uint32_t>(color.b) << 16) |
                                   (static_cast<std::uint32_t>(color.a) << 24);
            target->push_back(GizmoVertex{static_cast<float>(from.GetX()), static_cast<float>(from.GetY()),
                                          static_cast<float>(from.GetZ()), packed, 1.0f});
            target->push_back(GizmoVertex{static_cast<float>(to.GetX()), static_cast<float>(to.GetY()),
                                          static_cast<float>(to.GetZ()), packed, 1.0f});
        }

        void DrawText3D(JPH::RVec3Arg, const JPH::string_view&, JPH::ColorArg, float) override
        {
        }

    private:
        std::mutex targetMutex;
        std::vector<GizmoVertex>* target = nullptr;
    };
#endif

    bool isDebugShown = false;

    // One a process. Null until the first world asks.
    struct Runtime
    {
#ifdef JPH_DEBUG_RENDERER
        // Made after Jolt's types and gone before them.
        std::unique_ptr<LineCollector> debugLines;
#endif
        std::unique_ptr<JPH::TempAllocatorImpl> stepMemory;
        std::unique_ptr<JPH::JobSystemThreadPool> pool;
        std::unique_ptr<JPH::JobSystemSingleThreaded> callingThread;
        int threads = 0;
        // Hulls and meshes cooked from a mesh's points, by the points' key
        // and which of the two: cooked once a process for each, since a
        // world is made again at every Play and Stop and a mesh of a hundred
        // thousand triangles takes a moment to cook.
        std::map<std::pair<std::uint64_t, bool>, JPH::ShapeRefC> cookedShapes;
    };

    std::unique_ptr<Runtime> runtime;
    int worldCount = 0;

    // Every world standing, in the order they were made, and the pile the
    // self-test was asked to keep.
    std::vector<const PhysicsWorld*> standingWorlds;
    std::unique_ptr<PhysicsWorld> keptPile;

    Runtime& AcquireRuntime()
    {
        if (runtime == nullptr)
        {
            JPH::RegisterDefaultAllocator();
            JPH::Trace = TraceFromJolt;
            JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = AssertFromJolt;)
            JPH::Factory::sInstance = new JPH::Factory();
            JPH::RegisterTypes();

            runtime = std::make_unique<Runtime>();
            runtime->threads = PoolThreadCount();
            runtime->stepMemory = std::make_unique<JPH::TempAllocatorImpl>(kStepMemoryBytes);
            runtime->pool = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
                                                                        runtime->threads);
            runtime->callingThread = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
#ifdef JPH_DEBUG_RENDERER
            runtime->debugLines = std::make_unique<LineCollector>();
#endif
            LogService::Log("[Physics] Jolt " + std::to_string(JPH_VERSION_MAJOR) + "." +
                            std::to_string(JPH_VERSION_MINOR) + "." + std::to_string(JPH_VERSION_PATCH) +
                            " with " + std::to_string(runtime->threads) + " threads.");
        }
        return *runtime;
    }

    nlohmann::json Summarize(std::vector<double> samples)
    {
        if (samples.empty())
        {
            return nlohmann::json();
        }
        std::sort(samples.begin(), samples.end());
        double sum = 0.0;
        for (double sample : samples)
        {
            sum += sample;
        }
        std::size_t last = samples.size() - 1;
        std::size_t ninetyFifth = std::min(last, static_cast<std::size_t>(0.95 * static_cast<double>(samples.size())));
        return {{"median", samples[samples.size() / 2]},
                {"p95", samples[ninetyFifth]},
                {"max", samples[last]},
                {"mean", sum / static_cast<double>(samples.size())}};
    }
}

namespace
{
    JPH::Vec3 ToJolt(const glm::vec3& vector)
    {
        return JPH::Vec3(vector.x, vector.y, vector.z);
    }

    JPH::Quat ToJolt(const glm::quat& rotation)
    {
        return JPH::Quat(rotation.x, rotation.y, rotation.z, rotation.w).Normalized();
    }

    glm::vec3 FromJolt(JPH::Vec3Arg vector)
    {
        return glm::vec3(vector.GetX(), vector.GetY(), vector.GetZ());
    }

    glm::quat FromJolt(JPH::QuatArg rotation)
    {
        return glm::quat(rotation.GetW(), rotation.GetX(), rotation.GetY(), rotation.GetZ());
    }

    // The smallest a shape's half extent may be, and the ball a body with no
    // Collider is given: it meets nothing, and needs a shape for its inertia.
    constexpr float kSmallestHalfExtent = 0.001f;
    constexpr float kUntouchingRadius = 0.05f;

    // One simple shape by its half extents, about its own centre.
    JPH::ShapeRefC SimpleShape(PhysicsBody::Shape shape, const glm::vec3& halfExtents)
    {
        glm::vec3 half = glm::max(glm::abs(halfExtents), glm::vec3(kSmallestHalfExtent));
        if (shape == PhysicsBody::Shape::Sphere)
        {
            return new JPH::SphereShape(std::max(half.x, std::max(half.y, half.z)));
        }
        if (shape == PhysicsBody::Shape::Capsule)
        {
            float radius = std::max(half.x, half.z);
            float halfHeightOfCylinder = half.y - radius;
            if (halfHeightOfCylinder > kSmallestHalfExtent)
            {
                return new JPH::CapsuleShape(halfHeightOfCylinder, radius);
            }
            return new JPH::SphereShape(radius);
        }
        if (shape == PhysicsBody::Shape::Cylinder)
        {
            float radius = std::max(half.x, half.z);
            float convexRadius = std::min(JPH::cDefaultConvexRadius, 0.5f * std::min(radius, half.y));
            return new JPH::CylinderShape(half.y, radius, convexRadius);
        }
        // Jolt rounds a box's corners by a radius that must fit inside it.
        float smallest = std::min(half.x, std::min(half.y, half.z));
        float convexRadius = std::min(JPH::cDefaultConvexRadius, 0.5f * smallest);
        return new JPH::BoxShape(ToJolt(half), convexRadius);
    }

    bool IsOfPoints(PhysicsBody::Shape shape)
    {
        return shape == PhysicsBody::Shape::ConvexHull || shape == PhysicsBody::Shape::Mesh;
    }

    // A hull or a mesh of the body's points, scaled: cooked once for the
    // points and kept (Runtime::cookedShapes). Null when Jolt will not make
    // one of them, which it says.
    JPH::ShapeRefC ShapeOfPoints(const PhysicsBody& body, bool asTriangles)
    {
        if (body.points == nullptr || body.points->size() < 3 || runtime == nullptr)
        {
            return nullptr;
        }
        std::pair<std::uint64_t, bool> key(body.pointsKey, asTriangles);
        auto cooked = runtime->cookedShapes.find(key);
        if (cooked == runtime->cookedShapes.end())
        {
            JPH::ShapeSettings::ShapeResult made;
            if (asTriangles)
            {
                JPH::TriangleList triangles;
                triangles.reserve(body.points->size() / 3);
                for (std::size_t index = 0; index + 2 < body.points->size(); index += 3)
                {
                    const glm::vec3& first = (*body.points)[index];
                    const glm::vec3& second = (*body.points)[index + 1];
                    const glm::vec3& third = (*body.points)[index + 2];
                    triangles.push_back(JPH::Triangle(JPH::Float3(first.x, first.y, first.z),
                                                      JPH::Float3(second.x, second.y, second.z),
                                                      JPH::Float3(third.x, third.y, third.z)));
                }
                made = JPH::MeshShapeSettings(triangles).Create();
            }
            else
            {
                JPH::Array<JPH::Vec3> corners;
                corners.reserve(body.points->size());
                for (const glm::vec3& point : *body.points)
                {
                    corners.push_back(ToJolt(point));
                }
                made = JPH::ConvexHullShapeSettings(corners, JPH::cDefaultConvexRadius).Create();
            }
            JPH::ShapeRefC shape;
            if (made.HasError())
            {
                Say(std::string(asTriangles ? "A mesh collider" : "A hull collider") + " was not made: " +
                    made.GetError().c_str());
            }
            else
            {
                shape = made.Get();
            }
            cooked = runtime->cookedShapes.emplace(key, shape).first;
        }
        if (cooked->second == nullptr)
        {
            return nullptr;
        }

        // Its sign kept: a negative scale mirrors it, which Jolt's scaled
        // shapes take, its triangles' faces turned the right way out.
        glm::vec3 scale;
        for (int axis = 0; axis < 3; ++axis)
        {
            float size = std::max(std::abs(body.halfExtents[axis]), kSmallestHalfExtent);
            scale[axis] = body.halfExtents[axis] < 0.0f ? -size : size;
        }
        if (scale == glm::vec3(1.0f))
        {
            return cooked->second;
        }
        return new JPH::ScaledShape(cooked->second, ToJolt(scale));
    }

    JPH::ShapeRefC ShapeOf(const PhysicsBody& body)
    {
        if (body.parts.empty())
        {
            if (body.shape == PhysicsBody::Shape::None)
            {
                return new JPH::SphereShape(kUntouchingRadius);
            }
            JPH::ShapeRefC shape;
            if (IsOfPoints(body.shape))
            {
                // What the solver moves cannot be triangles: its hull.
                bool asTriangles = body.shape == PhysicsBody::Shape::Mesh && body.motion != PhysicsBody::Motion::Dynamic;
                shape = ShapeOfPoints(body, asTriangles);
                if (shape == nullptr)
                {
                    return new JPH::SphereShape(kUntouchingRadius);
                }
            }
            else
            {
                shape = SimpleShape(body.shape, body.halfExtents);
            }
            if (body.center != glm::vec3(0.0f))
            {
                shape = new JPH::RotatedTranslatedShape(ToJolt(body.center), JPH::Quat::sIdentity(), shape);
            }
            return shape;
        }

        // Its own shape, when it has one, and each part's, as one compound.
        JPH::StaticCompoundShapeSettings compound;
        if (body.shape != PhysicsBody::Shape::None)
        {
            compound.AddShape(ToJolt(body.center), JPH::Quat::sIdentity(),
                              SimpleShape(body.shape, body.halfExtents));
        }
        for (const PhysicsBody::Part& part : body.parts)
        {
            compound.AddShape(ToJolt(part.position), ToJolt(part.rotation),
                              SimpleShape(part.shape, part.halfExtents));
        }
        JPH::ShapeSettings::ShapeResult made = compound.Create();
        if (made.HasError())
        {
            Say(std::string("A compound body's shape was not made: ") + made.GetError().c_str());
            return new JPH::SphereShape(kUntouchingRadius);
        }
        return made.Get();
    }

    // A body's shape with its centre of mass where the description puts it.
    JPH::ShapeRefC WeighedShapeOf(const PhysicsBody& body)
    {
        JPH::ShapeRefC shape = ShapeOf(body);
        if (body.centerOfMass != glm::vec3(0.0f) && body.motion != PhysicsBody::Motion::Static)
        {
            shape = new JPH::OffsetCenterOfMassShape(shape, ToJolt(body.centerOfMass));
        }
        return shape;
    }

    // What a dynamic body weighs and how hard it is to turn: its shape's own
    // spread of mass at the description's mass, its inertia times the
    // description's scale.
    JPH::MassProperties MassOf(const JPH::Shape& shape, const PhysicsBody& body)
    {
        JPH::MassProperties mass = shape.GetMassProperties();
        mass.ScaleToMass(std::max(body.mass, World::MinimumMass));
        float scale = std::max(body.inertiaScale, 0.01f);
        if (scale != 1.0f)
        {
            for (JPH::uint column = 0; column < 3; ++column)
            {
                mass.mInertia.SetColumn3(column, mass.mInertia.GetColumn3(column) * scale);
            }
        }
        return mass;
    }

    // A touch that began or ended in a step, as Jolt's threads said it.
    struct ContactEvent
    {
        bool isAdded = false;
        PhysicsWorld::BodyId first = 0;
        PhysicsWorld::BodyId second = 0;
        glm::vec3 point = glm::vec3(0.0f);
        glm::vec3 normal = glm::vec3(0.0f, 1.0f, 0.0f);
        float speed = 0.0f;
        bool isTrigger = false;
        // The ground tile either met, 0 for a body that is no ground's.
        PhysicsWorld::BodyId firstTile = 0;
        PhysicsWorld::BodyId secondTile = 0;
    };

    bool IsEventBefore(const ContactEvent& left, const ContactEvent& right)
    {
        if (left.first != right.first)
        {
            return left.first < right.first;
        }
        if (left.second != right.second)
        {
            return left.second < right.second;
        }
        if (left.isAdded != right.isAdded)
        {
            return left.isAdded;
        }
        if (left.point.x != right.point.x)
        {
            return left.point.x < right.point.x;
        }
        if (left.point.y != right.point.y)
        {
            return left.point.y < right.point.y;
        }
        return left.point.z < right.point.z;
    }

    bool IsContactBefore(const PhysicsWorld::Contact& left, const PhysicsWorld::Contact& right)
    {
        return (left.first != right.first) ? left.first < right.first : left.second < right.second;
    }
}

struct PhysicsWorld::Implementation final : public JPH::ContactListener
{
    BroadPhaseLayerMap broadPhaseLayers;
    LayerAgainstBroadPhaseFilter layerAgainstBroadPhase;
    LayerPairFilter layerPairs;
    JPH::PhysicsSystem system;

    // Every body by its number, which is the order they were made in.
    struct Entry
    {
        JPH::BodyID jolt;
        std::uint64_t owner = 0;
        PhysicsBody::Motion motion = PhysicsBody::Motion::Static;
    };
    std::map<PhysicsWorld::BodyId, Entry> bodies;
    // Jolt's id (index and sequence number) back to ours, for a contact that
    // ended: read by Jolt's threads inside a step, changed only outside one.
    std::unordered_map<JPH::uint32, PhysicsWorld::BodyId> byJolt;
    PhysicsWorld::BodyId nextBodyId = 1;

    // The characters, each with the number of the body others meet it as.
    struct HeldCharacter
    {
        JPH::Ref<JPH::CharacterVirtual> character;
        PhysicsWorld::BodyId body = 0;
        int layer = 0;
        float stepHeight = 0.3f;
        // What carried it in its last move, for the step after it: the
        // moving body it stood on, and where it stood in that body's own
        // space and in the world.
        JPH::BodyID carriedBy;
        JPH::Vec3 carriedLocal = JPH::Vec3::sZero();
        JPH::RVec3 carriedFrom = JPH::RVec3::sZero();
        // The velocity across the ground of what it last touched, which it
        // keeps while it is in the air: one who jumps on a moving deck, or
        // is thrown off it by a bump for a step, comes down where they were.
        JPH::Vec3 inherited = JPH::Vec3::sZero();
    };
    std::map<PhysicsWorld::CharacterId, HeldCharacter> characters;
    // What a character is told of the body that carries it: while it makes
    // its move, that body stands still, and the body's own motion is given
    // to it after the step, whole (Step). Jolt sweeps a move against every
    // body where it is now, so a character moved at a deck's velocity over
    // a deck that slopes up ahead was stopped by the deck itself and left
    // a step behind it: at 10 m/s on a deck tipped 7 degrees, every step.
    //
    // And a body the character's push moves gives it no way up: sliding
    // along such a body's face, or over its top with the round foot of its
    // capsule, the character rode up onto a cone or a box it had tipped
    // and stood on it, which held the thing down. What a contact with one
    // leaves of its velocity keeps no more upward speed than it came with,
    // so it is held at the thing until its push has moved it on.
    struct StillCarrier final : public JPH::CharacterContactListener
    {
        JPH::BodyID still;
        const JPH::PhysicsSystem* system = nullptr;

        void OnContactSolve(const JPH::CharacterVirtual* character, const JPH::BodyID& body,
                            const JPH::SubShapeID& part, JPH::RVec3Arg position, JPH::Vec3Arg normal,
                            JPH::Vec3Arg contactVelocity, const JPH::PhysicsMaterial* material,
                            JPH::Vec3Arg characterVelocity, JPH::Vec3& ioNewCharacterVelocity) override
        {
            (void)part;
            (void)position;
            (void)normal;
            (void)contactVelocity;
            (void)material;
            const float strength = character->GetMaxStrength();
            if (system == nullptr || strength <= 0.0f || body == still)
            {
                return;
            }
            const JPH::Body* met = system->GetBodyLockInterfaceNoLock().TryGetBody(body);
            if (met == nullptr || !IsMovedByPush(*met, system->GetGravity().Length() / strength))
            {
                return;
            }
            const float before = std::max(characterVelocity.GetY(), 0.0f);
            if (ioNewCharacterVelocity.GetY() > before)
            {
                ioNewCharacterVelocity.SetY(before);
            }
        }

        void OnAdjustBodyVelocity(const JPH::CharacterVirtual* character, const JPH::Body& body,
                                  JPH::Vec3& ioLinearVelocity, JPH::Vec3& ioAngularVelocity) override
        {
            (void)character;
            if (!still.IsInvalid() && body.GetID() == still)
            {
                ioLinearVelocity = JPH::Vec3::sZero();
                ioAngularVelocity = JPH::Vec3::sZero();
            }
        }
    };
    StillCarrier stillCarrier;
    PhysicsWorld::CharacterId nextCharacterId = 1;

    // The vehicles, each with its body.
    struct HeldVehicle
    {
        JPH::Ref<JPH::VehicleConstraint> constraint;
        PhysicsWorld::BodyId body = 0;
        // Its constraint's state as Jolt wrote it when it was made, read back
        // when it is set down anew (SetVehiclesDownAnew).
        std::string madeState;
        // A game's scale on each wheel's grip, along and across
        // (SetWheelGrip): read by Jolt's threads inside a step, through the
        // constraint's own function, and written only outside one.
        std::shared_ptr<std::vector<std::pair<float, float>>> grips;
        // What slows it with no pedal: the share of its speed along its
        // facing lost a second, and its rolling drag as a share of every
        // wheel's full brake (a torque against its turning, or its brake,
        // DriveVehicle).
        float drag = 0.0f;
        float rollingBrake = 0.0f;
        // How far each wheel's suspension hangs with nothing under it.
        std::vector<float> hangs;
        // Its motor, when a top speed is asked of it (VehicleSpec::topSpeed):
        // a push at its driven wheels and not Jolt's engine. The torque at
        // the driven wheels in all, the two shares of the curve, the share
        // of the top it backs at; the driven wheels, and each one's radius
        // and its tyre's grip along at its best.
        bool hasMotor = false;
        float topSpeed = 0.0f;
        float wheelTorque = 0.0f;
        float fullTorqueTo = 0.0f;
        float torqueAtTopSpeed = 0.0f;
        float reverseSpeed = 0.3f;
        std::vector<int> driven;
        std::vector<float> radii;
        std::vector<float> gripsAlong;
    };
    std::map<PhysicsWorld::VehicleId, HeldVehicle> vehicles;
    PhysicsWorld::VehicleId nextVehicleId = 1;

    void RemoveVehiclesOf(PhysicsWorld::BodyId body)
    {
        for (auto vehicle = vehicles.begin(); vehicle != vehicles.end();)
        {
            if (vehicle->second.body != body)
            {
                ++vehicle;
                continue;
            }
            system.RemoveStepListener(vehicle->second.constraint);
            system.RemoveConstraint(vehicle->second.constraint);
            vehicle = vehicles.erase(vehicle);
        }
    }

    // The joints, each with the two bodies it holds.
    struct HeldJoint
    {
        JPH::Ref<JPH::Constraint> constraint;
        PhysicsWorld::BodyId first = 0;
        PhysicsWorld::BodyId second = 0;
        bool isBall = false;
    };
    std::map<PhysicsWorld::JointId, HeldJoint> joints;
    PhysicsWorld::JointId nextJointId = 1;
    // The pairs a ball holds, the smaller number first, which do not meet
    // each other: read by Jolt's threads inside a step, changed only outside
    // one.
    std::set<std::pair<PhysicsWorld::BodyId, PhysicsWorld::BodyId>> onABall;
    void PartBalls()
    {
        onABall.clear();
        for (const std::pair<const PhysicsWorld::JointId, HeldJoint>& joint : joints)
        {
            if (joint.second.isBall)
            {
                onABall.insert(std::minmax(joint.second.first, joint.second.second));
            }
        }
    }

    // A body going or made again takes its joints with it.
    void RemoveJointsOf(PhysicsWorld::BodyId body)
    {
        bool isAnyBall = false;
        for (auto joint = joints.begin(); joint != joints.end();)
        {
            if (joint->second.first != body && joint->second.second != body)
            {
                ++joint;
                continue;
            }
            system.RemoveConstraint(joint->second.constraint);
            isAnyBall = isAnyBall || joint->second.isBall;
            joint = joints.erase(joint);
        }
        if (isAnyBall)
        {
            PartBalls();
        }
    }

    // The limp figures, each with its limbs' numbers in their order; and
    // what each weighs, by the group its limbs are filed under: read by
    // Jolt's threads inside a step, changed only outside one.
    struct HeldRagdoll
    {
        JPH::Ref<JPH::Ragdoll> ragdoll;
        std::vector<PhysicsWorld::BodyId> limbs;
    };
    std::map<PhysicsWorld::RagdollId, HeldRagdoll> ragdolls;
    std::unordered_map<JPH::CollisionGroup::GroupID, float> ragdollWeights;
    PhysicsWorld::RagdollId nextRagdollId = 1;

    // A limb against a body heavier than its whole figure: that body is as
    // good as fixed to it. Said anew at every step the two touch, since Jolt
    // keeps none of it.
    void HoldAgainstLimb(const JPH::Body& limb, const JPH::Body& other, float& ioOtherMass, float& ioOtherInertia) const
    {
        if (!IsLimb(limb) || IsLimb(other) || !other.IsDynamic())
        {
            return;
        }
        auto weight = ragdollWeights.find(limb.GetCollisionGroup().GetGroupID());
        if (weight != ragdollWeights.end() && other.GetMotionProperties()->GetInverseMass() * weight->second < 1.0f)
        {
            ioOtherMass = 0.0f;
            ioOtherInertia = 0.0f;
        }
    }
    void HoldAgainstLimbs(const JPH::Body& firstBody, const JPH::Body& secondBody, JPH::ContactSettings& settings) const
    {
        if (ragdollWeights.empty())
        {
            return;
        }
        HoldAgainstLimb(firstBody, secondBody, settings.mInvMassScale2, settings.mInvInertiaScale2);
        HoldAgainstLimb(secondBody, firstBody, settings.mInvMassScale1, settings.mInvInertiaScale1);
    }

    // The grounds' shapes, kept to write a rectangle of heights into.
    std::unordered_map<PhysicsWorld::BodyId, JPH::Ref<JPH::HeightFieldShape>> grounds;

    // The grounds handed over in tiles (AddGroundTile): every tile of one
    // layer, friction and restitution is a shape of one still body, its
    // compound; and each tile by its number, with the body it is a shape of.
    // Read by Jolt's threads inside a step (a contact's tile), changed only
    // outside one.
    struct GroundGroup
    {
        PhysicsWorld::BodyId number = 0;
        JPH::Ref<JPH::MutableCompoundShape> shape;
        // The tile each of the compound's shapes is, in their order.
        std::vector<PhysicsWorld::BodyId> tiles;
        int layer = 0;
        float friction = 0.5f;
        float restitution = 0.0f;
    };
    std::vector<GroundGroup> groundGroups;
    struct GroundTile
    {
        JPH::Ref<JPH::HeightFieldShape> shape;
        PhysicsWorld::BodyId group = 0;
        std::uint64_t owner = 0;
    };
    std::unordered_map<PhysicsWorld::BodyId, GroundTile> groundTiles;

    GroundGroup* FindGroup(PhysicsWorld::BodyId number)
    {
        for (GroundGroup& group : groundGroups)
        {
            if (group.number == number)
            {
                return &group;
            }
        }
        return nullptr;
    }

    // The tile a shape of a ground's body is, by the id Jolt names the shape
    // with; 0 for a body that is no ground of tiles.
    PhysicsWorld::BodyId TileOf(PhysicsWorld::BodyId number, const JPH::SubShapeID& subShape) const
    {
        for (const GroundGroup& group : groundGroups)
        {
            if (group.number != number)
            {
                continue;
            }
            JPH::SubShapeID remainder;
            JPH::uint32 index = group.shape->GetSubShapeIndexFromID(subShape, remainder);
            return (index < group.tiles.size()) ? group.tiles[index] : 0;
        }
        return 0;
    }

    // The kinematic bodies sent somewhere for the next step, stopped after it.
    std::vector<PhysicsWorld::BodyId> sentKinematics;
    // The dynamic bodies awake after the last step, and after the one before.
    std::vector<PhysicsWorld::BodyId> awakeNow;
    std::vector<PhysicsWorld::BodyId> awakeBefore;

    // What Jolt's threads said in the step, under the mutex; and every pair
    // touching, with how many of Jolt's manifolds hold it. A pair with none
    // stands while both its bodies rest (Jolt drops a sleeper's contacts).
    std::mutex eventsMutex;
    std::vector<ContactEvent> events;
    struct Pair
    {
        PhysicsWorld::Contact contact;
        int manifolds = 0;
    };
    using PairKey = std::pair<PhysicsWorld::BodyId, PhysicsWorld::BodyId>;
    std::map<PairKey, Pair> pairs;
    std::vector<PhysicsWorld::Contact> began;
    std::vector<PhysicsWorld::Contact> touching;
    std::vector<PhysicsWorld::Contact> ended;
    // Ended by a body's removal, between steps: told with the next step's.
    std::vector<PhysicsWorld::Contact> endedBetweenSteps;

    // What the last step drew while the debug drawing was shown: its contacts.
    std::vector<GizmoVertex> stepDebugLines;

    // JPH::ContactListener, on Jolt's threads, every body locked: only what
    // the bodies say is read, and only the list is written.
    JPH::ValidateResult OnContactValidate(const JPH::Body& firstBody, const JPH::Body& secondBody, JPH::RVec3Arg,
                                          const JPH::CollideShapeResult&) override
    {
        if (!onABall.empty() &&
            onABall.count(std::minmax<PhysicsWorld::BodyId>(firstBody.GetUserData(), secondBody.GetUserData())) != 0)
        {
            return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
        }
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }

    void OnContactAdded(const JPH::Body& firstBody, const JPH::Body& secondBody, const JPH::ContactManifold& manifold,
                        JPH::ContactSettings& settings) override
    {
        HoldAgainstLimbs(firstBody, secondBody, settings);
        if (IsLimb(firstBody) && IsLimb(secondBody) &&
            firstBody.GetCollisionGroup().GetGroupID() == secondBody.GetCollisionGroup().GetGroupID())
        {
            // An arm across its own chest is no touch to tell of.
            return;
        }
        ContactEvent event;
        event.isAdded = true;
        event.first = firstBody.GetUserData();
        event.second = secondBody.GetUserData();
        event.isTrigger = firstBody.IsSensor() || secondBody.IsSensor();
        JPH::Vec3 normal = manifold.mWorldSpaceNormal;
        JPH::RVec3 point = firstBody.GetCenterOfMassPosition();
        if (!manifold.mRelativeContactPointsOn1.empty())
        {
            point = manifold.GetWorldSpaceContactPointOn1(0);
        }
        float speed = (firstBody.GetPointVelocity(point) - secondBody.GetPointVelocity(point)).Dot(normal);
        if (event.first > event.second)
        {
            std::swap(event.first, event.second);
            normal = -normal;
        }
        event.point = FromJolt(JPH::Vec3(point));
        event.normal = FromJolt(normal);
        event.speed = speed;
        if (!groundGroups.empty())
        {
            PhysicsWorld::BodyId firstTile = TileOf(firstBody.GetUserData(), manifold.mSubShapeID1);
            PhysicsWorld::BodyId secondTile = TileOf(secondBody.GetUserData(), manifold.mSubShapeID2);
            bool isSwapped = event.first != firstBody.GetUserData();
            event.firstTile = isSwapped ? secondTile : firstTile;
            event.secondTile = isSwapped ? firstTile : secondTile;
        }

        std::lock_guard<std::mutex> lock(eventsMutex);
        events.push_back(event);
    }

    void OnContactPersisted(const JPH::Body& firstBody, const JPH::Body& secondBody, const JPH::ContactManifold&,
                            JPH::ContactSettings& settings) override
    {
        HoldAgainstLimbs(firstBody, secondBody, settings);
    }

    void OnContactRemoved(const JPH::SubShapeIDPair& subShapePair) override
    {
        auto first = byJolt.find(subShapePair.GetBody1ID().GetIndexAndSequenceNumber());
        auto second = byJolt.find(subShapePair.GetBody2ID().GetIndexAndSequenceNumber());
        if (first == byJolt.end() || second == byJolt.end())
        {
            return;
        }
        ContactEvent event;
        event.isAdded = false;
        event.first = std::min(first->second, second->second);
        event.second = std::max(first->second, second->second);

        std::lock_guard<std::mutex> lock(eventsMutex);
        events.push_back(event);
    }

    const Entry* Find(PhysicsWorld::BodyId body) const
    {
        auto found = bodies.find(body);
        return (found != bodies.end()) ? &found->second : nullptr;
    }

    // A question's hit named: the body by its number and its owner, or the
    // ground tile the shape met is, by its.
    void NameHit(PhysicsWorld::BodyId number, const JPH::SubShapeID& subShape, PhysicsWorld::Hit& outHit) const
    {
        const Entry* entry = Find(number);
        outHit.body = number;
        outHit.owner = (entry != nullptr) ? entry->owner : 0;
        PhysicsWorld::BodyId tile = groundGroups.empty() ? 0 : TileOf(number, subShape);
        auto found = groundTiles.find(tile);
        if (tile != 0 && found != groundTiles.end())
        {
            outHit.body = tile;
            outHit.owner = found->second.owner;
        }
    }

    bool IsResting(PhysicsWorld::BodyId body) const
    {
        const Entry* entry = Find(body);
        return entry != nullptr && !system.GetBodyInterfaceNoLock().IsActive(entry->jolt);
    }

    JPH::BodyID Make(PhysicsWorld::BodyId number, const PhysicsBody& body)
    {
        bool allFrozen = body.freezePosition[0] && body.freezePosition[1] && body.freezePosition[2] &&
                         body.freezeRotation[0] && body.freezeRotation[1] && body.freezeRotation[2];
        JPH::EMotionType motionType = JPH::EMotionType::Static;
        JPH::ObjectLayer bodyClass = BodyClass::Still;
        if (body.motion == PhysicsBody::Motion::Dynamic && !allFrozen)
        {
            motionType = JPH::EMotionType::Dynamic;
            bodyClass = BodyClass::Moving;
        }
        else if (body.motion != PhysicsBody::Motion::Static)
        {
            // A dynamic body the solver may move along nothing is held where
            // it is, and still pushes what meets it.
            motionType = JPH::EMotionType::Kinematic;
            bodyClass = BodyClass::Moving;
        }
        bool hasNoShape = body.shape == PhysicsBody::Shape::None ||
                          (IsOfPoints(body.shape) && (body.points == nullptr || body.points->size() < 3));
        if (hasNoShape && body.parts.empty())
        {
            bodyClass = BodyClass::Untouching;
        }
        int sceneLayer = std::min(std::max(body.layer, 0), PhysicsWorld::MaximumLayers - 1);

        JPH::BodyCreationSettings settings(WeighedShapeOf(body), JPH::RVec3(ToJolt(body.position)),
                                           ToJolt(body.rotation), motionType, ObjectLayerOf(sceneLayer, bodyClass));
        settings.mUserData = number;
        settings.mFriction = std::max(body.friction, 0.0f);
        settings.mRestitution = std::min(std::max(body.restitution, 0.0f), 1.0f);
        settings.mLinearDamping = std::max(body.linearDamping, 0.0f);
        settings.mAngularDamping = std::max(body.angularDamping, 0.0f);
        settings.mGravityFactor = body.useGravity ? 1.0f : 0.0f;
        settings.mIsSensor = body.isTrigger;
        if (body.isContinuous)
        {
            settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
        }
        if (motionType == JPH::EMotionType::Dynamic)
        {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = std::max(body.mass, World::MinimumMass);
            if (body.inertiaScale != 1.0f)
            {
                // Its inertia given whole: what its shape and mass make it,
                // times the scale.
                settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
                settings.mMassPropertiesOverride = MassOf(*settings.GetShape(), body);
            }
            settings.mLinearVelocity = ToJolt(body.velocity);
            settings.mAngularVelocity = ToJolt(body.angularVelocity);

            int allowed = static_cast<int>(JPH::EAllowedDOFs::All);
            const JPH::EAllowedDOFs translations[3] = {JPH::EAllowedDOFs::TranslationX, JPH::EAllowedDOFs::TranslationY,
                                                       JPH::EAllowedDOFs::TranslationZ};
            const JPH::EAllowedDOFs rotations[3] = {JPH::EAllowedDOFs::RotationX, JPH::EAllowedDOFs::RotationY,
                                                    JPH::EAllowedDOFs::RotationZ};
            for (int axis = 0; axis < 3; ++axis)
            {
                if (body.freezePosition[axis])
                {
                    allowed &= ~static_cast<int>(translations[axis]);
                }
                if (body.freezeRotation[axis])
                {
                    allowed &= ~static_cast<int>(rotations[axis]);
                }
            }
            settings.mAllowedDOFs = static_cast<JPH::EAllowedDOFs>(allowed);
        }
        else if (motionType == JPH::EMotionType::Kinematic)
        {
            // Told of the walls and the other kinematic bodies it meets too.
            settings.mCollideKinematicVsNonDynamic = true;
        }

        return system.GetBodyInterfaceNoLock().CreateAndAddBody(
            settings, (motionType == JPH::EMotionType::Dynamic) ? JPH::EActivation::Activate
                                                                : JPH::EActivation::DontActivate);
    }

    // Whatever sleeps where a body was: woken, since what held it is gone or
    // elsewhere now.
    void WakeAround(JPH::BodyID jolt)
    {
        JPH::BodyInterface& bodyInterface = system.GetBodyInterfaceNoLock();
        JPH::AABox bounds = bodyInterface.GetTransformedShape(jolt).GetWorldSpaceBounds();
        bounds.ExpandBy(JPH::Vec3::sReplicate(0.1f));
        bodyInterface.ActivateBodiesInAABox(bounds, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
    }

    void Unmake(JPH::BodyID jolt)
    {
        WakeAround(jolt);
        JPH::BodyInterface& bodyInterface = system.GetBodyInterfaceNoLock();
        bodyInterface.RemoveBody(jolt);
        bodyInterface.DestroyBody(jolt);
        byJolt.erase(jolt.GetIndexAndSequenceNumber());
    }

    PhysicsWorld::Contact Named(PhysicsWorld::Contact contact) const
    {
        const Entry* first = Find(contact.first);
        const Entry* second = Find(contact.second);
        contact.firstOwner = (first != nullptr) ? first->owner : contact.firstOwner;
        contact.secondOwner = (second != nullptr) ? second->owner : contact.secondOwner;
        return contact;
    }

    // The step's events into the pairs, and the three lists out of them.
    void TakeEvents()
    {
        std::vector<ContactEvent> taken;
        {
            std::lock_guard<std::mutex> lock(eventsMutex);
            taken.swap(events);
        }
        // Jolt's threads said them in no order: put in one, so two runs of
        // the same step keep the same contact for a pair.
        std::stable_sort(taken.begin(), taken.end(), IsEventBefore);

        began.clear();
        touching.clear();
        ended.swap(endedBetweenSteps);
        endedBetweenSteps.clear();

        std::vector<PairKey> beganPairs;
        for (const ContactEvent& event : taken)
        {
            PairKey key(event.first, event.second);
            auto found = pairs.find(key);
            if (!event.isAdded)
            {
                if (found != pairs.end() && found->second.manifolds > 0)
                {
                    --found->second.manifolds;
                }
                continue;
            }
            if (found != pairs.end())
            {
                ++found->second.manifolds;
                continue;
            }
            Pair pair;
            pair.contact.first = event.first;
            pair.contact.second = event.second;
            pair.contact.point = event.point;
            pair.contact.normal = event.normal;
            pair.contact.speed = event.speed;
            pair.contact.isTrigger = event.isTrigger;
            pair.contact.firstTile = event.firstTile;
            pair.contact.secondTile = event.secondTile;
            pair.manifolds = 1;
            pairs.emplace(key, pair);
            beganPairs.push_back(key);
        }

        for (auto pair = pairs.begin(); pair != pairs.end();)
        {
            if (pair->second.manifolds == 0 && !(IsResting(pair->first.first) && IsResting(pair->first.second)))
            {
                ended.push_back(Named(pair->second.contact));
                pair = pairs.erase(pair);
                continue;
            }
            touching.push_back(Named(pair->second.contact));
            ++pair;
        }
        for (const PairKey& key : beganPairs)
        {
            auto found = pairs.find(key);
            if (found != pairs.end())
            {
                began.push_back(Named(found->second.contact));
            }
        }
        std::sort(began.begin(), began.end(), IsContactBefore);
        std::sort(ended.begin(), ended.end(), IsContactBefore);
    }

    // A body going or made again: its pairs end (told with the next step), or
    // are held with no manifold for the next step to find again or drop.
    void ForgetPairsOf(PhysicsWorld::BodyId body, bool isGone)
    {
        for (auto pair = pairs.begin(); pair != pairs.end();)
        {
            if (pair->first.first != body && pair->first.second != body)
            {
                ++pair;
                continue;
            }
            if (isGone)
            {
                endedBetweenSteps.push_back(Named(pair->second.contact));
                pair = pairs.erase(pair);
                continue;
            }
            pair->second.manifolds = 0;
            ++pair;
        }
    }
};

PhysicsWorld::PhysicsWorld() : implementation(std::make_unique<Implementation>())
{
    AcquireRuntime();
    ++worldCount;
    standingWorlds.push_back(this);

    // No mutexes of Jolt's own choosing but its default: bodies are touched
    // from the main thread alone.
    implementation->system.Init(MaximumBodies, 0, MaximumBodyPairs, MaximumContactConstraints,
                                implementation->broadPhaseLayers, implementation->layerAgainstBroadPhase,
                                implementation->layerPairs);
    implementation->system.SetGravity(JPH::Vec3(0.0f, -World::StandardGravity, 0.0f));
    implementation->system.SetContactListener(implementation.get());

    // Two ground tiles keep the samples of their shared edge each in its own
    // blocks, a part of a millimetre apart on a steep face, which is more
    // than Jolt's 0.1 mm for one vertex: the edge between them was then no
    // internal edge, and a ball sliding fast over it was knocked up by it.
    JPH::PhysicsSettings settings = implementation->system.GetPhysicsSettings();
    settings.mInternalEdgeRemovalVertexToleranceSq = kSharedVertexMetres * kSharedVertexMetres;
    implementation->system.SetPhysicsSettings(settings);
}

PhysicsWorld::~PhysicsWorld()
{
    for (const auto& vehicle : implementation->vehicles)
    {
        implementation->system.RemoveStepListener(vehicle.second.constraint);
        implementation->system.RemoveConstraint(vehicle.second.constraint);
    }
    implementation->vehicles.clear();
    for (const auto& joint : implementation->joints)
    {
        implementation->system.RemoveConstraint(joint.second.constraint);
    }
    implementation->joints.clear();
    // A ragdoll takes its limbs and what joins them with it.
    for (auto& [number, held] : implementation->ragdolls)
    {
        (void)number;
        for (BodyId limb : held.limbs)
        {
            implementation->bodies.erase(limb);
        }
        held.ragdoll->RemoveFromPhysicsSystem();
    }
    implementation->ragdolls.clear();
    // A character takes its own inner body with it.
    for (const auto& character : implementation->characters)
    {
        implementation->bodies.erase(character.second.body);
    }
    implementation->characters.clear();
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    for (const auto& body : implementation->bodies)
    {
        bodyInterface.RemoveBody(body.second.jolt);
        bodyInterface.DestroyBody(body.second.jolt);
    }
    implementation.reset();
    --worldCount;
    standingWorlds.erase(std::remove(standingWorlds.begin(), standingWorlds.end(), this), standingWorlds.end());
    WriteWhatWasSaid();
}

void PhysicsWorld::SetGravity(const glm::vec3& gravity)
{
    implementation->system.SetGravity(ToJolt(gravity));
}

void PhysicsWorld::SetLayers(const std::vector<std::pair<int, int>>& ignoredPairs)
{
    for (std::uint32_t& mask : implementation->layerPairs.masks)
    {
        mask = 0xffffffffu;
    }
    for (const std::pair<int, int>& ignored : ignoredPairs)
    {
        if (ignored.first < 0 || ignored.first >= MaximumLayers || ignored.second < 0 ||
            ignored.second >= MaximumLayers)
        {
            continue;
        }
        implementation->layerPairs.masks[ignored.first] &= ~(1u << ignored.second);
        implementation->layerPairs.masks[ignored.second] &= ~(1u << ignored.first);
    }
}

PhysicsWorld::BodyId PhysicsWorld::Add(const PhysicsBody& body)
{
    BodyId number = implementation->nextBodyId;
    JPH::BodyID made = implementation->Make(number, body);
    if (made.IsInvalid())
    {
        LogService::Log("[Physics] The world is full: no body was made past " + std::to_string(MaximumBodies) +
                        ".");
        return 0;
    }
    ++implementation->nextBodyId;

    Implementation::Entry entry;
    entry.jolt = made;
    entry.owner = body.owner;
    entry.motion = body.motion;
    implementation->bodies.emplace(number, entry);
    implementation->byJolt.emplace(made.GetIndexAndSequenceNumber(), number);
    return number;
}

namespace
{
    // Jolt's height field is square, and written a block at a time.
    constexpr int kGroundBlock = 2;

    float GroundHeight(const PhysicsWorld::Ground& ground, int x, int z)
    {
        if (x >= ground.samplesX || z >= ground.samplesZ)
        {
            return JPH::HeightFieldShapeConstants::cNoCollisionValue;
        }
        std::uint16_t sample = ground.samples[static_cast<std::size_t>(z) * static_cast<std::size_t>(ground.samplesX) +
                                              static_cast<std::size_t>(x)];
        return ground.lowest + ground.range * (static_cast<float>(sample) / 65535.0f);
    }
}

namespace
{
    // A ground's shape: a square of an even side that holds its samples,
    // and past them no ground. Null, with a line in the log, when it cannot
    // be made.
    JPH::Ref<JPH::HeightFieldShape> MakeGroundShape(const PhysicsWorld::Ground& ground)
    {
        if (ground.samples == nullptr || ground.samplesX < 2 || ground.samplesZ < 2 || ground.sampleMetres <= 0.0f)
        {
            return nullptr;
        }
        int side = std::max(ground.samplesX, ground.samplesZ);
        side = std::max(4, side + (side % kGroundBlock));
        std::vector<float> heights(static_cast<std::size_t>(side) * static_cast<std::size_t>(side));
        for (int z = 0; z < side; ++z)
        {
            for (int x = 0; x < side; ++x)
            {
                heights[static_cast<std::size_t>(z) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)] =
                    GroundHeight(ground, x, z);
            }
        }

        JPH::HeightFieldShapeSettings settings(heights.data(), JPH::Vec3(ground.originX, 0.0f, ground.originZ),
                                               JPH::Vec3(ground.sampleMetres, 1.0f, ground.sampleMetres),
                                               static_cast<JPH::uint32>(side));
        settings.mBlockSize = kGroundBlock;
        // Every height a sample can stand for, so one written later fits.
        settings.mMinHeightValue = ground.lowest;
        settings.mMaxHeightValue = ground.lowest + std::max(ground.range, 0.001f);
        JPH::ShapeSettings::ShapeResult made = settings.Create();
        if (made.HasError())
        {
            LogService::Log(std::string("[Physics] A heightfield's collider was not made: ") + made.GetError().c_str());
            return nullptr;
        }
        return const_cast<JPH::HeightFieldShape*>(static_cast<const JPH::HeightFieldShape*>(made.Get().GetPtr()));
    }

    // The samples of a rectangle of a ground's shape taken in again from
    // `ground.samples`, out to whole blocks. False for a rectangle outside
    // it; `outChanged` is the box what rested there is woken in.
    bool WriteGroundShape(JPH::HeightFieldShape& shape, const PhysicsWorld::Ground& ground, int minX, int minZ, int maxX,
                          int maxZ, JPH::TempAllocator& memory, JPH::AABox& outChanged)
    {
        int side = static_cast<int>(shape.GetSampleCount());

        // Out to whole blocks, inside the square.
        int firstX = std::max(0, minX - (minX % kGroundBlock));
        int firstZ = std::max(0, minZ - (minZ % kGroundBlock));
        int countX = std::min(side, maxX + 1) - firstX;
        int countZ = std::min(side, maxZ + 1) - firstZ;
        countX += (kGroundBlock - (countX % kGroundBlock)) % kGroundBlock;
        countZ += (kGroundBlock - (countZ % kGroundBlock)) % kGroundBlock;
        countX = std::min(countX, side - firstX);
        countZ = std::min(countZ, side - firstZ);
        if (countX <= 0 || countZ <= 0)
        {
            return false;
        }

        std::vector<float> heights(static_cast<std::size_t>(countX) * static_cast<std::size_t>(countZ));
        for (int z = 0; z < countZ; ++z)
        {
            for (int x = 0; x < countX; ++x)
            {
                heights[static_cast<std::size_t>(z) * static_cast<std::size_t>(countX) + static_cast<std::size_t>(x)] =
                    GroundHeight(ground, firstX + x, firstZ + z);
            }
        }
        shape.SetHeights(static_cast<JPH::uint>(firstX), static_cast<JPH::uint>(firstZ), static_cast<JPH::uint>(countX),
                         static_cast<JPH::uint>(countZ), heights.data(), countX, memory);

        outChanged = JPH::AABox(
            JPH::Vec3(ground.originX + ground.sampleMetres * static_cast<float>(firstX) - 0.5f, ground.lowest - 0.5f,
                      ground.originZ + ground.sampleMetres * static_cast<float>(firstZ) - 0.5f),
            JPH::Vec3(ground.originX + ground.sampleMetres * static_cast<float>(firstX + countX) + 0.5f,
                      ground.lowest + ground.range + 0.5f,
                      ground.originZ + ground.sampleMetres * static_cast<float>(firstZ + countZ) + 0.5f));
        return true;
    }
}

PhysicsWorld::BodyId PhysicsWorld::AddGround(const Ground& ground)
{
    JPH::Ref<JPH::HeightFieldShape> shape = MakeGroundShape(ground);
    if (shape == nullptr)
    {
        return 0;
    }

    BodyId number = implementation->nextBodyId;
    int sceneLayer = std::min(std::max(ground.layer, 0), MaximumLayers - 1);
    JPH::BodyCreationSettings body(shape.GetPtr(), JPH::RVec3::sZero(), JPH::Quat::sIdentity(),
                                   JPH::EMotionType::Static, ObjectLayerOf(sceneLayer, BodyClass::Still));
    body.mUserData = number;
    body.mFriction = std::max(ground.friction, 0.0f);
    body.mRestitution = std::min(std::max(ground.restitution, 0.0f), 1.0f);
    JPH::BodyID jolt = implementation->system.GetBodyInterfaceNoLock().CreateAndAddBody(
        body, JPH::EActivation::DontActivate);
    if (jolt.IsInvalid())
    {
        LogService::Log("[Physics] The world is full: no body was made past " + std::to_string(MaximumBodies) +
                        ".");
        return 0;
    }
    ++implementation->nextBodyId;

    Implementation::Entry entry;
    entry.jolt = jolt;
    entry.owner = ground.owner;
    entry.motion = PhysicsBody::Motion::Static;
    implementation->bodies.emplace(number, entry);
    implementation->byJolt.emplace(jolt.GetIndexAndSequenceNumber(), number);
    implementation->grounds.emplace(number, shape);
    return number;
}

void PhysicsWorld::UpdateGround(BodyId body, const Ground& ground, int minX, int minZ, int maxX, int maxZ)
{
    const Implementation::Entry* entry = implementation->Find(body);
    auto found = implementation->grounds.find(body);
    if (entry == nullptr || found == implementation->grounds.end() || ground.samples == nullptr)
    {
        return;
    }
    JPH::HeightFieldShape& shape = *found->second;
    Runtime& shared = AcquireRuntime();
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    JPH::Vec3 centreBefore = shape.GetCenterOfMass();
    JPH::AABox changed;
    if (!WriteGroundShape(shape, ground, minX, minZ, maxX, maxZ, *shared.stepMemory, changed))
    {
        return;
    }
    bodyInterface.NotifyShapeChanged(entry->jolt, centreBefore, false, JPH::EActivation::DontActivate);

    // What rested on that ground finds out.
    bodyInterface.ActivateBodiesInAABox(changed, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
}

PhysicsWorld::BodyId PhysicsWorld::AddGroundTile(const Ground& ground)
{
    JPH::Ref<JPH::HeightFieldShape> shape = MakeGroundShape(ground);
    if (shape == nullptr)
    {
        return 0;
    }
    int sceneLayer = std::min(std::max(ground.layer, 0), MaximumLayers - 1);
    float friction = std::max(ground.friction, 0.0f);
    float restitution = std::min(std::max(ground.restitution, 0.0f), 1.0f);
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();

    // The ground of its layer, friction and restitution, made with its
    // first tile: a compound has to have a shape to be a body's.
    Implementation::GroundGroup* group = nullptr;
    for (Implementation::GroundGroup& made : implementation->groundGroups)
    {
        if (made.layer == sceneLayer && made.friction == friction && made.restitution == restitution)
        {
            group = &made;
            break;
        }
    }
    if (group == nullptr)
    {
        Implementation::GroundGroup made;
        made.number = implementation->nextBodyId;
        made.layer = sceneLayer;
        made.friction = friction;
        made.restitution = restitution;
        made.shape = new JPH::MutableCompoundShape();
        made.shape->AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), shape.GetPtr());

        JPH::BodyCreationSettings body(made.shape.GetPtr(), JPH::RVec3::sZero(), JPH::Quat::sIdentity(),
                                       JPH::EMotionType::Static, ObjectLayerOf(sceneLayer, BodyClass::Still));
        body.mUserData = made.number;
        body.mFriction = friction;
        body.mRestitution = restitution;
        // Asked of this body, and so of every pair it is in: an edge where
        // two triangles meet, in one tile or between two, is told from a
        // real one by what else the same body touched there.
        body.mEnhancedInternalEdgeRemoval = true;
        JPH::BodyID jolt = bodyInterface.CreateAndAddBody(body, JPH::EActivation::DontActivate);
        if (jolt.IsInvalid())
        {
            LogService::Log("[Physics] The world is full: no body was made past " + std::to_string(MaximumBodies) +
                            ".");
            return 0;
        }
        ++implementation->nextBodyId;

        Implementation::Entry entry;
        entry.jolt = jolt;
        entry.owner = ground.owner;
        entry.motion = PhysicsBody::Motion::Static;
        implementation->bodies.emplace(made.number, entry);
        implementation->byJolt.emplace(jolt.GetIndexAndSequenceNumber(), made.number);
        implementation->groundGroups.push_back(made);
        group = &implementation->groundGroups.back();
    }
    else
    {
        group->shape->AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), shape.GetPtr());
        bodyInterface.NotifyShapeChanged(implementation->Find(group->number)->jolt, JPH::Vec3::sZero(), false,
                                         JPH::EActivation::DontActivate);
    }

    BodyId tile = implementation->nextBodyId;
    ++implementation->nextBodyId;
    group->tiles.push_back(tile);
    Implementation::GroundTile held;
    held.shape = shape;
    held.group = group->number;
    held.owner = ground.owner;
    implementation->groundTiles.emplace(tile, held);
    return tile;
}

void PhysicsWorld::UpdateGroundTiles(const std::vector<GroundTileUpdate>& updates)
{
    struct Written
    {
        const GroundTileUpdate* update = nullptr;
        JPH::HeightFieldShape* shape = nullptr;
        Implementation::GroundGroup* group = nullptr;
        const Implementation::Entry* entry = nullptr;
        std::vector<JPH::AABox> changed;
    };
    std::vector<Written> written;
    written.reserve(updates.size());
    for (const GroundTileUpdate& update : updates)
    {
        auto found = implementation->groundTiles.find(update.tile);
        if (found == implementation->groundTiles.end() || update.ground.samples == nullptr || update.rectangles.empty())
        {
            continue;
        }
        Written one;
        one.update = &update;
        one.shape = found->second.shape;
        one.group = implementation->FindGroup(found->second.group);
        one.entry = (one.group != nullptr) ? implementation->Find(one.group->number) : nullptr;
        if (one.entry != nullptr)
        {
            written.push_back(std::move(one));
        }
    }
    if (written.empty())
    {
        return;
    }

    // Each tile's rectangles into its own shape. A shape is no other
    // tile's, so tiles are written side by side, each with memory of its
    // own; one tile is written here.
    auto writeTile = [](Written& one, JPH::TempAllocator& memory)
    {
        for (const GroundRectangle& rectangle : one.update->rectangles)
        {
            JPH::AABox changed;
            if (WriteGroundShape(*one.shape, one.update->ground, rectangle.minX, rectangle.minZ, rectangle.maxX,
                                 rectangle.maxZ, memory, changed))
            {
                one.changed.push_back(changed);
            }
        }
    };
    Runtime& shared = AcquireRuntime();
    if (written.size() == 1 || shared.threads <= 1)
    {
        for (Written& one : written)
        {
            writeTile(one, *shared.stepMemory);
        }
    }
    else
    {
        JPH::JobSystem::Barrier* barrier = shared.pool->CreateBarrier();
        for (Written& one : written)
        {
            Written* each = &one;
            JPH::JobHandle job = shared.pool->CreateJob("Ground tile", JPH::Color::sGreen,
                                                        [each, &writeTile]()
                                                        {
                                                            JPH::TempAllocatorMalloc memory;
                                                            writeTile(*each, memory);
                                                        });
            barrier->AddJob(job);
        }
        shared.pool->WaitForJobs(barrier);
        shared.pool->DestroyBarrier(barrier);
    }

    // The compound keeps each shape's box and its centre: worked out again
    // for each tile written. The broad phase keeps the ground's body's:
    // once for each ground, where a game's frame of scattered changes is
    // tens of rectangles in tens of tiles (Sands' G87 p7). What rests where
    // each changed is woken.
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    std::vector<const Implementation::Entry*> told;
    for (Written& one : written)
    {
        if (one.changed.empty())
        {
            continue;
        }
        auto place = std::find(one.group->tiles.begin(), one.group->tiles.end(), one.update->tile);
        if (place != one.group->tiles.end())
        {
            one.group->shape->ModifyShape(static_cast<JPH::uint>(place - one.group->tiles.begin()), JPH::Vec3::sZero(),
                                          JPH::Quat::sIdentity());
        }
        if (std::find(told.begin(), told.end(), one.entry) == told.end())
        {
            told.push_back(one.entry);
        }
    }
    for (const Implementation::Entry* entry : told)
    {
        bodyInterface.NotifyShapeChanged(entry->jolt, JPH::Vec3::sZero(), false, JPH::EActivation::DontActivate);
    }
    for (const Written& one : written)
    {
        for (const JPH::AABox& changed : one.changed)
        {
            bodyInterface.ActivateBodiesInAABox(changed, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
        }
    }
}

void PhysicsWorld::RemoveGroundTile(BodyId tile)
{
    auto found = implementation->groundTiles.find(tile);
    if (found == implementation->groundTiles.end())
    {
        return;
    }
    BodyId groupNumber = found->second.group;
    JPH::AABox bounds = found->second.shape->GetLocalBounds();
    bounds.ExpandBy(JPH::Vec3::sReplicate(0.5f));
    implementation->groundTiles.erase(found);

    Implementation::GroundGroup* group = implementation->FindGroup(groupNumber);
    auto entry = implementation->bodies.find(groupNumber);
    if (group == nullptr || entry == implementation->bodies.end())
    {
        return;
    }
    auto place = std::find(group->tiles.begin(), group->tiles.end(), tile);
    if (place == group->tiles.end())
    {
        return;
    }
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    if (group->tiles.size() == 1)
    {
        // Its last tile: the ground's body goes with it.
        implementation->ForgetPairsOf(groupNumber, true);
        implementation->Unmake(entry->second.jolt);
        implementation->bodies.erase(entry);
        for (auto made = implementation->groundGroups.begin(); made != implementation->groundGroups.end(); ++made)
        {
            if (made->number == groupNumber)
            {
                implementation->groundGroups.erase(made);
                break;
            }
        }
        return;
    }
    group->shape->RemoveShape(static_cast<JPH::uint>(place - group->tiles.begin()));
    group->tiles.erase(place);
    bodyInterface.NotifyShapeChanged(entry->second.jolt, JPH::Vec3::sZero(), false, JPH::EActivation::DontActivate);
    // What rested on it finds out.
    bodyInterface.ActivateBodiesInAABox(bounds, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
}

void PhysicsWorld::Replace(BodyId body, const PhysicsBody& description)
{
    auto found = implementation->bodies.find(body);
    if (found == implementation->bodies.end())
    {
        return;
    }
    implementation->ForgetPairsOf(body, false);
    implementation->RemoveVehiclesOf(body);
    implementation->RemoveJointsOf(body);
    implementation->Unmake(found->second.jolt);
    JPH::BodyID made = implementation->Make(body, description);
    found->second.jolt = made;
    found->second.owner = description.owner;
    found->second.motion = description.motion;
    implementation->byJolt.emplace(made.GetIndexAndSequenceNumber(), body);
}

void PhysicsWorld::Remove(BodyId body)
{
    auto found = implementation->bodies.find(body);
    if (found == implementation->bodies.end())
    {
        return;
    }
    implementation->ForgetPairsOf(body, true);
    implementation->RemoveVehiclesOf(body);
    implementation->RemoveJointsOf(body);
    implementation->Unmake(found->second.jolt);
    implementation->bodies.erase(found);
    implementation->grounds.erase(body);
}

void PhysicsWorld::SetPose(BodyId body, const glm::vec3& position, const glm::quat& rotation)
{
    const Implementation::Entry* entry = implementation->Find(body);
    if (entry == nullptr)
    {
        return;
    }
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    bool isDynamic = entry->motion == PhysicsBody::Motion::Dynamic;
    if (!isDynamic)
    {
        implementation->WakeAround(entry->jolt);
    }
    bodyInterface.SetPositionAndRotation(entry->jolt, JPH::RVec3(ToJolt(position)), ToJolt(rotation),
                                         isDynamic ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    if (!isDynamic)
    {
        implementation->WakeAround(entry->jolt);
    }
}

void PhysicsWorld::SetVehiclesDownAnew(BodyId body)
{
    // Jolt's vehicle keeps between steps what its wheels did (how fast each
    // turns, how far its spring is out, what it touched), its engine's and
    // gearbox's turn, and its own count of steps, which says which steps
    // test which wheel. None of it is the body's, and a placement leaves it
    // all. So the vehicle's state is read back as it was written when the
    // vehicle was made, the keys held kept.
    for (auto& [number, held] : implementation->vehicles)
    {
        if (held.body != body || held.madeState.empty())
        {
            continue;
        }
        JPH::WheeledVehicleController* controller =
            static_cast<JPH::WheeledVehicleController*>(held.constraint->GetController());
        float forward = controller->GetForwardInput();
        float right = controller->GetRightInput();
        float brake = controller->GetBrakeInput();
        float handBrake = controller->GetHandBrakeInput();
        JPH::StateRecorderImpl made;
        made.WriteBytes(held.madeState.data(), held.madeState.size());
        made.Rewind();
        held.constraint->RestoreState(made);
        controller->SetDriverInput(forward, right, brake, handBrake);
    }
}

void PhysicsWorld::MoveTo(BodyId body, const glm::vec3& position, const glm::quat& rotation, float seconds)
{
    const Implementation::Entry* entry = implementation->Find(body);
    if (entry == nullptr)
    {
        return;
    }
    if (entry->motion != PhysicsBody::Motion::Kinematic || seconds <= 0.0f)
    {
        SetPose(body, position, rotation);
        return;
    }
    implementation->system.GetBodyInterfaceNoLock().MoveKinematic(entry->jolt, JPH::RVec3(ToJolt(position)),
                                                                   ToJolt(rotation), seconds);
    implementation->sentKinematics.push_back(body);
}

void PhysicsWorld::SetVelocity(BodyId body, const glm::vec3& velocity, const glm::vec3& angularVelocity)
{
    const Implementation::Entry* entry = implementation->Find(body);
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    if (entry == nullptr || bodyInterface.GetMotionType(entry->jolt) != JPH::EMotionType::Dynamic)
    {
        return;
    }
    bodyInterface.SetLinearAndAngularVelocity(entry->jolt, ToJolt(velocity), ToJolt(angularVelocity));
}

void PhysicsWorld::SetMaterial(BodyId body, float friction, float restitution)
{
    const Implementation::Entry* entry = implementation->Find(body);
    if (entry == nullptr)
    {
        return;
    }
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    bodyInterface.SetFriction(entry->jolt, std::max(friction, 0.0f));
    bodyInterface.SetRestitution(entry->jolt, std::min(std::max(restitution, 0.0f), 1.0f));
    // What rests on it finds out.
    implementation->WakeAround(entry->jolt);
}

void PhysicsWorld::SetMotionSettings(BodyId body, bool useGravity, float linearDamping, float angularDamping)
{
    const Implementation::Entry* entry = implementation->Find(body);
    if (entry == nullptr)
    {
        return;
    }
    {
        JPH::BodyLockWrite lock(implementation->system.GetBodyLockInterfaceNoLock(), entry->jolt);
        if (!lock.Succeeded() || lock.GetBody().IsStatic())
        {
            return;
        }
        JPH::MotionProperties* motion = lock.GetBody().GetMotionProperties();
        motion->SetGravityFactor(useGravity ? 1.0f : 0.0f);
        motion->SetLinearDamping(std::max(linearDamping, 0.0f));
        motion->SetAngularDamping(std::max(angularDamping, 0.0f));
    }
    if (entry->motion == PhysicsBody::Motion::Dynamic)
    {
        implementation->system.GetBodyInterfaceNoLock().ActivateBody(entry->jolt);
    }
}

void PhysicsWorld::AddImpulse(BodyId body, const glm::vec3& impulse)
{
    const Implementation::Entry* entry = implementation->Find(body);
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    if (entry != nullptr && bodyInterface.GetMotionType(entry->jolt) == JPH::EMotionType::Dynamic)
    {
        bodyInterface.AddImpulse(entry->jolt, ToJolt(impulse));
    }
}

void PhysicsWorld::AddForce(BodyId body, const glm::vec3& force)
{
    const Implementation::Entry* entry = implementation->Find(body);
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    if (entry != nullptr && bodyInterface.GetMotionType(entry->jolt) == JPH::EMotionType::Dynamic)
    {
        bodyInterface.AddForce(entry->jolt, ToJolt(force));
    }
}

void PhysicsWorld::AddTorque(BodyId body, const glm::vec3& torque)
{
    const Implementation::Entry* entry = implementation->Find(body);
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    if (entry != nullptr && bodyInterface.GetMotionType(entry->jolt) == JPH::EMotionType::Dynamic)
    {
        bodyInterface.AddTorque(entry->jolt, ToJolt(torque));
    }
}

void PhysicsWorld::AddImpulseAt(BodyId body, const glm::vec3& impulse, const glm::vec3& point)
{
    const Implementation::Entry* entry = implementation->Find(body);
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    if (entry != nullptr && bodyInterface.GetMotionType(entry->jolt) == JPH::EMotionType::Dynamic)
    {
        bodyInterface.AddImpulse(entry->jolt, ToJolt(impulse), JPH::RVec3(ToJolt(point)));
    }
}

void PhysicsWorld::AddAngularImpulse(BodyId body, const glm::vec3& impulse)
{
    const Implementation::Entry* entry = implementation->Find(body);
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    if (entry != nullptr && bodyInterface.GetMotionType(entry->jolt) == JPH::EMotionType::Dynamic)
    {
        bodyInterface.AddAngularImpulse(entry->jolt, ToJolt(impulse));
    }
}

bool PhysicsWorld::SetMotion(BodyId body, const PhysicsBody& description)
{
    auto found = implementation->bodies.find(body);
    if (found == implementation->bodies.end() || found->second.motion == PhysicsBody::Motion::Static ||
        description.motion == PhysicsBody::Motion::Static || found->second.motion == description.motion)
    {
        return false;
    }
    // Triangles for a kinematic body and their hull for a dynamic one are two
    // shapes; and a dynamic body frozen on every axis is a kinematic one of
    // Jolt's already (Make).
    bool allFrozen = description.freezePosition[0] && description.freezePosition[1] && description.freezePosition[2] &&
                     description.freezeRotation[0] && description.freezeRotation[1] && description.freezeRotation[2];
    if (description.shape == PhysicsBody::Shape::Mesh || allFrozen)
    {
        return false;
    }

    bool toDynamic = description.motion == PhysicsBody::Motion::Dynamic;
    JPH::BodyID jolt = found->second.jolt;
    {
        JPH::BodyLockWrite lock(implementation->system.GetBodyLockInterfaceNoLock(), jolt);
        if (!lock.Succeeded() || lock.GetBody().IsStatic() || lock.GetBody().GetMotionPropertiesUnchecked() == nullptr)
        {
            return false;
        }
        JPH::Body& held = lock.GetBody();
        // The mass and the frozen axes as Make gives a dynamic body them; a
        // kinematic one is sent along every axis.
        int allowed = static_cast<int>(JPH::EAllowedDOFs::All);
        if (toDynamic)
        {
            const JPH::EAllowedDOFs translations[3] = {JPH::EAllowedDOFs::TranslationX, JPH::EAllowedDOFs::TranslationY,
                                                       JPH::EAllowedDOFs::TranslationZ};
            const JPH::EAllowedDOFs rotations[3] = {JPH::EAllowedDOFs::RotationX, JPH::EAllowedDOFs::RotationY,
                                                    JPH::EAllowedDOFs::RotationZ};
            for (int axis = 0; axis < 3; ++axis)
            {
                if (description.freezePosition[axis])
                {
                    allowed &= ~static_cast<int>(translations[axis]);
                }
                if (description.freezeRotation[axis])
                {
                    allowed &= ~static_cast<int>(rotations[axis]);
                }
            }
        }
        held.GetMotionProperties()->SetMassProperties(static_cast<JPH::EAllowedDOFs>(allowed),
                                                      MassOf(*held.GetShape(), description));
        held.SetCollideKinematicVsNonDynamic(!toDynamic);
    }

    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    bodyInterface.SetMotionType(jolt, toDynamic ? JPH::EMotionType::Dynamic : JPH::EMotionType::Kinematic,
                                toDynamic ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    if (toDynamic)
    {
        bodyInterface.SetLinearAndAngularVelocity(jolt, ToJolt(description.velocity),
                                                  ToJolt(description.angularVelocity));
        bodyInterface.ActivateBody(jolt);
    }
    else
    {
        bodyInterface.SetLinearAndAngularVelocity(jolt, JPH::Vec3::sZero(), JPH::Vec3::sZero());
    }
    found->second.motion = description.motion;
    return true;
}

void PhysicsWorld::Wake(BodyId body)
{
    const Implementation::Entry* entry = implementation->Find(body);
    if (entry != nullptr && entry->motion == PhysicsBody::Motion::Dynamic)
    {
        implementation->system.GetBodyInterfaceNoLock().ActivateBody(entry->jolt);
    }
}

void PhysicsWorld::Sleep(BodyId body)
{
    const Implementation::Entry* entry = implementation->Find(body);
    if (entry != nullptr && entry->motion == PhysicsBody::Motion::Dynamic)
    {
        implementation->system.GetBodyInterfaceNoLock().DeactivateBody(entry->jolt);
    }
}

namespace
{
// A steered wheel as the turn's geometry reads it (VehicleSpec::ackermann):
// its number, how far ahead of the line of the wheels that do not steer it
// stands, and how far to the vehicle's right, metres.
struct SteeredWheel
{
    int index = 0;
    float ahead = 0.0f;
    float right = 0.0f;
};

// The angle one steered wheel is turned to, radians, right positive, when
// the middle of its axle is asked `asked`: its own circle round the centre
// the asked angle puts abreast of the wheels that do not steer, and a
// `share` of the way from the asked angle to it.
float SteeredWheelRadians(const SteeredWheel& wheel, float meanAhead, float asked, float share)
{
    float size = std::abs(asked);
    if (share <= 0.0f || size < 1.0e-4f || std::abs(meanAhead) < 1.0e-3f)
    {
        return asked;
    }
    // Where the centre lies to the vehicle's right of its middle line,
    // abreast of the wheels that do not steer (to its left below 0), and
    // from this wheel: never nearer than a wheel's width, so a lock past
    // what the track allows does not turn a wheel across.
    float centre = meanAhead / std::tan(std::min(std::max(asked, -1.5f), 1.5f));
    float fromWheel = centre - wheel.right;
    fromWheel = (centre > 0.0f) ? std::max(fromWheel, 0.05f) : std::min(fromWheel, -0.05f);
    float own = std::atan(wheel.ahead / fromWheel);
    return asked + (own - asked) * share;
}

// Jolt's controller turns every steered wheel the same angle. This one
// turns each to its own after it (PreCollide is where Jolt sets them, each
// step, before the wheels are cast).
class SteeredController final : public JPH::WheeledVehicleController
{
public:
    JPH_OVERRIDE_NEW_DELETE

    SteeredController(const JPH::WheeledVehicleControllerSettings& settings, JPH::VehicleConstraint& constraint,
                      const std::vector<SteeredWheel>& steeredWheels, float steeredShare, float mostRadians)
        : JPH::WheeledVehicleController(settings, constraint), steered(steeredWheels), share(steeredShare),
          maxSteerRadians(mostRadians)
    {
        for (const SteeredWheel& wheel : steered)
        {
            meanAhead += wheel.ahead / static_cast<float>(steered.size());
        }
    }

protected:
    void PreCollide(float deltaTime, JPH::PhysicsSystem& system) override
    {
        JPH::WheeledVehicleController::PreCollide(deltaTime, system);
        if (share <= 0.0f)
        {
            return;
        }
        float asked = GetRightInput() * maxSteerRadians;
        const JPH::Wheels& wheels = mConstraint.GetWheels();
        for (const SteeredWheel& wheel : steered)
        {
            if (wheel.index >= 0 && wheel.index < static_cast<int>(wheels.size()))
            {
                // Jolt's angle is left positive.
                wheels[static_cast<JPH::uint>(wheel.index)]->SetSteerAngle(
                    -SteeredWheelRadians(wheel, meanAhead, asked, share));
            }
        }
    }

private:
    std::vector<SteeredWheel> steered;
    float share = 0.0f;
    float maxSteerRadians = 0.0f;
    float meanAhead = 0.0f;
};

class SteeredControllerSettings final : public JPH::WheeledVehicleControllerSettings
{
public:
    JPH::VehicleController* ConstructController(JPH::VehicleConstraint& constraint) const override
    {
        return new SteeredController(*this, constraint, steered, share, maxSteerRadians);
    }

    std::vector<SteeredWheel> steered;
    float share = 0.0f;
    float maxSteerRadians = 0.0f;
};

// A wheel's cast for its ground, which takes no wall for one. Jolt's
// cylinder cast answers the nearest thing the wheel meets whichever way it
// faces (its ray's and its sphere's pass by what is steeper than 80 degrees,
// its cylinder's has no such limit), so a wheel run into a wall stood on
// the wall, its spring pushed the vehicle off it and the pedal drove it up:
// a light vehicle held against a wall with a rounded foot stood on its tail
// (Sands' Sand Kart at a forward outpost, 93 degrees). This is that cast
// with the limit, on everything but the ground a game hands the engine
// (AddGround, a heightfield): a cut in the ground is ground however steep,
// and is driven as it was.
class WheelCast final : public JPH::VehicleCollisionTesterCastCylinder
{
public:
    explicit WheelCast(JPH::ObjectLayer layer) : JPH::VehicleCollisionTesterCastCylinder(layer, ConvexRadiusFraction)
    {
    }

    bool Collide(JPH::PhysicsSystem& system, const JPH::VehicleConstraint& constraint, JPH::uint wheelIndex,
                 JPH::RVec3Arg origin, JPH::Vec3Arg direction, const JPH::BodyID& vehicleBody, JPH::Body*& outBody,
                 JPH::SubShapeID& outSubShape, JPH::RVec3& outContactPosition, JPH::Vec3& outContactNormal,
                 float& outSuspensionLength) const override
    {
        const JPH::DefaultBroadPhaseLayerFilter defaultBroadPhaseFilter = system.GetDefaultBroadPhaseLayerFilter(mObjectLayer);
        const JPH::BroadPhaseLayerFilter& broadPhaseFilter =
            mBroadPhaseLayerFilter != nullptr ? *mBroadPhaseLayerFilter : defaultBroadPhaseFilter;
        const JPH::DefaultObjectLayerFilter defaultLayerFilter = system.GetDefaultLayerFilter(mObjectLayer);
        const JPH::ObjectLayerFilter& layerFilter = mObjectLayerFilter != nullptr ? *mObjectLayerFilter : defaultLayerFilter;
        const JPH::IgnoreSingleBodyFilter defaultBodyFilter(vehicleBody);
        const JPH::BodyFilter& bodyFilter = mBodyFilter != nullptr ? *mBodyFilter : defaultBodyFilter;

        const JPH::WheelSettings* wheel = constraint.GetWheel(wheelIndex)->GetSettings();
        float reach = wheel->mSuspensionMaxLength;

        // The wheel as Jolt's own cast has it: a cylinder about its axle.
        JPH::RMat44 start = constraint.GetWheelWorldTransform(wheelIndex, JPH::Vec3::sAxisY(), JPH::Vec3::sAxisX());
        start.SetTranslation(origin);
        float halfWidth = 0.5f * wheel->mWidth;
        JPH::CylinderShape cylinder(halfWidth, wheel->mRadius, std::min(halfWidth, wheel->mRadius) * ConvexRadiusFraction);
        cylinder.SetEmbedded();
        JPH::RShapeCast cast(&cylinder, JPH::Vec3::sOne(), start, direction * reach);
        JPH::ShapeCastSettings settings;
        settings.mUseShrunkenShapeAndConvexRadius = true;
        settings.mReturnDeepestPoint = true;

        class Nearest final : public JPH::CastShapeCollector
        {
        public:
            Nearest(JPH::PhysicsSystem& system, const JPH::RShapeCast& cast) : physics(system), shapeCast(cast)
            {
            }

            void AddHit(const JPH::ShapeCastResult& hit) override
            {
                float earlyOut = hit.GetEarlyOutFraction();
                if (earlyOut >= GetEarlyOutFraction())
                {
                    return;
                }
                // Every body is locked while the wheels are cast.
                JPH::BodyLockRead lock(physics.GetBodyLockInterfaceNoLock(), hit.mBodyID2);
                const JPH::Body* met = &lock.GetBody();
                if (met->IsSensor() || IsLimb(*met))
                {
                    // Nor does a wheel stand on a limp figure: it would
                    // press all its vehicle's weight onto a limb.
                    return;
                }
                JPH::Vec3 normal = -hit.mPenetrationAxis.Normalized();
                if (normal.GetY() < CosSteepest && met->GetShape()->GetSubType() != JPH::EShapeSubType::HeightField)
                {
                    // A wall, or the side of something: no ground of a
                    // wheel's. What the vehicle's own Colliders meet there
                    // stops it.
                    return;
                }
                UpdateEarlyOutFraction(earlyOut);
                body = met;
                subShape = hit.mSubShapeID2;
                contactPosition = shapeCast.mCenterOfMassStart.GetTranslation() + hit.mContactPointOn2;
                contactNormal = normal;
                fraction = hit.mFraction;
            }

            JPH::PhysicsSystem& physics;
            const JPH::RShapeCast& shapeCast;
            const JPH::Body* body = nullptr;
            JPH::SubShapeID subShape;
            JPH::RVec3 contactPosition;
            JPH::Vec3 contactNormal;
            float fraction = 0.0f;
        };

        Nearest nearest(system, cast);
        system.GetNarrowPhaseQueryNoLock().CastShape(cast, settings, cast.mCenterOfMassStart.GetTranslation(), nearest,
                                                     broadPhaseFilter, layerFilter, bodyFilter);
        if (nearest.body == nullptr)
        {
            return false;
        }
        outBody = const_cast<JPH::Body*>(nearest.body);
        outSubShape = nearest.subShape;
        outContactPosition = nearest.contactPosition;
        outContactNormal = nearest.contactNormal;
        outSuspensionLength = reach * nearest.fraction;
        return true;
    }

    // A step with no test for this wheel. Jolt's own puts the contact on
    // the plane the last test found, under the edge of the wheel's width,
    // and reads the spring from there: another point and another length
    // than the cast's, though nothing moved. Only a sleeping vehicle has
    // such steps (kSleepingWheelTestSteps), and its wheel stands as its
    // last test found it, so what a game reads of it (where it touches,
    // how far its spring is pressed) is the same at every step.
    void PredictContactProperties(JPH::PhysicsSystem& system, const JPH::VehicleConstraint& constraint,
                                  JPH::uint wheelIndex, JPH::RVec3Arg origin, JPH::Vec3Arg direction,
                                  const JPH::BodyID& vehicleBody, JPH::Body*& ioBody, JPH::SubShapeID& ioSubShape,
                                  JPH::RVec3& ioContactPosition, JPH::Vec3& ioContactNormal,
                                  float& ioSuspensionLength) const override
    {
        if (constraint.GetVehicleBody()->IsActive())
        {
            JPH::VehicleCollisionTesterCastCylinder::PredictContactProperties(
                system, constraint, wheelIndex, origin, direction, vehicleBody, ioBody, ioSubShape, ioContactPosition,
                ioContactNormal, ioSuspensionLength);
        }
    }

private:
    // Jolt's own rounding of the wheel's rim, and the steepest a wheel
    // stands on what is not the ground: 80 degrees from level, as Jolt's
    // other casts have it.
    static constexpr float ConvexRadiusFraction = 0.1f;
    static constexpr float CosSteepest = 0.17364818f;
};
} // namespace

PhysicsWorld::VehicleId PhysicsWorld::AddVehicle(const Vehicle& vehicle)
{
    const Implementation::Entry* entry = implementation->Find(vehicle.body);
    if (entry == nullptr || vehicle.wheels.empty())
    {
        return 0;
    }
    JPH::Body* body = implementation->system.GetBodyLockInterfaceNoLock().TryGetBody(entry->jolt);
    if (body == nullptr || !body->IsDynamic())
    {
        return 0;
    }
    float bodyMass = 1.0f / std::max(body->GetMotionProperties()->GetInverseMass(), 1.0e-6f);

    JPH::VehicleConstraintSettings settings;
    settings.mUp = JPH::Vec3::sAxisY();
    settings.mForward = -JPH::Vec3::sAxisZ();

    // Where each steered wheel stands from the line of the wheels that do
    // not steer (VehicleSpec::ackermann): the middle of those along the
    // vehicle is where the turn's centre lies abreast of.
    std::vector<SteeredWheel> steered;
    float steeredShare = std::isfinite(vehicle.ackermann) ? std::min(std::max(vehicle.ackermann, 0.0f), 1.0f) : 0.0f;
    if (steeredShare > 0.0f)
    {
        float fixedAlong = 0.0f;
        int fixedCount = 0;
        for (const Vehicle::Wheel& wheel : vehicle.wheels)
        {
            if (!wheel.steers)
            {
                fixedAlong += -wheel.position.z;
                ++fixedCount;
            }
        }
        if (fixedCount > 0)
        {
            fixedAlong /= static_cast<float>(fixedCount);
            for (std::size_t index = 0; index < vehicle.wheels.size(); ++index)
            {
                const Vehicle::Wheel& wheel = vehicle.wheels[index];
                if (wheel.steers)
                {
                    SteeredWheel one;
                    one.index = static_cast<int>(index);
                    one.ahead = -wheel.position.z - fixedAlong;
                    one.right = wheel.position.x;
                    steered.push_back(one);
                }
            }
        }
    }
    if (vehicle.maxLeanRadians < 3.14f)
    {
        settings.mMaxPitchRollAngle = std::max(vehicle.maxLeanRadians, 0.0f);
    }
    JPH::Ref<SteeredControllerSettings> controller = new SteeredControllerSettings();
    controller->steered = steered;
    controller->share = steered.empty() ? 0.0f : steeredShare;
    controller->maxSteerRadians = std::max(vehicle.maxSteerRadians, 0.0f);
    controller->mEngine.mMaxTorque = std::max(vehicle.maxEngineTorque, 0.0f);

    // The driven wheels in pairs across the vehicle, by how far along it
    // they are: each pair a differential, the engine shared among them.
    std::vector<int> driven;
    float brakeTorqueInAll = 0.0f;
    std::vector<float> hangs;
    for (std::size_t index = 0; index < vehicle.wheels.size(); ++index)
    {
        const Vehicle::Wheel& wheel = vehicle.wheels[index];
        JPH::Ref<JPH::WheelSettingsWV> made = new JPH::WheelSettingsWV();
        made->mPosition = ToJolt(wheel.position);
        made->mSuspensionDirection = -JPH::Vec3::sAxisY();
        made->mSteeringAxis = JPH::Vec3::sAxisY();
        made->mWheelUp = JPH::Vec3::sAxisY();
        made->mWheelForward = -JPH::Vec3::sAxisZ();
        made->mSuspensionMinLength = 0.0f;
        made->mSuspensionMaxLength = std::max(wheel.suspensionLength, 0.01f);
        made->mSuspensionSpring.mFrequency = std::max(wheel.suspensionFrequency, 0.1f);
        made->mSuspensionSpring.mDamping = std::max(wheel.suspensionDamping, 0.0f);
        made->mRadius = std::max(wheel.radius, 0.01f);
        made->mWidth = std::max(wheel.width, 0.01f);
        // Its turning's inertia: the wheels together a thousandth of what
        // the vehicle's mass holds along, and not Jolt's 0.9 kg m2 for any
        // wheel. Now that the wheels turn, a heavy wheel on a light vehicle
        // was a load its motor spun up (a Sands' Sand Kart of 450 kg 6 %
        // slower from rest), and a front wheel's brake too weak to stop it
        // turning in a step held it rolling at its best grip, where it had
        // slid: so a brake locks the wheels it locked, and the vehicle
        // gathers speed as it did while they never turned.
        made->mInertia = kWheelsInertiaShare * bodyMass * made->mRadius * made->mRadius /
                         static_cast<float>(vehicle.wheels.size());
        made->mMaxSteerAngle = wheel.steers ? vehicle.maxSteerRadians : 0.0f;
        float brakeTorque = std::max(vehicle.maxBrakeTorque, 0.0f);
        made->mMaxBrakeTorque = brakeTorque * std::max(wheel.brake, 0.0f);
        // Below 0, the hand brake a wheel always had: the wheels that do
        // not steer, with twice the brake's torque.
        made->mMaxHandBrakeTorque = (wheel.handBrake < 0.0f) ? (wheel.steers ? 0.0f : 2.0f * brakeTorque)
                                                             : brakeTorque * wheel.handBrake;
        // Its grip along, by its slip, and across, by the angle it slides
        // at (degrees to Jolt): none at none, its best, and what is left
        // once it slides.
        float gripSlip = 0.06f;
        float slideSlip = 0.2f;
        made->mLongitudinalFriction.Clear();
        made->mLongitudinalFriction.AddPoint(0.0f, 0.0f);
        made->mLongitudinalFriction.AddPoint(gripSlip, std::max(wheel.gripAlong, 0.0f));
        made->mLongitudinalFriction.AddPoint(slideSlip, std::max(wheel.slideAlong, 0.0f));
        float gripDegrees = std::max(wheel.gripDegrees, 0.1f);
        float slideDegrees = std::max(wheel.slideDegrees, gripDegrees + 0.1f);
        made->mLateralFriction.Clear();
        made->mLateralFriction.AddPoint(0.0f, 0.0f);
        made->mLateralFriction.AddPoint(gripDegrees, std::max(wheel.gripAcross, 0.0f));
        made->mLateralFriction.AddPoint(slideDegrees, std::max(wheel.slideAcross, 0.0f));
        settings.mWheels.push_back(JPH::Ref<JPH::WheelSettings>(made.GetPtr()));
        brakeTorqueInAll += made->mMaxBrakeTorque;
        hangs.push_back(made->mSuspensionMaxLength);
        if (wheel.drives)
        {
            driven.push_back(static_cast<int>(index));
        }
    }

    // The wheel across the vehicle from one: at the same place along it.
    auto across = [&vehicle](std::size_t first, const std::vector<bool>& isTaken)
    {
        for (std::size_t second = 0; second < vehicle.wheels.size(); ++second)
        {
            if (second != first && !isTaken[second] &&
                std::abs(vehicle.wheels[second].position.z - vehicle.wheels[first].position.z) < 0.05f)
            {
                return static_cast<int>(second);
            }
        }
        return -1;
    };

    std::vector<bool> isPaired(vehicle.wheels.size(), false);
    for (int first : driven)
    {
        if (isPaired[static_cast<std::size_t>(first)])
        {
            continue;
        }
        isPaired[static_cast<std::size_t>(first)] = true;
        int other = -1;
        for (int second : driven)
        {
            if (!isPaired[static_cast<std::size_t>(second)] &&
                std::abs(vehicle.wheels[static_cast<std::size_t>(second)].position.z -
                         vehicle.wheels[static_cast<std::size_t>(first)].position.z) < 0.05f)
            {
                other = second;
                isPaired[static_cast<std::size_t>(second)] = true;
                break;
            }
        }
        JPH::VehicleDifferentialSettings differential;
        bool firstIsLeft = other < 0 || vehicle.wheels[static_cast<std::size_t>(first)].position.x <
                                            vehicle.wheels[static_cast<std::size_t>(other)].position.x;
        differential.mLeftWheel = firstIsLeft ? first : other;
        differential.mRightWheel = firstIsLeft ? other : first;
        controller->mDifferentials.push_back(differential);
    }
    for (JPH::VehicleDifferentialSettings& differential : controller->mDifferentials)
    {
        differential.mEngineTorqueRatio = 1.0f / static_cast<float>(controller->mDifferentials.size());
    }

    // A bar against roll across each axle that asks for one.
    std::vector<bool> isBarred(vehicle.wheels.size(), false);
    for (std::size_t first = 0; first < vehicle.wheels.size(); ++first)
    {
        if (isBarred[first])
        {
            continue;
        }
        int other = across(first, isBarred);
        if (other < 0)
        {
            continue;
        }
        isBarred[first] = true;
        isBarred[static_cast<std::size_t>(other)] = true;
        // A bar is asked as a share of its wheel's own spring. Jolt takes a
        // number it adds, times the difference in the two suspensions and
        // the step, to the spring's bias: a push of that times what the
        // soft spring weighs in the solver, step (damping + step
        // stiffness), which for a spring asked by its frequency f and its
        // damping d is its stiffness times step (2 d + step w) / w, w = 2
        // pi f. So the share is turned into Jolt's number by the inverse,
        // which leaves the vehicle's mass and the step out of what a game
        // writes. (Jolt's own 1000 is about one spring's worth here.)
        auto barOf = [](const Vehicle::Wheel& wheel)
        {
            float step = World::FixedTimestep / static_cast<float>(kCollisionSteps);
            float swing = 2.0f * JPH::JPH_PI * std::max(wheel.suspensionFrequency, 0.1f);
            float damping = std::max(wheel.suspensionDamping, 0.0f);
            return std::max(wheel.antiRoll, 0.0f) * swing / (step * (2.0f * damping + step * swing));
        };
        float stiffness = 0.5f * (barOf(vehicle.wheels[first]) + barOf(vehicle.wheels[static_cast<std::size_t>(other)]));
        if (stiffness <= 0.0f)
        {
            continue;
        }
        JPH::VehicleAntiRollBar bar;
        bool firstIsLeft = vehicle.wheels[first].position.x < vehicle.wheels[static_cast<std::size_t>(other)].position.x;
        bar.mLeftWheel = firstIsLeft ? static_cast<int>(first) : other;
        bar.mRightWheel = firstIsLeft ? other : static_cast<int>(first);
        bar.mStiffness = stiffness;
        settings.mAntiRollBars.push_back(bar);
    }

    float drivenRadius = driven.empty() ? 0.3f
                                        : std::max(vehicle.wheels[static_cast<std::size_t>(driven.front())].radius, 0.01f);
    bool hasMotor = vehicle.topSpeed > 0.0f && !driven.empty();
    if (hasMotor)
    {
        // A top speed asked: the pedal is a push at the driven wheels
        // (DriveVehicle), and Jolt's engine gives none. Its engine and
        // clutch turn a light wheel to the engine's fastest within a step
        // whenever the torque is more than the step's worth of the wheel's
        // inertia, and what reaches the ground is then that inertia's
        // reaction and not the torque: a jeep asked 18 m/s with a drag of
        // 0.45 a second stood at 13.5 on it, its wheels turning for 18.
        controller->mEngine.mMaxTorque = 0.0f;
    }
    settings.mController = controller;

    JPH::Ref<JPH::VehicleConstraint> constraint = new JPH::VehicleConstraint(*body, settings);
    int sceneLayer = std::min(std::max(vehicle.layer, 0), MaximumLayers - 1);
    constraint->SetVehicleCollisionTester(new WheelCast(ObjectLayerOf(sceneLayer, BodyClass::Moving)));
    constraint->SetNumStepsBetweenCollisionTestInactive(kSleepingWheelTestSteps);
    // Awake, a wheel is tested once in as many collision steps as the
    // vehicle at its top speed takes to roll a quarter of its smallest
    // wheel's radius, four at the most and Jolt's own between two tests
    // (the contact kept on the plane the last one found): a wheel is tested
    // by how far it rolls for its size, not by the clock alone.
    float smallestRadius = 0.0f;
    for (const Vehicle::Wheel& wheel : vehicle.wheels)
    {
        float radius = std::max(wheel.radius, 0.01f);
        smallestRadius = (smallestRadius > 0.0f) ? std::min(smallestRadius, radius) : radius;
    }
    if (vehicle.topSpeed > 0.0f && smallestRadius > 0.0f)
    {
        float rolledAStep = vehicle.topSpeed * World::FixedTimestep / static_cast<float>(kCollisionSteps);
        int steps = static_cast<int>(kAwakeWheelTestRadii * smallestRadius / rolledAStep);
        constraint->SetNumStepsBetweenCollisionTestActive(
            static_cast<JPH::uint>(std::min(std::max(steps, 1), kMostAwakeWheelTestSteps)));
    }

    // A tyre's grip on what it stands on: Jolt's own, the geometric mean of
    // the tyre's and that body's friction, times the game's scale for the
    // wheel.
    std::shared_ptr<std::vector<std::pair<float, float>>> grips =
        std::make_shared<std::vector<std::pair<float, float>>>(vehicle.wheels.size(), std::make_pair(1.0f, 1.0f));
    constraint->SetCombineFriction(
        [grips](JPH::uint wheelIndex, float& ioLongitudinalFriction, float& ioLateralFriction, const JPH::Body& ground,
                const JPH::SubShapeID&)
        {
            float groundFriction = ground.GetFriction();
            std::pair<float, float> scale = (wheelIndex < grips->size()) ? (*grips)[wheelIndex]
                                                                         : std::make_pair(1.0f, 1.0f);
            ioLongitudinalFriction = std::sqrt(ioLongitudinalFriction * groundFriction) * scale.first;
            ioLateralFriction = std::sqrt(ioLateralFriction * groundFriction) * scale.second;
        });
    implementation->system.AddConstraint(constraint);
    implementation->system.AddStepListener(constraint);

    VehicleId number = implementation->nextVehicleId;
    ++implementation->nextVehicleId;
    Implementation::HeldVehicle held;
    held.constraint = constraint;
    held.body = vehicle.body;
    JPH::StateRecorderImpl made;
    constraint->SaveState(made);
    held.madeState = made.GetData();
    // Jolt begins its count of steps at a hash of the body's index, which is
    // wherever its list had room when the vehicle was made, and the count
    // says on which steps each wheel is tested: so the same vehicle made
    // again would test its wheels on other steps. The count is the last
    // thing its state holds, and is begun at nought.
    if (held.madeState.size() >= sizeof(JPH::uint32))
    {
        const JPH::uint32 begun = 0;
        held.madeState.replace(held.madeState.size() - sizeof(JPH::uint32), sizeof(JPH::uint32),
                               reinterpret_cast<const char*>(&begun), sizeof(JPH::uint32));
        JPH::StateRecorderImpl begunAtNought;
        begunAtNought.WriteBytes(held.madeState.data(), held.madeState.size());
        begunAtNought.Rewind();
        constraint->RestoreState(begunAtNought);
    }
    held.grips = grips;
    held.drag = std::max(vehicle.drag, 0.0f);
    // The rolling drag as a touch of every brake: the torque that slows
    // the vehicle by it, as a share of what all its brakes hold with.
    if (vehicle.rollingDrag > 0.0f && brakeTorqueInAll > 0.0f)
    {
        held.rollingBrake = std::min(bodyMass * vehicle.rollingDrag * drivenRadius / brakeTorqueInAll, 1.0f);
    }
    held.hangs = hangs;
    held.hasMotor = hasMotor;
    held.topSpeed = vehicle.topSpeed;
    held.wheelTorque = std::max(vehicle.maxEngineTorque, 0.0f);
    held.fullTorqueTo = std::min(std::max(vehicle.fullTorqueTo, 0.0f), 0.97f);
    held.torqueAtTopSpeed = std::min(std::max(vehicle.torqueAtTopSpeed, 0.0f), 1.0f);
    held.reverseSpeed = std::min(std::max(vehicle.reverseSpeed, 0.0f), 1.0f);
    held.driven = driven;
    for (const Vehicle::Wheel& wheel : vehicle.wheels)
    {
        held.radii.push_back(std::max(wheel.radius, 0.01f));
        held.gripsAlong.push_back(std::max(wheel.gripAlong, 0.0f));
    }
    implementation->vehicles.emplace(number, held);
    return number;
}

void PhysicsWorld::RemoveVehicle(VehicleId vehicle)
{
    auto found = implementation->vehicles.find(vehicle);
    if (found == implementation->vehicles.end())
    {
        return;
    }
    implementation->system.RemoveStepListener(found->second.constraint);
    implementation->system.RemoveConstraint(found->second.constraint);
    implementation->vehicles.erase(found);
}

bool PhysicsWorld::HasVehicle(VehicleId vehicle) const
{
    return implementation->vehicles.count(vehicle) != 0;
}

void PhysicsWorld::DriveVehicle(VehicleId vehicle, float throttle, float steering, float brake, bool handbrake)
{
    auto found = implementation->vehicles.find(vehicle);
    if (found == implementation->vehicles.end())
    {
        return;
    }
    auto clamped = [](float value, float low, float high)
    {
        return std::isfinite(value) ? std::min(std::max(value, low), high) : 0.0f;
    };
    JPH::WheeledVehicleController* controller =
        static_cast<JPH::WheeledVehicleController*>(found->second.constraint->GetController());
    float forward = clamped(throttle, -1.0f, 1.0f);
    float right = clamped(steering, -1.0f, 1.0f);
    float held = clamped(brake, 0.0f, 1.0f);
    const Implementation::Entry* entry = implementation->Find(found->second.body);
    const JPH::Body* chassis =
        (entry != nullptr) ? implementation->system.GetBodyLockInterfaceNoLock().TryGetBody(entry->jolt) : nullptr;
    JPH::Vec3 ahead = (chassis != nullptr) ? chassis->GetRotation() * (-JPH::Vec3::sAxisZ()) : -JPH::Vec3::sAxisZ();
    float speedAhead = (chassis != nullptr) ? chassis->GetLinearVelocity().Dot(ahead) : 0.0f;

    // The rolling drag: slower than kRollsFreeFrom, or under the driver's
    // foot, a touch of every brake, which holds a vehicle standing on a
    // slope. Faster, with no foot on the brake, a push against it where each
    // wheel stands (below), and the wheels free to turn: a brake of any
    // torque holds a wheel that is not turning (Jolt locks one whose brake
    // is more than its turning's worth in a step, and a standing wheel has
    // none), so a vehicle always under it slid on wheels that never turned
    // and drew them so. A vehicle with a motor of its own gives Jolt's
    // engine no pedal: its gearbox stays out of gear and its wheels roll.
    bool rollsFree = held <= 0.0f && std::abs(speedAhead) >= kRollsFreeFrom;
    controller->SetDriverInput(found->second.hasMotor ? 0.0f : forward, right,
                               rollsFree ? 0.0f : std::min(held + found->second.rollingBrake, 1.0f),
                               handbrake ? 1.0f : 0.0f);
    if (entry == nullptr)
    {
        return;
    }
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    // A parked vehicle sleeps: a driver's foot wakes it.
    if (forward != 0.0f || right != 0.0f)
    {
        bodyInterface.ActivateBody(entry->jolt);
    }
    if (chassis == nullptr || !chassis->IsDynamic())
    {
        return;
    }
    const JPH::VehicleConstraint& constraint = *found->second.constraint;
    float stepOfTheSolver = World::FixedTimestep / static_cast<float>(kCollisionSteps);

    // Its rolling drag rolling free, for the step about to be taken: at
    // each wheel on the ground, the force its share of the brake would
    // have slowed it with (that torque over the wheel's radius), against
    // the way the ground goes by under it, by no more than its tyre grips
    // with there; added without waking it, as its drag below. Not at a
    // wheel its hand brake holds: there its brake took it, within what the
    // tyre grips with, and the two together slid no further.
    const Implementation::HeldVehicle& rolled = found->second;
    if (rollsFree && rolled.rollingBrake > 0.0f && bodyInterface.IsActive(entry->jolt))
    {
        for (JPH::uint index = 0; index < constraint.GetWheels().size(); ++index)
        {
            const JPH::WheelWV* wheel = static_cast<const JPH::WheelWV*>(constraint.GetWheel(index));
            std::size_t place = static_cast<std::size_t>(index);
            if (!wheel->HasContact() || place >= rolled.radii.size() ||
                (handbrake && wheel->GetSettings()->mMaxHandBrakeTorque > 0.0f))
            {
                continue;
            }
            float force = rolled.rollingBrake * wheel->GetSettings()->mMaxBrakeTorque / rolled.radii[place];
            float carried = std::max(wheel->GetSuspensionLambda(), 0.0f) / stepOfTheSolver;
            float groundFriction = bodyInterface.GetFriction(wheel->GetContactBodyID());
            std::pair<float, float> scale = (rolled.grips != nullptr && place < rolled.grips->size())
                                                ? (*rolled.grips)[place]
                                                : std::make_pair(1.0f, 1.0f);
            float gripAlong = (place < rolled.gripsAlong.size()) ? rolled.gripsAlong[place] : 1.0f;
            float grip = std::sqrt(std::max(gripAlong * groundFriction, 0.0f)) * scale.first;
            force = std::min(force, grip * carried);
            JPH::Vec3 along = wheel->GetContactLongitudinal();
            float goingBy = (chassis->GetPointVelocity(wheel->GetContactPosition()) - wheel->GetContactPointVelocity())
                                .Dot(along);
            if (force <= 0.0f || goingBy == 0.0f)
            {
                continue;
            }
            bodyInterface.AddForce(entry->jolt, along * ((goingBy > 0.0f) ? -force : force),
                                   wheel->GetContactPosition(), JPH::EActivation::DontActivate);
        }
    }

    // Its drag, for the step about to be taken: against its speed along its
    // own facing, and nothing to one asleep. Added without waking it: a
    // force that wakes also starts an awake body's time to sleep again
    // (Jolt's ActivateBodyInternal), and a vehicle with a drag then stood
    // awake for good.
    if (found->second.drag > 0.0f && bodyInterface.IsActive(entry->jolt))
    {
        float mass = 1.0f / std::max(chassis->GetMotionProperties()->GetInverseMass(), 1.0e-6f);
        bodyInterface.AddForce(entry->jolt, ahead * (-found->second.drag * speedAhead * mass),
                               JPH::EActivation::DontActivate);
    }

    // Its motor, for the same step: the pedal's share of the torque its
    // curve leaves at this speed, split among the driven wheels that stand
    // on something, each pushing the chassis where it stands, the way it
    // points, by no more than its tyre grips with there.
    const Implementation::HeldVehicle& motor = found->second;
    if (!motor.hasMotor || forward == 0.0f)
    {
        return;
    }
    float top = (forward > 0.0f) ? motor.topSpeed : motor.topSpeed * motor.reverseSpeed;
    float speedThatWay = (forward > 0.0f) ? speedAhead : -speedAhead;
    float share = (top > 0.0f) ? std::max(speedThatWay, 0.0f) / top : 1.0f;
    // Full to a share of the top, down to a share of itself just short of
    // it, and none at it.
    constexpr float kPushEndsFrom = 0.98f;
    float fullTo = std::min(motor.fullTorqueTo, kPushEndsFrom - 0.01f);
    float push = 1.0f;
    if (share >= 1.0f)
    {
        push = 0.0f;
    }
    else if (share > kPushEndsFrom)
    {
        push = motor.torqueAtTopSpeed * (1.0f - share) / (1.0f - kPushEndsFrom);
    }
    else if (share > fullTo)
    {
        push = 1.0f + (motor.torqueAtTopSpeed - 1.0f) * (share - fullTo) / (kPushEndsFrom - fullTo);
    }
    if (push <= 0.0f || motor.driven.empty())
    {
        return;
    }
    float torqueEach = std::abs(forward) * push * motor.wheelTorque / static_cast<float>(motor.driven.size());
    for (int index : motor.driven)
    {
        const JPH::WheelWV* wheel = static_cast<const JPH::WheelWV*>(constraint.GetWheel(static_cast<JPH::uint>(index)));
        if (!wheel->HasContact())
        {
            continue;
        }
        std::size_t place = static_cast<std::size_t>(index);
        float force = torqueEach / motor.radii[place];
        // What the tyre carries, from the spring's last push, times what
        // it grips with at its best on this ground, the game's scale in it.
        float carried = std::max(wheel->GetSuspensionLambda(), 0.0f) / stepOfTheSolver;
        float groundFriction = bodyInterface.GetFriction(wheel->GetContactBodyID());
        std::pair<float, float> scale = (motor.grips != nullptr && place < motor.grips->size())
                                            ? (*motor.grips)[place]
                                            : std::make_pair(1.0f, 1.0f);
        float grip = std::sqrt(std::max(motor.gripsAlong[place] * groundFriction, 0.0f)) * scale.first;
        force = std::min(force, grip * carried);
        JPH::Vec3 along = wheel->GetContactLongitudinal() * ((forward > 0.0f) ? 1.0f : -1.0f);
        bodyInterface.AddForce(entry->jolt, along * force, wheel->GetContactPosition());
    }
}

void PhysicsWorld::SetWheelGrip(VehicleId vehicle, int wheel, float along, float across)
{
    auto found = implementation->vehicles.find(vehicle);
    if (found == implementation->vehicles.end() || found->second.grips == nullptr || wheel < 0 ||
        static_cast<std::size_t>(wheel) >= found->second.grips->size() || !std::isfinite(along) ||
        !std::isfinite(across))
    {
        return;
    }
    (*found->second.grips)[static_cast<std::size_t>(wheel)] = std::make_pair(std::max(along, 0.0f),
                                                                             std::max(across, 0.0f));
}

bool PhysicsWorld::ReadVehicle(VehicleId vehicle, std::vector<WheelState>& outWheels, float& outSpeed,
                               float* outSideSpeed) const
{
    outWheels.clear();
    auto found = implementation->vehicles.find(vehicle);
    const Implementation::Entry* entry =
        (found != implementation->vehicles.end()) ? implementation->Find(found->second.body) : nullptr;
    if (entry == nullptr)
    {
        return false;
    }
    const JPH::VehicleConstraint& constraint = *found->second.constraint;
    for (JPH::uint index = 0; index < constraint.GetWheels().size(); ++index)
    {
        // A wheel rolls about its own X and stands along its own Y.
        JPH::Mat44 placed = constraint.GetWheelLocalTransform(index, JPH::Vec3::sAxisX(), JPH::Vec3::sAxisY());
        WheelState state;
        state.position = FromJolt(placed.GetTranslation());
        state.rotation = FromJolt(placed.GetQuaternion());
        const JPH::WheelWV* wheel = static_cast<const JPH::WheelWV*>(constraint.GetWheel(index));
        state.hasContact = wheel->HasContact();
        if (state.hasContact)
        {
            state.contactPoint = FromJolt(JPH::Vec3(wheel->GetContactPosition()));
            state.contactNormal = FromJolt(wheel->GetContactNormal());
            auto met = implementation->byJolt.find(wheel->GetContactBodyID().GetIndexAndSequenceNumber());
            if (met != implementation->byJolt.end())
            {
                Hit named;
                implementation->NameHit(met->second, wheel->GetContactSubShapeID(), named);
                state.contactBody = named.body;
                state.contactOwner = named.owner;
            }
            float hang = (index < found->second.hangs.size()) ? found->second.hangs[index] : 0.0f;
            state.pressedMetres = std::max(hang - wheel->GetSuspensionLength(), 0.0f);
            state.slipAlong = wheel->mLongitudinalSlip;
            state.slipAcross = wheel->mLateralSlip;
        }
        state.angularVelocity = wheel->GetAngularVelocity();
        // Jolt's is positive to the left.
        state.steerRadians = -wheel->GetSteerAngle();
        outWheels.push_back(state);
    }
    const JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    JPH::Quat turned = bodyInterface.GetRotation(entry->jolt);
    JPH::Vec3 velocity = bodyInterface.GetLinearVelocity(entry->jolt);
    outSpeed = velocity.Dot(turned * (-JPH::Vec3::sAxisZ()));
    if (outSideSpeed != nullptr)
    {
        *outSideSpeed = velocity.Dot(turned * JPH::Vec3::sAxisX());
    }
    return true;
}

PhysicsWorld::CharacterId PhysicsWorld::AddCharacter(const Character& character)
{
    float radius = std::max(character.radius, 0.02f);
    float halfHeightOfCylinder = std::max(character.halfHeight - radius, 0.0f);
    JPH::ShapeRefC shape;
    if (halfHeightOfCylinder > kSmallestHalfExtent)
    {
        shape = new JPH::CapsuleShape(halfHeightOfCylinder, radius);
    }
    else
    {
        shape = new JPH::SphereShape(radius);
    }
    int sceneLayer = std::min(std::max(character.layer, 0), MaximumLayers - 1);

    BodyId bodyNumber = implementation->nextBodyId;
    JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings();
    settings->mShape = shape;
    settings->mMaxSlopeAngle = character.slopeLimitRadians;
    settings->mMass = std::max(character.mass, World::MinimumMass);
    settings->mMaxStrength = std::max(character.pushForce, 0.0f);
    // What is under its lower round end holds it up; what is beside it
    // does not.
    settings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), halfHeightOfCylinder);
    // The body others meet it as: what falls on it, and a ray.
    settings->mInnerBodyShape = shape;
    int bodyLayer = (character.bodyLayer >= 0) ? std::min(character.bodyLayer, MaximumLayers - 1) : sceneLayer;
    settings->mInnerBodyLayer = ObjectLayerOf(bodyLayer, BodyClass::Moving);
    JPH::Ref<JPH::CharacterVirtual> made = new JPH::CharacterVirtual(
        settings, JPH::RVec3(ToJolt(character.position)), JPH::Quat::sIdentity(), bodyNumber,
        &implementation->system);
    implementation->stillCarrier.system = &implementation->system;
    made->SetListener(&implementation->stillCarrier);

    CharacterId number = implementation->nextCharacterId;
    ++implementation->nextCharacterId;
    Implementation::HeldCharacter held;
    held.character = made;
    held.layer = sceneLayer;
    held.stepHeight = std::max(character.stepHeight, 0.0f);
    JPH::BodyID inner = made->GetInnerBodyID();
    if (!inner.IsInvalid())
    {
        ++implementation->nextBodyId;
        held.body = bodyNumber;
        implementation->system.GetBodyInterfaceNoLock().SetUserData(inner, bodyNumber);
        Implementation::Entry entry;
        entry.jolt = inner;
        entry.owner = character.owner;
        entry.motion = PhysicsBody::Motion::Kinematic;
        implementation->bodies.emplace(bodyNumber, entry);
        implementation->byJolt.emplace(inner.GetIndexAndSequenceNumber(), bodyNumber);
    }
    implementation->characters.emplace(number, held);
    return number;
}

void PhysicsWorld::RemoveCharacter(CharacterId character)
{
    auto found = implementation->characters.find(character);
    if (found == implementation->characters.end())
    {
        return;
    }
    const Implementation::Entry* entry = implementation->Find(found->second.body);
    if (entry != nullptr)
    {
        implementation->ForgetPairsOf(found->second.body, true);
        implementation->RemoveJointsOf(found->second.body);
        implementation->byJolt.erase(entry->jolt.GetIndexAndSequenceNumber());
        implementation->bodies.erase(found->second.body);
    }
    // The character's own end takes its inner body out of the world.
    implementation->characters.erase(found);
}

void PhysicsWorld::SetCharacterPosition(CharacterId character, const glm::vec3& position)
{
    auto found = implementation->characters.find(character);
    if (found != implementation->characters.end())
    {
        found->second.character->SetPosition(JPH::RVec3(ToJolt(position)));
    }
}

void PhysicsWorld::SetCharacterClimb(CharacterId character, float slopeLimitRadians, float stepHeight)
{
    auto found = implementation->characters.find(character);
    if (found != implementation->characters.end())
    {
        found->second.character->SetMaxSlopeAngle(slopeLimitRadians);
        found->second.stepHeight = std::max(stepHeight, 0.0f);
    }
}

PhysicsWorld::BodyId PhysicsWorld::CharacterBody(CharacterId character) const
{
    auto found = implementation->characters.find(character);
    return (found != implementation->characters.end()) ? found->second.body : 0;
}

namespace
{
    // How far under a carried character its carrier is looked for after a
    // step (Step).
    constexpr float kCarriedDownMetres = 0.1f;

    // What a step up a stair is made against: everything but the bodies the
    // character's push moves, none of which is a stair or a stair's floor.
    class NotMovedByPush final : public JPH::BodyFilter
    {
    public:
        explicit NotMovedByPush(float pushedInverseMass) : pushedInverseMass(pushedInverseMass) {}

        bool ShouldCollideLocked(const JPH::Body& body) const override
        {
            return !IsMovedByPush(body, pushedInverseMass);
        }

    private:
        float pushedInverseMass;
    };

    // A character's move for a step: Jolt's CharacterVirtual::ExtendedUpdate
    // made of its own parts (the update, the step down that keeps it on a
    // floor it walks off, the step up a stair), with one thing changed. A
    // body the character's push moves is no stair: what stops it against
    // such a body is pushed, as the update does at every touch, and is not
    // stepped up onto. Jolt takes any steep face it is stopped by for a
    // stair, so a character walked up onto a cone of 2 kg and 0.4 m and
    // over it, its weight holding the cone where it stood (Sands' G87 n2).
    void MoveCharacterWithStairs(JPH::CharacterVirtual& walker, JPH::PhysicsSystem& system, float seconds,
                                 JPH::Vec3Arg gravity, const JPH::CharacterVirtual::ExtendedUpdateSettings& settings,
                                 const JPH::BroadPhaseLayerFilter& broadPhaseFilter,
                                 const JPH::ObjectLayerFilter& layerFilter, JPH::TempAllocator& memory)
    {
        const JPH::BodyFilter everyBody;
        const JPH::ShapeFilter everyShape;
        walker.StartTrackingContactChanges();

        const JPH::Vec3 up = walker.GetUp();
        const JPH::Vec3 desired = walker.GetLinearVelocity();
        walker.SetLinearVelocity(walker.CancelVelocityTowardsSteepSlopes(desired));
        const JPH::RVec3 from = walker.GetPosition();
        bool leftTheGround = walker.IsSupported();

        walker.Update(seconds, gravity, broadPhaseFilter, layerFilter, everyBody, everyShape, memory);

        if (walker.IsSupported())
        {
            leftTheGround = false;
        }
        if (leftTheGround && !settings.mStickToFloorStepDown.IsNearZero())
        {
            const float rise = JPH::Vec3(walker.GetPosition() - from).Dot(up) / seconds;
            if (rise <= 1.0e-6f)
            {
                walker.StickToFloor(settings.mStickToFloorStepDown, broadPhaseFilter, layerFilter, everyBody, everyShape,
                                    memory);
            }
        }

        JPH::Vec3 wantedStep = desired * seconds;
        wantedStep -= wantedStep.Dot(up) * up;
        const float wantedLength = wantedStep.Length();
        if (!settings.mWalkStairsStepUp.IsNearZero() && wantedLength > 0.0f && walker.IsSupported())
        {
            // How far it went the way it was going, against how far it was
            // to go.
            const JPH::Vec3 forward = wantedStep / wantedLength;
            const float madeLength = std::max(0.0f, JPH::Vec3(walker.GetPosition() - from).Dot(forward));
            const JPH::Vec3 across = desired - desired.Dot(up) * up;
            if (madeLength + 1.0e-4f < wantedLength && !across.IsNearZero(1.0e-6f))
            {
                const float strength = walker.GetMaxStrength();
                const float pushedInverseMass =
                    (strength > 0.0f) ? system.GetGravity().Length() / strength : std::numeric_limits<float>::max();
                // The steep faces it is pushing into that are not bodies its
                // push moves: any one makes this a stair, and the one most
                // against its way is the way the step is tried.
                bool isAtStair = false;
                JPH::Vec3 stairWay = forward;
                float mostAgainst = settings.mWalkStairsCosAngleForwardContact;
                const JPH::BodyLockInterface& bodies = system.GetBodyLockInterfaceNoLock();
                for (const JPH::CharacterContact& contact : walker.GetActiveContacts())
                {
                    if (!contact.mHadCollision || contact.mWasDiscarded || !walker.IsSlopeTooSteep(contact.mSurfaceNormal))
                    {
                        continue;
                    }
                    const JPH::Body* body = contact.mBodyB.IsInvalid() ? nullptr : bodies.TryGetBody(contact.mBodyB);
                    if (body != nullptr && IsMovedByPush(*body, pushedInverseMass))
                    {
                        continue;
                    }
                    if (contact.mSurfaceNormal.Dot(across - contact.mLinearVelocity) < 0.0f)
                    {
                        isAtStair = true;
                    }
                    if (contact.mSurfaceNormal.Dot(desired - contact.mLinearVelocity) < 0.0f)
                    {
                        JPH::Vec3 way = contact.mSurfaceNormal.Dot(up) * up - contact.mSurfaceNormal;
                        const float wayLength = way.Length();
                        if (wayLength > 1.0e-6f)
                        {
                            way /= wayLength;
                            const float against = way.Dot(forward);
                            if (against > mostAgainst)
                            {
                                stairWay = way;
                                mostAgainst = against;
                            }
                        }
                    }
                }
                if (isAtStair)
                {
                    const JPH::Vec3 stepForward =
                        stairWay * std::max(settings.mWalkStairsMinStepForward, wantedLength - madeLength);
                    const JPH::Vec3 stepForwardTest = stairWay * settings.mWalkStairsStepForwardTest;
                    const NotMovedByPush stairBodies(pushedInverseMass);
                    walker.WalkStairs(seconds, settings.mWalkStairsStepUp, stepForward, stepForwardTest,
                                      settings.mWalkStairsStepDownExtra, broadPhaseFilter, layerFilter, stairBodies,
                                      everyShape, memory);
                }
            }
        }

        walker.FinishTrackingContactChanges();
    }
}

void PhysicsWorld::MoveCharacter(CharacterId character, const glm::vec3& wanted, bool isLaunched, bool useGravity,
                                 float seconds, CharacterState& outState)
{
    auto found = implementation->characters.find(character);
    if (found == implementation->characters.end() || seconds <= 0.0f)
    {
        return;
    }
    Runtime& shared = AcquireRuntime();
    JPH::CharacterVirtual& walker = *found->second.character;
    JPH::Vec3 gravity = implementation->system.GetGravity();

    // On ground and not leaving it, it goes with the ground and across it as
    // asked; off it, or sent up, it keeps the upward speed it holds.
    implementation->stillCarrier.still = JPH::BodyID();
    walker.UpdateGroundVelocity();
    JPH::Vec3 ground = walker.GetGroundVelocity();
    bool isOnGround = walker.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    JPH::Vec3 velocity;
    found->second.carriedBy = JPH::BodyID();
    if (walker.GetGroundState() != JPH::CharacterBase::EGroundState::InAir)
    {
        found->second.inherited = JPH::Vec3(ground.GetX(), 0.0f, ground.GetZ());
    }
    const bool isStanding = isOnGround && (!isLaunched || wanted.y - ground.GetY() < 0.1f);
    if (isStanding)
    {
        velocity = ground + JPH::Vec3(wanted.x, 0.0f, wanted.z);
        // Standing on a body that moves, it is carried: where it stands on
        // that body is kept for the step to put it where that place goes.
        JPH::BodyID under = walker.GetGroundBodyID();
        const JPH::Body* carrier =
            under.IsInvalid() ? nullptr : implementation->system.GetBodyLockInterfaceNoLock().TryGetBody(under);
        if (carrier != nullptr && !carrier->IsStatic())
        {
            found->second.carriedBy = under;
            found->second.carriedFrom = walker.GetPosition();
            found->second.carriedLocal = JPH::Vec3(carrier->GetWorldTransform().Inversed() * walker.GetPosition());
            // Its move is across that body, which stands still for it
            // (StillCarrier); the step gives it the body's own motion.
            velocity = JPH::Vec3(wanted.x, 0.0f, wanted.z);
            implementation->stillCarrier.still = under;
        }
    }
    else
    {
        velocity = found->second.inherited + JPH::Vec3(wanted.x, wanted.y, wanted.z);
    }
    // It falls while nothing holds it up. On ground it can stand on it is
    // held: a step's fall given to it there would be turned down the slope
    // by the ground, and one who stands on a dune's face would creep down
    // it (7 cm a second on 31 degrees). Going down a slope or a step it is
    // kept on the ground by the step down below.
    if (useGravity && !isStanding)
    {
        velocity += gravity * seconds;
    }
    walker.SetLinearVelocity(velocity);

    JPH::CharacterVirtual::ExtendedUpdateSettings update;
    update.mWalkStairsStepUp = JPH::Vec3(0.0f, found->second.stepHeight, 0.0f);
    update.mStickToFloorStepDown = JPH::Vec3(0.0f, -std::max(found->second.stepHeight, 0.1f), 0.0f);
    JPH::ObjectLayer layer = ObjectLayerOf(found->second.layer, BodyClass::Moving);
    MoveCharacterWithStairs(walker, implementation->system, seconds, useGravity ? gravity : JPH::Vec3::sZero(), update,
                            implementation->system.GetDefaultBroadPhaseLayerFilter(layer),
                            implementation->system.GetDefaultLayerFilter(layer), *shared.stepMemory);
    implementation->stillCarrier.still = JPH::BodyID();

    // Its velocity in the world: across its carrier, and with it.
    const bool isCarried = !found->second.carriedBy.IsInvalid();
    outState.position = FromJolt(JPH::Vec3(walker.GetPosition()));
    outState.velocity = FromJolt(walker.GetLinearVelocity() + (isCarried ? ground : JPH::Vec3::sZero()));
    outState.isGrounded = walker.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    outState.groundNormal = FromJolt(walker.GetGroundNormal());

    // What it is on, named as a hit is: a ground in tiles by its tile.
    JPH::BodyID groundId = walker.GetGroundBodyID();
    JPH::SubShapeID groundPart = walker.GetGroundSubShapeID();
    // Carried, it is told as standing on what carries it though its move
    // across that body left the body's face (down a deck that is tipped):
    // the step puts it where its place there went and sets it down (Step).
    const bool isKeptOn = !outState.isGrounded && isCarried;
    if (isKeptOn)
    {
        outState.isGrounded = true;
        outState.groundNormal = glm::vec3(0.0f, 1.0f, 0.0f);
        groundId = found->second.carriedBy;
        groundPart = JPH::SubShapeID();
    }
    if (!groundId.IsInvalid())
    {
        auto met = implementation->byJolt.find(groundId.GetIndexAndSequenceNumber());
        if (met != implementation->byJolt.end())
        {
            Hit named;
            implementation->NameHit(met->second, groundPart, named);
            outState.groundBody = named.body;
            outState.groundOwner = named.owner;
        }
        outState.groundVelocity = FromJolt(isCarried ? ground : walker.GetGroundVelocity());
    }
    // And the moving body that came at it fastest: a contact's normal points
    // at the character, so the body's velocity along it is its speed towards
    // the character. What it stands on is none: a deck that rises under it
    // comes at it from below, and carries it.
    for (const JPH::CharacterContact& contact : walker.GetActiveContacts())
    {
        if (!contact.mHadCollision || contact.mWasDiscarded || contact.mIsSensorB || contact.mBodyB.IsInvalid() ||
            contact.mMotionTypeB == JPH::EMotionType::Static || contact.mBodyB == groundId)
        {
            continue;
        }
        float speed = contact.mLinearVelocity.Dot(contact.mContactNormal);
        if (speed <= outState.shoveSpeed)
        {
            continue;
        }
        auto met = implementation->byJolt.find(contact.mBodyB.GetIndexAndSequenceNumber());
        if (met == implementation->byJolt.end())
        {
            continue;
        }
        Hit named;
        implementation->NameHit(met->second, contact.mSubShapeIDB, named);
        outState.shoveBody = named.body;
        outState.shoveOwner = named.owner;
        outState.shoveVelocity = FromJolt(contact.mLinearVelocity);
        outState.shoveSpeed = speed;
    }
    WriteWhatWasSaid();
}

bool PhysicsWorld::CharacterPosition(CharacterId character, glm::vec3& outPosition) const
{
    auto found = implementation->characters.find(character);
    if (found == implementation->characters.end())
    {
        return false;
    }
    outPosition = FromJolt(JPH::Vec3(found->second.character->GetPosition()));
    return true;
}

PhysicsWorld::JointId PhysicsWorld::AddJoint(const Joint& joint)
{
    const Implementation::Entry* first = implementation->Find(joint.first);
    const Implementation::Entry* second = implementation->Find(joint.second);
    if (first == nullptr || (joint.second != 0 && second == nullptr) || joint.first == joint.second)
    {
        return 0;
    }
    const JPH::BodyLockInterfaceNoLock& bodies = implementation->system.GetBodyLockInterfaceNoLock();
    JPH::Body* firstBody = bodies.TryGetBody(first->jolt);
    JPH::Body* secondBody = (second != nullptr) ? bodies.TryGetBody(second->jolt) : &JPH::Body::sFixedToWorld;
    if (firstBody == nullptr || secondBody == nullptr || firstBody->IsStatic())
    {
        return 0;
    }

    JPH::RVec3 anchor(ToJolt(joint.anchor));
    JPH::Vec3 axis = ToJolt(joint.axis);
    axis = (axis.LengthSq() > 1.0e-12f) ? axis.Normalized() : JPH::Vec3::sAxisY();
    JPH::Ref<JPH::Constraint> made;
    if (joint.kind == Joint::Kind::Hinge)
    {
        JPH::HingeConstraintSettings settings;
        settings.mSpace = JPH::EConstraintSpace::WorldSpace;
        settings.mPoint1 = anchor;
        settings.mPoint2 = anchor;
        settings.mHingeAxis1 = axis;
        settings.mHingeAxis2 = axis;
        settings.mNormalAxis1 = axis.GetNormalizedPerpendicular();
        settings.mNormalAxis2 = settings.mNormalAxis1;
        if (joint.hasLimits)
        {
            settings.mLimitsMin = std::min(std::max(joint.minimum, -JPH::JPH_PI), 0.0f);
            settings.mLimitsMax = std::max(std::min(joint.maximum, JPH::JPH_PI), 0.0f);
        }
        if (joint.motorForce > 0.0f)
        {
            settings.mMotorSettings.SetTorqueLimit(joint.motorForce);
        }
        // The other body first: Jolt counts a hinge's angle, its limits and
        // its motor as its second body's against its first, and they are
        // this body's.
        JPH::HingeConstraint* hinge = static_cast<JPH::HingeConstraint*>(settings.Create(*secondBody, *firstBody));
        if (joint.motorForce > 0.0f)
        {
            hinge->SetMotorState(JPH::EMotorState::Velocity);
            hinge->SetTargetAngularVelocity(joint.motorSpeed);
        }
        made = hinge;
    }
    else if (joint.kind == Joint::Kind::Slider)
    {
        JPH::SliderConstraintSettings settings;
        settings.mSpace = JPH::EConstraintSpace::WorldSpace;
        settings.mPoint1 = anchor;
        settings.mPoint2 = anchor;
        settings.SetSliderAxis(axis);
        if (joint.hasLimits)
        {
            settings.mLimitsMin = std::min(joint.minimum, 0.0f);
            settings.mLimitsMax = std::max(joint.maximum, 0.0f);
        }
        if (joint.motorForce > 0.0f)
        {
            settings.mMotorSettings.SetForceLimit(joint.motorForce);
        }
        JPH::SliderConstraint* slider =
            static_cast<JPH::SliderConstraint*>(settings.Create(*secondBody, *firstBody));
        if (joint.motorForce > 0.0f)
        {
            slider->SetMotorState(JPH::EMotorState::Velocity);
            slider->SetTargetVelocity(joint.motorSpeed);
        }
        made = slider;
    }
    else if (joint.kind == Joint::Kind::Distance)
    {
        JPH::DistanceConstraintSettings settings;
        settings.mSpace = JPH::EConstraintSpace::WorldSpace;
        settings.mPoint1 = anchor;
        settings.mPoint2 = JPH::RVec3(ToJolt(joint.otherAnchor));
        if (joint.hasLimits)
        {
            settings.mMinDistance = std::max(joint.minimum, 0.0f);
            settings.mMaxDistance = std::max(joint.maximum, settings.mMinDistance);
        }
        if (joint.spring > 0.0f)
        {
            settings.mLimitsSpringSettings.mFrequency = joint.spring;
            settings.mLimitsSpringSettings.mDamping = std::max(joint.damping, 0.0f);
        }
        made = settings.Create(*firstBody, *secondBody);
    }
    else if (joint.kind == Joint::Kind::Ball)
    {
        JPH::Vec3 otherAxis = ToJolt(joint.otherAxis).NormalizedOr(axis);
        JPH::SwingTwistConstraintSettings settings;
        settings.mSpace = JPH::EConstraintSpace::WorldSpace;
        // The other body first, as a hinge's.
        settings.mPosition1 = JPH::RVec3(ToJolt(joint.otherAnchor));
        settings.mPosition2 = anchor;
        settings.mTwistAxis1 = otherAxis;
        settings.mTwistAxis2 = axis;
        settings.mPlaneAxis1 = ToJolt(joint.otherUp).NormalizedOr(otherAxis.GetNormalizedPerpendicular());
        settings.mPlaneAxis2 = ToJolt(joint.up).NormalizedOr(axis.GetNormalizedPerpendicular());
        // Each way by itself: a cone would take of one what the other uses.
        settings.mSwingType = JPH::ESwingType::Pyramid;
        auto within = [&joint](float radians)
        {
            return joint.hasLimits ? std::min(std::max(radians, 0.0f), JPH::JPH_PI) : JPH::JPH_PI;
        };
        settings.mNormalHalfConeAngle = within(joint.swingAside);
        settings.mPlaneHalfConeAngle = within(joint.swingUp);
        settings.mTwistMinAngle = -within(-joint.minimum);
        settings.mTwistMaxAngle = within(joint.maximum);
        settings.mMaxFrictionTorque = std::max(joint.motorForce, 0.0f);
        made = settings.Create(*secondBody, *firstBody);
    }
    else
    {
        JPH::FixedConstraintSettings settings;
        settings.mAutoDetectPoint = true;
        made = settings.Create(*firstBody, *secondBody);
    }

    implementation->system.AddConstraint(made);
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    bodyInterface.ActivateBody(first->jolt);
    if (second != nullptr && second->motion == PhysicsBody::Motion::Dynamic)
    {
        bodyInterface.ActivateBody(second->jolt);
    }

    JointId number = implementation->nextJointId;
    ++implementation->nextJointId;
    Implementation::HeldJoint held;
    held.constraint = made;
    held.first = joint.first;
    held.second = joint.second;
    held.isBall = joint.kind == Joint::Kind::Ball;
    implementation->joints.emplace(number, held);
    implementation->PartBalls();
    return number;
}

void PhysicsWorld::RemoveJoint(JointId joint)
{
    auto found = implementation->joints.find(joint);
    if (found == implementation->joints.end())
    {
        return;
    }
    implementation->system.RemoveConstraint(found->second.constraint);
    implementation->joints.erase(found);
    implementation->PartBalls();
}

bool PhysicsWorld::HasJoint(JointId joint) const
{
    return implementation->joints.count(joint) != 0;
}

namespace
{
    // How hard the solver works at a limp figure, its passes over the speeds
    // and over the places a step (Jolt's own are 10 and 2): a vehicle's blow
    // lands on one limb and has to reach the rest through their joints. Four
    // hundred blows of 3 to 16 m/s on a figure of eleven limbs left its worst
    // joint 7 mm apart in half of them, where Jolt's own left it 13, and 24
    // where 40 in nineteen of twenty.
    constexpr JPH::uint kRagdollVelocitySteps = 20;
    constexpr JPH::uint kRagdollPositionSteps = 6;
    // A hinge's limb bends this far the wrong way, so one that is straight is
    // not at its end.
    constexpr float kHingeBackRadians = 0.035f;

    JPH::ShapeRefC LimbShape(const PhysicsWorld::Ragdoll::Limb& limb)
    {
        const float radius = std::max(limb.radius, 0.01f);
        const JPH::Vec3 along = ToJolt(limb.end - limb.begin);
        const float length = along.Length();
        const JPH::Vec3 middle = ToJolt(0.5f * (limb.begin + limb.end));
        if (length < 0.01f)
        {
            return new JPH::RotatedTranslatedShape(middle, JPH::Quat::sIdentity(), new JPH::SphereShape(radius));
        }
        return new JPH::RotatedTranslatedShape(middle, JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), along / length),
                                               new JPH::CapsuleShape(0.5f * length, radius));
    }

    JPH::Ref<JPH::TwoBodyConstraintSettings> LimbJoint(const PhysicsWorld::Ragdoll::Limb& above,
                                                       const PhysicsWorld::Ragdoll::Limb& limb)
    {
        const JPH::Quat aboveTurn = ToJolt(above.place.rotation).Normalized();
        const JPH::Quat limbTurn = ToJolt(limb.place.rotation).Normalized();
        const JPH::RVec3 joint(ToJolt(limb.place.position));
        const JPH::Vec3 axisAbove = (aboveTurn * ToJolt(limb.axisInAbove)).NormalizedOr(JPH::Vec3::sAxisY());
        const JPH::Vec3 axis = (limbTurn * ToJolt(limb.axisInLimb)).NormalizedOr(JPH::Vec3::sAxisY());
        const JPH::Vec3 zeroAbove =
            (aboveTurn * ToJolt(limb.zeroInAbove)).NormalizedOr(axisAbove.GetNormalizedPerpendicular());
        const JPH::Vec3 zero = (limbTurn * ToJolt(limb.zeroInLimb)).NormalizedOr(axis.GetNormalizedPerpendicular());
        if (limb.isHinge)
        {
            JPH::Ref<JPH::HingeConstraintSettings> hinge = new JPH::HingeConstraintSettings;
            hinge->mSpace = JPH::EConstraintSpace::WorldSpace;
            hinge->mPoint1 = joint;
            hinge->mPoint2 = joint;
            hinge->mHingeAxis1 = axisAbove;
            hinge->mHingeAxis2 = axis;
            hinge->mNormalAxis1 = zeroAbove;
            hinge->mNormalAxis2 = zero;
            hinge->mLimitsMin = -kHingeBackRadians;
            hinge->mLimitsMax = std::min(std::max(limb.bendRadians, 0.0f), JPH::JPH_PI);
            hinge->mMaxFrictionTorque = std::max(limb.stiffness, 0.0f);
            return hinge.GetPtr();
        }
        JPH::Ref<JPH::SwingTwistConstraintSettings> ball = new JPH::SwingTwistConstraintSettings;
        ball->mSpace = JPH::EConstraintSpace::WorldSpace;
        ball->mPosition1 = joint;
        ball->mPosition2 = joint;
        ball->mTwistAxis1 = axisAbove;
        ball->mTwistAxis2 = axis;
        ball->mPlaneAxis1 = zeroAbove;
        ball->mPlaneAxis2 = zero;
        // In the plane of what is aside, and out of it.
        ball->mPlaneHalfConeAngle = std::min(std::max(limb.asideRadians, 0.0f), JPH::JPH_PI);
        ball->mNormalHalfConeAngle = std::min(std::max(limb.foreAndAftRadians, 0.0f), JPH::JPH_PI);
        const float twist = std::min(std::max(limb.twistRadians, 0.0f), JPH::JPH_PI);
        ball->mTwistMinAngle = -twist;
        ball->mTwistMaxAngle = twist;
        ball->mMaxFrictionTorque = std::max(limb.stiffness, 0.0f);
        return ball.GetPtr();
    }
}

PhysicsWorld::RagdollId PhysicsWorld::AddRagdoll(const Ragdoll& ragdoll)
{
    bool isInOrder = !ragdoll.limbs.empty();
    for (std::size_t index = 0; index < ragdoll.limbs.size(); ++index)
    {
        const int above = ragdoll.limbs[index].above;
        isInOrder = isInOrder && ((index == 0) ? above < 0 : (above >= 0 && above < static_cast<int>(index)));
    }
    if (!isInOrder)
    {
        LogService::Log("[Physics] No ragdoll was made: each limb after the first hangs from one before it.");
        return 0;
    }

    const int sceneLayer = std::min(std::max(ragdoll.layer, 0), MaximumLayers - 1);
    JPH::Ref<JPH::RagdollSettings> settings = new JPH::RagdollSettings;
    settings->mSkeleton = new JPH::Skeleton;
    settings->mParts.resize(ragdoll.limbs.size());
    std::vector<JPH::Mat44> placed;
    float weight = 0.0f;
    for (std::size_t index = 0; index < ragdoll.limbs.size(); ++index)
    {
        const Ragdoll::Limb& limb = ragdoll.limbs[index];
        settings->mSkeleton->AddJoint(std::to_string(index), limb.above);
        JPH::RagdollSettings::Part& part = settings->mParts[index];
        part.SetShape(LimbShape(limb));
        part.mPosition = JPH::RVec3(ToJolt(limb.place.position));
        part.mRotation = ToJolt(limb.place.rotation).Normalized();
        part.mMotionType = JPH::EMotionType::Dynamic;
        part.mObjectLayer = ObjectLayerOf(sceneLayer, BodyClass::Moving);
        // Thin, and thrown fast: each is swept, or it is through the ground
        // before it has touched it.
        part.mMotionQuality = JPH::EMotionQuality::LinearCast;
        part.mFriction = std::max(ragdoll.friction, 0.0f);
        part.mRestitution = std::min(std::max(ragdoll.restitution, 0.0f), 1.0f);
        part.mLinearDamping = std::max(ragdoll.linearDamping, 0.0f);
        part.mAngularDamping = std::max(ragdoll.angularDamping, 0.0f);
        part.mNumVelocityStepsOverride = kRagdollVelocitySteps;
        part.mNumPositionStepsOverride = kRagdollPositionSteps;
        part.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        part.mMassPropertiesOverride.mMass = std::max(limb.mass, World::MinimumMass);
        weight += part.mMassPropertiesOverride.mMass;
        if (limb.above >= 0)
        {
            part.mToParent = LimbJoint(ragdoll.limbs[static_cast<std::size_t>(limb.above)], limb);
        }
        placed.push_back(JPH::Mat44::sRotationTranslation(part.mRotation, JPH::Vec3(part.mPosition)));
    }
    // The weight shared out so that no joint holds a heavy limb by a light
    // one, which is what makes a figure tremble; its whole is as told.
    settings->Stabilize();
    settings->CalculateConstraintPriorities();
    settings->DisableParentChildCollisions(placed.data());
    settings->CalculateBodyIndexToConstraintIndex();
    settings->CalculateConstraintIndexToBodyIdxPair();

    const RagdollId number = implementation->nextRagdollId;
    const JPH::CollisionGroup::GroupID group = static_cast<JPH::CollisionGroup::GroupID>(number);
    JPH::Ref<JPH::Ragdoll> made = settings->CreateRagdoll(group, 0, &implementation->system);
    if (made == nullptr)
    {
        LogService::Log("[Physics] The world is full: no ragdoll was made past " + std::to_string(MaximumBodies) +
                        " bodies.");
        return 0;
    }
    ++implementation->nextRagdollId;

    Implementation::HeldRagdoll held;
    held.ragdoll = made;
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    JPH::Vec3 middle = JPH::Vec3::sZero();
    float whole = 0.0f;
    for (std::size_t index = 0; index < ragdoll.limbs.size(); ++index)
    {
        const JPH::BodyID jolt = made->GetBodyID(static_cast<int>(index));
        const BodyId limb = implementation->nextBodyId;
        ++implementation->nextBodyId;
        bodyInterface.SetUserData(jolt, limb);
        Implementation::Entry entry;
        entry.jolt = jolt;
        entry.owner = ragdoll.owner;
        entry.motion = PhysicsBody::Motion::Dynamic;
        implementation->bodies.emplace(limb, entry);
        implementation->byJolt.emplace(jolt.GetIndexAndSequenceNumber(), limb);
        held.limbs.push_back(limb);
        const float mass = settings->mParts[index].mMassPropertiesOverride.mMass;
        middle += mass * JPH::Vec3(bodyInterface.GetCenterOfMassPosition(jolt));
        whole += mass;
    }
    middle /= whole;
    implementation->ragdollWeights.emplace(group, weight);
    made->AddToPhysicsSystem(JPH::EActivation::Activate);
    const JPH::Vec3 turning = ToJolt(ragdoll.angularVelocity);
    for (std::size_t index = 0; index < ragdoll.limbs.size(); ++index)
    {
        const JPH::BodyID jolt = made->GetBodyID(static_cast<int>(index));
        const JPH::Vec3 out = JPH::Vec3(bodyInterface.GetCenterOfMassPosition(jolt)) - middle;
        bodyInterface.SetLinearAndAngularVelocity(jolt, ToJolt(ragdoll.velocity) + turning.Cross(out), turning);
    }
    implementation->ragdolls.emplace(number, held);
    return number;
}

void PhysicsWorld::RemoveRagdoll(RagdollId ragdoll)
{
    auto found = implementation->ragdolls.find(ragdoll);
    if (found == implementation->ragdolls.end())
    {
        return;
    }
    for (BodyId limb : found->second.limbs)
    {
        const Implementation::Entry* entry = implementation->Find(limb);
        if (entry == nullptr)
        {
            continue;
        }
        implementation->ForgetPairsOf(limb, true);
        implementation->WakeAround(entry->jolt);
        implementation->byJolt.erase(entry->jolt.GetIndexAndSequenceNumber());
        implementation->bodies.erase(limb);
    }
    found->second.ragdoll->RemoveFromPhysicsSystem();
    implementation->ragdollWeights.erase(static_cast<JPH::CollisionGroup::GroupID>(ragdoll));
    // Its bodies go with the last that holds it.
    implementation->ragdolls.erase(found);
}

void PhysicsWorld::PushRagdoll(RagdollId ragdoll, const glm::vec3& velocity)
{
    auto found = implementation->ragdolls.find(ragdoll);
    if (found != implementation->ragdolls.end())
    {
        found->second.ragdoll->AddLinearVelocity(ToJolt(velocity));
    }
}

bool PhysicsWorld::ReadRagdoll(RagdollId ragdoll, std::vector<State>& outLimbs, float* outLowest) const
{
    outLimbs.clear();
    auto found = implementation->ragdolls.find(ragdoll);
    if (found == implementation->ragdolls.end())
    {
        return false;
    }
    for (BodyId limb : found->second.limbs)
    {
        State state;
        if (!Read(limb, state))
        {
            return false;
        }
        outLimbs.push_back(state);
    }
    if (outLowest != nullptr)
    {
        *outLowest = found->second.ragdoll->GetWorldSpaceBounds().mMin.GetY();
    }
    return true;
}

void PhysicsWorld::FinishFilling()
{
    implementation->system.OptimizeBroadPhase();
}

bool PhysicsWorld::Read(BodyId body, State& outState) const
{
    const Implementation::Entry* entry = implementation->Find(body);
    if (entry == nullptr)
    {
        return false;
    }
    const JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    JPH::RVec3 position;
    JPH::Quat rotation;
    bodyInterface.GetPositionAndRotation(entry->jolt, position, rotation);
    JPH::Vec3 velocity;
    JPH::Vec3 angularVelocity;
    bodyInterface.GetLinearAndAngularVelocity(entry->jolt, velocity, angularVelocity);
    outState.body = body;
    outState.owner = entry->owner;
    outState.position = FromJolt(JPH::Vec3(position));
    outState.rotation = FromJolt(rotation);
    outState.velocity = FromJolt(velocity);
    outState.angularVelocity = FromJolt(angularVelocity);
    outState.isAwake = bodyInterface.IsActive(entry->jolt);
    return true;
}

void PhysicsWorld::ReadMoved(std::vector<State>& outStates) const
{
    outStates.clear();
    std::vector<BodyId> moved;
    std::set_union(implementation->awakeBefore.begin(), implementation->awakeBefore.end(),
                   implementation->awakeNow.begin(), implementation->awakeNow.end(), std::back_inserter(moved));
    outStates.reserve(moved.size());
    for (BodyId body : moved)
    {
        State state;
        if (Read(body, state))
        {
            outStates.push_back(state);
        }
    }
}

const std::vector<PhysicsWorld::Contact>& PhysicsWorld::Began() const
{
    return implementation->began;
}

const std::vector<PhysicsWorld::Contact>& PhysicsWorld::Touching() const
{
    return implementation->touching;
}

const std::vector<PhysicsWorld::Contact>& PhysicsWorld::Ended() const
{
    return implementation->ended;
}

void PhysicsWorld::Step(float seconds, bool onThreads)
{
    Runtime& shared = AcquireRuntime();
    JPH::JobSystem* jobs = onThreads ? static_cast<JPH::JobSystem*>(shared.pool.get())
                                     : static_cast<JPH::JobSystem*>(shared.callingThread.get());
#ifdef JPH_DEBUG_RENDERER
    implementation->stepDebugLines.clear();
    shared.debugLines->WriteInto(isDebugShown ? &implementation->stepDebugLines : nullptr);
#endif
    implementation->system.Update(seconds, kCollisionSteps, shared.stepMemory.get(), jobs);
#ifdef JPH_DEBUG_RENDERER
    shared.debugLines->WriteInto(nullptr);
#endif

    // A character that stood on a moving body goes where the place it stood
    // at went in the step: its own move was made across that body as it
    // stood before the step. A metre or more is no carrying (the body was
    // put somewhere), and is left.
    for (auto& [number, held] : implementation->characters)
    {
        (void)number;
        if (held.carriedBy.IsInvalid())
        {
            continue;
        }
        const JPH::Body* carrier = implementation->system.GetBodyLockInterfaceNoLock().TryGetBody(held.carriedBy);
        held.carriedBy = JPH::BodyID();
        if (carrier == nullptr)
        {
            continue;
        }
        JPH::RVec3 carried = carrier->GetWorldTransform() * held.carriedLocal;
        JPH::Vec3 mend = JPH::Vec3(carried - held.carriedFrom);
        if (mend.LengthSq() > 1.0e-12f && mend.LengthSq() < 1.0f)
        {
            held.character->SetPosition(held.character->GetPosition() + mend);
        }
        // What it stands on is asked again where the step left the two:
        // under a deck that tips, the capsule, which stays upright, is left
        // a few millimetres over it, and read as off the ground, it fell
        // back onto the deck every second step, carried by nothing (a
        // player riding a truck over dunes slid off it in seconds). So it
        // is set down on what is within a hand's breadth under it; a
        // deck's edge walked off has nothing there, and it falls.
        JPH::ObjectLayer layer = ObjectLayerOf(held.layer, BodyClass::Moving);
        held.character->RefreshContacts(implementation->system.GetDefaultBroadPhaseLayerFilter(layer),
                                        implementation->system.GetDefaultLayerFilter(layer), JPH::BodyFilter(),
                                        JPH::ShapeFilter(), *shared.stepMemory);
        if (held.character->GetGroundState() != JPH::CharacterBase::EGroundState::OnGround)
        {
            held.character->StickToFloor(JPH::Vec3(0.0f, -kCarriedDownMetres, 0.0f),
                                         implementation->system.GetDefaultBroadPhaseLayerFilter(layer),
                                         implementation->system.GetDefaultLayerFilter(layer), JPH::BodyFilter(),
                                         JPH::ShapeFilter(), *shared.stepMemory);
        }
    }

    // A kinematic body arrives and stops: it moves again when it is sent.
    JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    for (BodyId body : implementation->sentKinematics)
    {
        const Implementation::Entry* entry = implementation->Find(body);
        if (entry != nullptr && bodyInterface.GetMotionType(entry->jolt) == JPH::EMotionType::Kinematic)
        {
            bodyInterface.SetLinearAndAngularVelocity(entry->jolt, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        }
    }
    implementation->sentKinematics.clear();

    implementation->awakeBefore.swap(implementation->awakeNow);
    implementation->awakeNow.clear();
    JPH::BodyIDVector active;
    implementation->system.GetActiveBodies(JPH::EBodyType::RigidBody, active);
    for (const JPH::BodyID& jolt : active)
    {
        auto found = implementation->byJolt.find(jolt.GetIndexAndSequenceNumber());
        if (found == implementation->byJolt.end())
        {
            continue;
        }
        const Implementation::Entry* entry = implementation->Find(found->second);
        if (entry != nullptr && entry->motion == PhysicsBody::Motion::Dynamic)
        {
            implementation->awakeNow.push_back(found->second);
        }
    }
    std::sort(implementation->awakeNow.begin(), implementation->awakeNow.end());

    implementation->TakeEvents();
    WriteWhatWasSaid();
}

void PhysicsWorld::CollectDebugLines(const glm::vec3& cameraEye, std::vector<GizmoVertex>& vertices) const
{
#ifdef JPH_DEBUG_RENDERER
    Runtime& shared = AcquireRuntime();
    JPH::BodyManager::DrawSettings settings;
    settings.mDrawShape = true;
    settings.mDrawShapeWireframe = true;
    settings.mDrawShapeColor = JPH::BodyManager::EShapeColor::SleepColor;

    shared.debugLines->SetCameraPos(JPH::RVec3(cameraEye.x, cameraEye.y, cameraEye.z));
    shared.debugLines->WriteInto(&vertices);
    implementation->system.DrawBodies(settings, shared.debugLines.get());
    shared.debugLines->WriteInto(nullptr);

    std::size_t room = GameGizmos::MostLines * 2 - std::min(vertices.size(), GameGizmos::MostLines * 2);
    std::size_t taken = std::min(room, implementation->stepDebugLines.size());
    vertices.insert(vertices.end(), implementation->stepDebugLines.begin(),
                    implementation->stepDebugLines.begin() + static_cast<std::ptrdiff_t>(taken));
#else
    (void)cameraEye;
    (void)vertices;
#endif
}

namespace
{
    // The layers a question asks after, and never a body with no Collider.
    class QuestionLayerFilter final : public JPH::ObjectLayerFilter
    {
    public:
        explicit QuestionLayerFilter(std::uint32_t layers) : layers(layers)
        {
        }

        bool ShouldCollide(JPH::ObjectLayer layer) const override
        {
            if (layer % BodyClass::Count == BodyClass::Untouching)
            {
                return false;
            }
            return (layers & (1u << (layer / BodyClass::Count))) != 0;
        }

    private:
        std::uint32_t layers;
    };

    // Further than any scene is, and near enough to stay a number.
    constexpr float kFarthestQuestion = 1.0e6f;

    float QuestionReach(float maxDistance)
    {
        if (!(maxDistance >= 0.0f) || maxDistance > kFarthestQuestion)
        {
            return kFarthestQuestion;
        }
        return maxDistance;
    }
}

bool PhysicsWorld::Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance,
                           std::uint32_t layers, BodyId ignored, Hit& outHit) const
{
    float reach = QuestionReach(maxDistance);
    JPH::RRayCast ray(JPH::RVec3(ToJolt(origin)), ToJolt(direction) * reach);
    JPH::RayCastResult result;
    const Implementation::Entry* left = implementation->Find(ignored);
    JPH::IgnoreSingleBodyFilter bodyFilter((left != nullptr) ? left->jolt : JPH::BodyID());
    QuestionLayerFilter layerFilter(layers);
    if (!implementation->system.GetNarrowPhaseQueryNoLock().CastRay(ray, result, JPH::BroadPhaseLayerFilter(),
                                                                     layerFilter, bodyFilter))
    {
        return false;
    }
    auto found = implementation->byJolt.find(result.mBodyID.GetIndexAndSequenceNumber());
    if (found == implementation->byJolt.end())
    {
        return false;
    }

    JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
    implementation->NameHit(found->second, result.mSubShapeID2, outHit);
    outHit.distance = result.mFraction * reach;
    outHit.point = FromJolt(JPH::Vec3(point));
    JPH::BodyLockRead lock(implementation->system.GetBodyLockInterfaceNoLock(), result.mBodyID);
    if (lock.Succeeded())
    {
        outHit.normal = FromJolt(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point));
    }
    return true;
}

namespace
{
    // What a cast of `shape` from `start` along `direction` first meets.
    bool CastOf(const JPH::PhysicsSystem& system, const JPH::Shape* shape, JPH::RMat44Arg start,
                const glm::vec3& direction, float reach, std::uint32_t layers, JPH::BodyID ignored,
                JPH::ShapeCastResult& outResult)
    {
        JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(shape, JPH::Vec3::sReplicate(1.0f), start,
                                                                    ToJolt(direction) * reach);
        JPH::ShapeCastSettings settings;
        // The faces a box is met by from inside it too, and the point and
        // normal of the touch worked out.
        settings.mBackFaceModeConvex = JPH::EBackFaceMode::CollideWithBackFaces;
        settings.mReturnDeepestPoint = true;
        JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
        JPH::IgnoreSingleBodyFilter bodyFilter(ignored);
        QuestionLayerFilter layerFilter(layers);
        system.GetNarrowPhaseQueryNoLock().CastShape(cast, settings, JPH::RVec3::sZero(), collector,
                                                     JPH::BroadPhaseLayerFilter(), layerFilter, bodyFilter);
        if (!collector.HadHit())
        {
            return false;
        }
        outResult = collector.mHit;
        return true;
    }
}

bool PhysicsWorld::SphereCast(const glm::vec3& origin, float radius, const glm::vec3& direction, float maxDistance,
                              std::uint32_t layers, BodyId ignored, Hit& outHit) const
{
    float reach = QuestionReach(maxDistance);
    JPH::SphereShape ball(std::max(radius, kSmallestHalfExtent));
    ball.SetEmbedded();
    const Implementation::Entry* left = implementation->Find(ignored);
    JPH::ShapeCastResult result;
    if (!CastOf(implementation->system, &ball, JPH::RMat44::sTranslation(JPH::RVec3(ToJolt(origin))), direction,
                reach, layers, (left != nullptr) ? left->jolt : JPH::BodyID(), result))
    {
        return false;
    }
    auto found = implementation->byJolt.find(result.mBodyID2.GetIndexAndSequenceNumber());
    if (found == implementation->byJolt.end())
    {
        return false;
    }
    implementation->NameHit(found->second, result.mSubShapeID2, outHit);
    outHit.distance = result.mFraction * reach;
    outHit.point = FromJolt(result.mContactPointOn2);
    JPH::Vec3 outOfIt = -result.mPenetrationAxis;
    outHit.normal = (outOfIt.LengthSq() > 0.0f) ? FromJolt(outOfIt.Normalized()) : -direction;
    return true;
}

bool PhysicsWorld::BoxCast(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation,
                           const glm::vec3& direction, float maxDistance, std::uint32_t layers, BodyId ignored,
                           Hit& outHit) const
{
    float reach = QuestionReach(maxDistance);
    glm::vec3 half = glm::max(glm::abs(halfExtents), glm::vec3(kSmallestHalfExtent));
    JPH::BoxShape box(ToJolt(half), 0.0f);
    box.SetEmbedded();
    const Implementation::Entry* left = implementation->Find(ignored);
    JPH::ShapeCastResult result;
    if (!CastOf(implementation->system, &box,
                JPH::RMat44::sRotationTranslation(ToJolt(rotation), JPH::RVec3(ToJolt(center))), direction, reach,
                layers, (left != nullptr) ? left->jolt : JPH::BodyID(), result))
    {
        return false;
    }
    auto found = implementation->byJolt.find(result.mBodyID2.GetIndexAndSequenceNumber());
    if (found == implementation->byJolt.end())
    {
        return false;
    }
    implementation->NameHit(found->second, result.mSubShapeID2, outHit);
    outHit.distance = result.mFraction * reach;
    outHit.point = FromJolt(result.mContactPointOn2);
    JPH::Vec3 outOfIt = -result.mPenetrationAxis;
    outHit.normal = (outOfIt.LengthSq() > 0.0f) ? FromJolt(outOfIt.Normalized()) : -direction;
    return true;
}

namespace
{
    // Each body met, with the shape of it that was: one body may be met by
    // several of its shapes.
    void OverlapsOf(const JPH::PhysicsSystem& system, const JPH::Shape* shape, JPH::RMat44Arg placed,
                    std::uint32_t layers, JPH::BodyID ignored,
                    std::vector<std::pair<JPH::BodyID, JPH::SubShapeID>>& outBodies)
    {
        JPH::CollideShapeSettings settings;
        JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
        JPH::IgnoreSingleBodyFilter bodyFilter(ignored);
        QuestionLayerFilter layerFilter(layers);
        system.GetNarrowPhaseQueryNoLock().CollideShape(shape, JPH::Vec3::sReplicate(1.0f), placed, settings,
                                                        JPH::RVec3::sZero(), collector,
                                                        JPH::BroadPhaseLayerFilter(), layerFilter, bodyFilter);
        for (const JPH::CollideShapeResult& hit : collector.mHits)
        {
            outBodies.emplace_back(hit.mBodyID2, hit.mSubShapeID2);
        }
    }
}

void PhysicsWorld::OverlapSphere(const glm::vec3& center, float radius, std::uint32_t layers, BodyId ignored,
                                 std::vector<Hit>& outHits) const
{
    OverlapBox(center, glm::vec3(-radius), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), layers, ignored, outHits);
}

void PhysicsWorld::OverlapBox(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation,
                              std::uint32_t layers, BodyId ignored, std::vector<Hit>& outHits) const
{
    outHits.clear();
    const Implementation::Entry* left = implementation->Find(ignored);
    JPH::BodyID ignoredJolt = (left != nullptr) ? left->jolt : JPH::BodyID();
    std::vector<std::pair<JPH::BodyID, JPH::SubShapeID>> bodies;
    // OverlapSphere asks through here with its radius negated in all three.
    if (halfExtents.x < 0.0f && halfExtents.x == halfExtents.y && halfExtents.y == halfExtents.z)
    {
        JPH::SphereShape ball(std::max(-halfExtents.x, kSmallestHalfExtent));
        ball.SetEmbedded();
        OverlapsOf(implementation->system, &ball, JPH::RMat44::sTranslation(JPH::RVec3(ToJolt(center))), layers,
                   ignoredJolt, bodies);
    }
    else
    {
        glm::vec3 half = glm::max(glm::abs(halfExtents), glm::vec3(kSmallestHalfExtent));
        JPH::BoxShape box(ToJolt(half), 0.0f);
        box.SetEmbedded();
        OverlapsOf(implementation->system, &box,
                   JPH::RMat44::sRotationTranslation(ToJolt(rotation), JPH::RVec3(ToJolt(center))), layers,
                   ignoredJolt, bodies);
    }

    // A body by its number, a ground tile by its own: each once, in the
    // order they were made.
    std::vector<Hit> met;
    for (const std::pair<JPH::BodyID, JPH::SubShapeID>& overlapped : bodies)
    {
        auto found = implementation->byJolt.find(overlapped.first.GetIndexAndSequenceNumber());
        if (found == implementation->byJolt.end())
        {
            continue;
        }
        Hit hit;
        implementation->NameHit(found->second, overlapped.second, hit);
        State state;
        if (Read(found->second, state))
        {
            hit.point = state.position;
        }
        met.push_back(hit);
    }
    std::sort(met.begin(), met.end(),
              [](const Hit& left, const Hit& right)
              {
                  return left.body < right.body;
              });
    for (const Hit& hit : met)
    {
        if (outHits.empty() || outHits.back().body != hit.body)
        {
            outHits.push_back(hit);
        }
    }
}

int PhysicsWorld::BodyCount() const
{
    return static_cast<int>(implementation->system.GetNumBodies());
}

int PhysicsWorld::AwakeBodyCount() const
{
    // The bodies the solver moves that are awake: a kinematic one is left
    // out, a character's inner body above all, which Jolt never lets sleep
    // (CharacterVirtual's own settings), so that a world whose every
    // moving body sleeps reads none awake (Sands' G87 p3: its test ground
    // read three of four vehicles asleep where all four were, the fourth
    // the player's character).
    JPH::BodyIDVector active;
    implementation->system.GetActiveBodies(JPH::EBodyType::RigidBody, active);
    const JPH::BodyLockInterfaceNoLock& locks = implementation->system.GetBodyLockInterfaceNoLock();
    int awake = 0;
    for (const JPH::BodyID& id : active)
    {
        const JPH::Body* body = locks.TryGetBody(id);
        if (body != nullptr && body->IsDynamic())
        {
            ++awake;
        }
    }
    return awake;
}

std::string PhysicsWorld::Hash() const
{
    // FNV-1a, 64 bits, over each body's numbers to the bit.
    constexpr std::uint64_t kOffsetBasis = 14695981039346656037ull;
    constexpr std::uint64_t kPrime = 1099511628211ull;
    std::uint64_t hash = kOffsetBasis;

    const JPH::BodyInterface& bodyInterface = implementation->system.GetBodyInterfaceNoLock();
    for (const auto& body : implementation->bodies)
    {
        JPH::BodyID made = body.second.jolt;
        JPH::RVec3 position;
        JPH::Quat rotation;
        bodyInterface.GetPositionAndRotation(made, position, rotation);
        JPH::Vec3 velocity = bodyInterface.GetLinearVelocity(made);
        JPH::Vec3 turning = bodyInterface.GetAngularVelocity(made);
        float numbers[13] = {static_cast<float>(position.GetX()), static_cast<float>(position.GetY()),
                             static_cast<float>(position.GetZ()), rotation.GetX(), rotation.GetY(), rotation.GetZ(),
                             rotation.GetW(), velocity.GetX(), velocity.GetY(), velocity.GetZ(), turning.GetX(),
                             turning.GetY(), turning.GetZ()};
        unsigned char bytes[sizeof(numbers)];
        std::memcpy(bytes, numbers, sizeof(numbers));
        for (unsigned char byte : bytes)
        {
            hash ^= byte;
            hash *= kPrime;
        }
    }

    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(hash));
    return std::string(text);
}

void PhysicsRuntime::Shutdown()
{
    if (runtime == nullptr)
    {
        return;
    }
    keptPile.reset();
    if (worldCount > 0)
    {
        LogService::Log("[Physics] Not shut down: " + std::to_string(worldCount) + " worlds are still standing.");
        return;
    }

    // The pool's destructor joins its threads.
    runtime.reset();
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
    WriteWhatWasSaid();
}

nlohmann::json PhysicsRuntime::Describe()
{
    nlohmann::json described;
    described["library"] = "Jolt Physics";
    described["version"] = std::to_string(JPH_VERSION_MAJOR) + "." + std::to_string(JPH_VERSION_MINOR) + "." +
                           std::to_string(JPH_VERSION_PATCH);
#ifdef JPH_DOUBLE_PRECISION
    described["precision"] = "double";
#else
    described["precision"] = "single";
#endif
#if defined(JPH_USE_AVX512)
    described["instructionSet"] = "AVX512";
#elif defined(JPH_USE_AVX2)
    described["instructionSet"] = "AVX2";
#elif defined(JPH_USE_AVX)
    described["instructionSet"] = "AVX";
#elif defined(JPH_USE_SSE4_2)
    described["instructionSet"] = "SSE4.2";
#elif defined(JPH_USE_SSE4_1)
    described["instructionSet"] = "SSE4.1";
#elif defined(JPH_USE_NEON)
    described["instructionSet"] = "NEON";
#else
    described["instructionSet"] = "SSE2";
#endif
#ifdef JPH_USE_FMADD
    described["fusedMultiplyAdd"] = true;
#else
    described["fusedMultiplyAdd"] = false;
#endif
#ifdef JPH_ENABLE_ASSERTS
    described["asserts"] = true;
#else
    described["asserts"] = false;
#endif
#ifdef JPH_DEBUG_RENDERER
    described["debugRenderer"] = true;
#else
    described["debugRenderer"] = false;
#endif
    described["debugShown"] = isDebugShown;
    described["collisionSteps"] = kCollisionSteps;
    described["threads"] = (runtime != nullptr) ? runtime->threads : PoolThreadCount();
    described["worlds"] = worldCount;
    described["limits"] = {{"bodies", PhysicsWorld::MaximumBodies},
                           {"bodyPairs", PhysicsWorld::MaximumBodyPairs},
                           {"contactConstraints", PhysicsWorld::MaximumContactConstraints},
                           {"stepMemoryBytes", kStepMemoryBytes}};
    return described;
}

bool PhysicsRuntime::HasDebugRenderer()
{
#ifdef JPH_DEBUG_RENDERER
    return true;
#else
    return false;
#endif
}

bool PhysicsRuntime::IsDebugShown()
{
    return isDebugShown;
}

void PhysicsRuntime::ShowDebug(bool isShown)
{
    isDebugShown = isShown && HasDebugRenderer();
#ifdef JPH_DEBUG_RENDERER
    // Jolt draws a contact while it steps, when these say so.
    JPH::ContactConstraintManager::sDrawContactPoint = isDebugShown;
    JPH::ContactConstraintManager::sDrawContactManifolds = isDebugShown;
#endif
}

void PhysicsRuntime::CollectDebugLines(const glm::vec3& cameraEye, std::vector<GizmoVertex>& vertices)
{
    if (!isDebugShown)
    {
        return;
    }
    for (const PhysicsWorld* world : standingWorlds)
    {
        world->CollectDebugLines(cameraEye, vertices);
    }
}

namespace
{
    // A grown figure of eleven limbs, 1.75 m tall, stood upright at `x`: every
    // limb's frame along the world's axes, facing -Z.
    PhysicsWorld::Ragdoll StandingFigure(float x)
    {
        PhysicsWorld::Ragdoll figure;
        auto add = [&figure, x](int above, const glm::vec3& joint, const glm::vec3& begin, const glm::vec3& end,
                                float radius, float mass) -> PhysicsWorld::Ragdoll::Limb&
        {
            PhysicsWorld::Ragdoll::Limb limb;
            limb.above = above;
            limb.place.position = joint + glm::vec3(x, 0.0f, 0.0f);
            limb.begin = begin;
            limb.end = end;
            limb.radius = radius;
            limb.mass = mass;
            limb.stiffness = 10.0f;
            figure.limbs.push_back(limb);
            return figure.limbs.back();
        };
        const glm::vec3 down(0.0f, -1.0f, 0.0f);
        const glm::vec3 none(0.0f);
        add(-1, glm::vec3(0.0f, 0.82f, 0.0f), none, glm::vec3(0.0f, 0.07f, 0.0f), 0.17f, 12.0f);
        add(0, glm::vec3(0.0f, 1.13f, 0.0f), glm::vec3(0.0f, 0.02f, 0.0f), glm::vec3(0.0f, 0.02f, 0.0f), 0.17f, 20.0f);
        add(1, glm::vec3(0.0f, 1.37f, 0.0f), glm::vec3(0.0f, 0.18f, 0.0f), glm::vec3(0.0f, 0.18f, 0.0f), 0.2f, 6.0f);
        for (float side : {-1.0f, 1.0f})
        {
            const int arm = static_cast<int>(figure.limbs.size());
            PhysicsWorld::Ragdoll::Limb& upperArm =
                add(1, glm::vec3(side * 0.24f, 1.2f, 0.0f), 0.06f * down, 0.18f * down, 0.06f, 2.6f);
            upperArm.axisInAbove = down;
            upperArm.axisInLimb = down;
            upperArm.foreAndAftRadians = 1.5f;
            upperArm.asideRadians = 1.4f;
            const int thigh = arm + 2;
            for (bool isLeg : {false, true})
            {
                if (isLeg)
                {
                    PhysicsWorld::Ragdoll::Limb& upperLeg =
                        add(0, glm::vec3(side * 0.12f, 0.72f, 0.0f), none, 0.23f * down, 0.1f, 6.5f);
                    upperLeg.axisInAbove = down;
                    upperLeg.axisInLimb = down;
                    upperLeg.foreAndAftRadians = 1.1f;
                    upperLeg.asideRadians = 0.5f;
                }
                PhysicsWorld::Ragdoll::Limb& lower =
                    isLeg ? add(thigh, glm::vec3(side * 0.12f, 0.43f, 0.0f), 0.05f * down, 0.35f * down, 0.075f, 4.2f)
                          : add(arm, glm::vec3(side * 0.24f, 0.98f, 0.0f), 0.04f * down, 0.29f * down, 0.057f, 2.2f);
                // A knee bends back and an elbow to the front.
                lower.isHinge = true;
                lower.axisInAbove = glm::cross(down, glm::vec3(0.0f, 0.0f, isLeg ? 1.0f : -1.0f));
                lower.axisInLimb = lower.axisInAbove;
                lower.zeroInAbove = down;
                lower.zeroInLimb = down;
            }
        }
        return figure;
    }

    // A figure let go limp and run into at 8 m/s by a body of 450 kg: how
    // long until it lies still and how far off, how far a joint came apart at
    // the worst, and what the blow took of the body's speed, which is to be
    // nothing.
    nlohmann::json SelfTestFigure(bool onThreads)
    {
        PhysicsWorld world;
        world.SetGravity(glm::vec3(0.0f, -World::StandardGravity, 0.0f));
        PhysicsBody ground;
        ground.position = glm::vec3(0.0f, -0.5f, 0.0f);
        ground.halfExtents = glm::vec3(60.0f, 0.5f, 60.0f);
        ground.friction = 1.0f;
        world.Add(ground);
        PhysicsBody runner;
        runner.position = glm::vec3(-2.0f, 0.85f, 0.0f);
        runner.halfExtents = glm::vec3(0.9f, 0.45f, 0.55f);
        runner.motion = PhysicsBody::Motion::Dynamic;
        runner.mass = 450.0f;
        runner.friction = 0.0f;
        runner.useGravity = false;
        runner.velocity = glm::vec3(8.0f, 0.0f, 0.0f);
        PhysicsWorld::BodyId run = world.Add(runner);

        const PhysicsWorld::Ragdoll described = StandingFigure(0.0f);
        const PhysicsWorld::RagdollId figure = world.AddRagdoll(described);
        std::vector<PhysicsWorld::State> limbs;
        std::vector<double> microseconds;
        float worst = 0.0f;
        int still = -1;
        constexpr int kSteps = 360;
        for (int step = 0; step < kSteps; ++step)
        {
            std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
            world.Step(World::FixedTimestep, onThreads);
            microseconds.push_back(
                std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started).count());
            world.ReadRagdoll(figure, limbs);
            float quickest = 0.0f;
            for (std::size_t index = 0; index < limbs.size(); ++index)
            {
                quickest = std::max(quickest, glm::length(limbs[index].velocity));
                const PhysicsWorld::Ragdoll::Limb& limb = described.limbs[index];
                if (limb.above >= 0)
                {
                    const std::size_t above = static_cast<std::size_t>(limb.above);
                    const glm::vec3 hung = limb.place.position - described.limbs[above].place.position;
                    const glm::vec3 joint = limbs[above].position + limbs[above].rotation * hung;
                    worst = std::max(worst, glm::length(joint - limbs[index].position));
                }
            }
            still = (quickest < 0.3f) ? ((still < 0) ? step : still) : -1;
        }
        PhysicsWorld::State ran;
        world.Read(run, ran);
        nlohmann::json result;
        result["limbs"] = limbs.size();
        result["stillAfterSeconds"] = (still < 0) ? -1.0 : still * static_cast<double>(World::FixedTimestep);
        result["wentMetres"] = limbs.empty() ? 0.0f : glm::length(glm::vec2(limbs[0].position.x, limbs[0].position.z));
        result["worstJointMillimetres"] = worst * 1000.0f;
        result["runnerSpeedLost"] = 8.0f - glm::length(ran.velocity);
        result["stepMicroseconds"] = Summarize(microseconds);
        const std::string hash = world.Hash();
        result["hash"] = hash;
        const int bodies = world.BodyCount();
        world.RemoveRagdoll(figure);
        result["bodiesTakenAway"] = bodies - world.BodyCount();
        return result;
    }
}

namespace
{
    // Three trailers of 2.5 t behind a tug of 12 t, each on a ball that turns
    // 30 degrees aside, 20 up and 25 about its length, their shapes reaching
    // over one another: pulled off at 100 kN, then the tug spun on the spot
    // till every ball is at its end. How far a ball came apart at the worst
    // in each, and the furthest one turned past where it should have
    // stopped.
    nlohmann::json SelfTestBall(bool onThreads)
    {
        PhysicsWorld world;
        world.SetGravity(glm::vec3(0.0f, -World::StandardGravity, 0.0f));
        PhysicsBody ground;
        ground.position = glm::vec3(0.0f, -0.5f, 0.0f);
        ground.halfExtents = glm::vec3(200.0f, 0.5f, 200.0f);
        ground.friction = 0.2f;
        world.Add(ground);
        const glm::vec3 half(0.6f, 0.6f, 1.2f);
        const float apart = 2.2f;
        std::vector<PhysicsWorld::BodyId> chain;
        for (int index = 0; index < 4; ++index)
        {
            PhysicsBody body;
            body.position = glm::vec3(0.0f, half.y, apart * static_cast<float>(index));
            body.halfExtents = half;
            body.motion = PhysicsBody::Motion::Dynamic;
            body.mass = (index == 0) ? 12000.0f : 2500.0f;
            body.friction = 0.2f;
            chain.push_back(world.Add(body));
        }
        constexpr float kAside = 0.5236f;
        const glm::vec3 behind(0.0f, 0.0f, 0.5f * apart);
        for (int index = 1; index < 4; ++index)
        {
            const std::size_t place = static_cast<std::size_t>(index);
            PhysicsWorld::Joint ball;
            ball.kind = PhysicsWorld::Joint::Kind::Ball;
            ball.first = chain[place];
            ball.second = chain[place - 1];
            ball.anchor = glm::vec3(0.0f, half.y, apart * (static_cast<float>(index) - 0.5f));
            ball.otherAnchor = ball.anchor;
            ball.axis = glm::vec3(0.0f, 0.0f, -1.0f);
            ball.otherAxis = ball.axis;
            ball.up = glm::vec3(0.0f, 1.0f, 0.0f);
            ball.otherUp = ball.up;
            ball.hasLimits = true;
            ball.minimum = -0.436f;
            ball.maximum = 0.436f;
            ball.swingAside = kAside;
            ball.swingUp = 0.349f;
            world.AddJoint(ball);
        }
        float worst[2] = {0.0f, 0.0f};
        float furthest = 0.0f;
        for (int step = 0; step < 360; ++step)
        {
            const bool isSpun = step >= 180;
            if (isSpun)
            {
                world.AddTorque(chain[0], glm::vec3(0.0f, 150000.0f, 0.0f));
            }
            else
            {
                world.AddForce(chain[0], glm::vec3(0.0f, 0.0f, -100000.0f));
            }
            world.Step(World::FixedTimestep, onThreads);
            std::vector<PhysicsWorld::State> states(chain.size());
            for (std::size_t index = 0; index < chain.size(); ++index)
            {
                world.Read(chain[index], states[index]);
            }
            for (std::size_t index = 1; index < chain.size(); ++index)
            {
                const glm::vec3 rear = states[index - 1].position + states[index - 1].rotation * behind;
                const glm::vec3 front = states[index].position - states[index].rotation * behind;
                worst[isSpun ? 1 : 0] = std::max(worst[isSpun ? 1 : 0], glm::length(rear - front));
                const glm::vec3 ahead = glm::inverse(states[index - 1].rotation) * (states[index].rotation *
                                                                                    glm::vec3(0.0f, 0.0f, -1.0f));
                furthest = std::max(furthest, std::abs(std::atan2(ahead.x, -ahead.z)));
            }
        }
        PhysicsWorld::State tug;
        world.Read(chain[0], tug);
        nlohmann::json result;
        result["pulledApartMillimetres"] = worst[0] * 1000.0f;
        result["spunApartMillimetres"] = worst[1] * 1000.0f;
        result["asideLimitDegrees"] = glm::degrees(kAside);
        result["furthestAsideDegrees"] = glm::degrees(furthest);
        result["wentMetres"] = glm::length(glm::vec2(tug.position.x, tug.position.z));
        return result;
    }
}

nlohmann::json PhysicsRuntime::SelfTest(int boxes, int steps, bool onThreads, bool keepPile)
{
    keptPile.reset();
    nlohmann::json result = Describe();
    result["boxes"] = boxes;
    result["steps"] = steps;
    result["onThreads"] = onThreads;

    // A lone box and nothing under it, against v -= g dt, x += v dt.
    {
        PhysicsWorld world;
        world.SetGravity(glm::vec3(0.0f, -World::StandardGravity, 0.0f));
        PhysicsBody fallingBox;
        fallingBox.position = glm::vec3(0.0f, 10.0f, 0.0f);
        fallingBox.halfExtents = glm::vec3(0.5f);
        fallingBox.motion = PhysicsBody::Motion::Dynamic;
        fallingBox.angularDamping = 0.0f;
        PhysicsWorld::BodyId faller = world.Add(fallingBox);
        double height = 10.0;
        double speed = 0.0;
        double worst = 0.0;
        for (int step = 0; step < 120; ++step)
        {
            world.Step(World::FixedTimestep, onThreads);
            double part = static_cast<double>(World::FixedTimestep) / kCollisionSteps;
            for (int collisionStep = 0; collisionStep < kCollisionSteps; ++collisionStep)
            {
                speed -= static_cast<double>(World::StandardGravity) * part;
                height += speed * part;
            }
            PhysicsWorld::State state;
            world.Read(faller, state);
            worst = std::max(worst, std::abs(static_cast<double>(state.position.y) - height));
        }
        result["fallerWorstMillimetres"] = worst * 1000.0;
    }
    result["figure"] = SelfTestFigure(onThreads);
    result["ball"] = SelfTestBall(onThreads);

    // The pile of jolt-physics-fixtures.py: half-metre boxes in 5 by 5
    // columns, each layer a little off the one below.
    {
        std::unique_ptr<PhysicsWorld> pile = std::make_unique<PhysicsWorld>();
        PhysicsWorld& world = *pile;
        world.SetGravity(glm::vec3(0.0f, -World::StandardGravity, 0.0f));
        PhysicsBody ground;
        ground.position = glm::vec3(0.0f, -0.5f, 0.0f);
        ground.halfExtents = glm::vec3(40.0f, 0.5f, 40.0f);
        ground.friction = 0.2f;
        world.Add(ground);
        for (int index = 0; index < boxes; ++index)
        {
            int layer = index / 25;
            int row = (index / 5) % 5;
            int column = index % 5;
            PhysicsBody box;
            box.position = glm::vec3((column - 2) * 0.62f + 0.03f * (layer % 3), 0.5f + layer * 0.62f,
                                     (row - 2) * 0.62f + 0.03f * (layer % 2));
            box.halfExtents = glm::vec3(0.25f);
            box.motion = PhysicsBody::Motion::Dynamic;
            box.friction = 0.2f;
            world.Add(box);
        }

        std::vector<double> microseconds;
        microseconds.reserve(static_cast<std::size_t>(std::max(steps, 0)));
        for (int step = 0; step < steps; ++step)
        {
            std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
            world.Step(World::FixedTimestep, onThreads);
            microseconds.push_back(
                std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started).count());
        }
        result["stepMicroseconds"] = Summarize(microseconds);
        result["bodies"] = world.BodyCount();
        result["awake"] = world.AwakeBodyCount();
        result["hash"] = world.Hash();
        result["kept"] = keepPile;
        if (keepPile)
        {
            keptPile = std::move(pile);
        }
    }
    return result;
}
