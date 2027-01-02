#include "Contexts/Game/SceneService.h"
#include "Contexts/Game/ParticleMover.h"
#include "Contexts/Game/PhysicsTiming.h"
#include "Contexts/Game/PhysicsWorld.h"
#include "Contexts/Game/SceneBodies.h"
#include "Contexts/Contexts.h"
#include "Contexts/Game/AssetService.h"
#include "Text/Font.h"
#include "Text/TextLayout.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Game/ScenePicking.h"
#include "Contexts/Game/WorldConstants.h"
#include "Infrastructure/Components.h"
#include "Infrastructure/Input.h"

#include <chrono>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <unordered_map>

namespace
{
    // Whether two generated meshes are the same, vertex for vertex: a game
    // that makes every mesh again when one has changed — Cities its roads on
    // every edit of the network, its buildings on every Stop — hands most of
    // them over unchanged. A float that compares equal and differs in bits
    // (-0 and 0) counts as a change, which only costs the mesh a new version.
    bool IsSameMesh(const GeneratedMesh& first, const GeneratedMesh& second)
    {
        if (first.vertices.size() != second.vertices.size() || first.indices.size() != second.indices.size() ||
            first.sections.size() != second.sections.size() || first.materials != second.materials)
        {
            return false;
        }
        if (!first.vertices.empty() &&
            std::memcmp(first.vertices.data(), second.vertices.data(), first.vertices.size() * sizeof(MeshVertex)) != 0)
        {
            return false;
        }
        if (!first.indices.empty() &&
            std::memcmp(first.indices.data(), second.indices.data(), first.indices.size() * sizeof(unsigned int)) != 0)
        {
            return false;
        }
        for (size_t index = 0; index < first.sections.size(); ++index)
        {
            const GeneratedMeshSection& one = first.sections[index];
            const GeneratedMeshSection& other = second.sections[index];
            if (one.firstIndex != other.firstIndex || one.indexCount != other.indexCount || one.color != other.color ||
                one.materialIndex != other.materialIndex)
            {
                return false;
            }
        }
        return true;
    }

    // A game-made mesh as an entity carries it: shared, never changed, with
    // the box round its indexed vertices (what is drawn: a vertex no index
    // names is no part of it) and its version.
    GeneratedMeshComponent MadeMeshOf(GeneratedMesh mesh, unsigned long long version)
    {
        GeneratedMeshComponent component;
        bool hasPoint = false;
        for (unsigned int index : mesh.indices)
        {
            if (index >= mesh.vertices.size())
            {
                continue;
            }
            const glm::vec3& position = mesh.vertices[index].position;
            component.boundsMinimum = hasPoint ? glm::min(component.boundsMinimum, position) : position;
            component.boundsMaximum = hasPoint ? glm::max(component.boundsMaximum, position) : position;
            hasPoint = true;
        }
        component.mesh = std::make_shared<const GeneratedMesh>(std::move(mesh));
        component.version = version;
        return component;
    }

    // The last version handed to any world's list of objects, and the last
    // world made, across every SceneService this process makes, so neither a
    // version nor a handle of one world is ever another's
    // (SceneService::ObjectsVersion, SceneObjectHandle).
    unsigned long long g_lastObjectsVersion = 0;
    unsigned int g_lastWorldGeneration = 0;

    // The scene whose behaviour is being called, for the length of the call:
    // the only one a behaviour's Scene::Raycast can be asking about. Main
    // thread only, like every call into a behaviour.
    SceneService* g_behaviourScene = nullptr;

    // The engine's half of the table a behaviour module is handed
    // (ghost::HostApi): plain functions over the Input facade, the scene's ray
    // and the rotation arithmetic, in the value types GhostBehaviour.h defines.
    // Input answers "not pressed" unless the game is being played, as it does
    // for everything else that reads it.
    bool BehaviourIsKeyDown(int keyCode)
    {
        return Input::IsKeyDown(keyCode);
    }

    bool BehaviourWasKeyPressed(int keyCode)
    {
        return Input::WasPressedInStep(keyCode);
    }

    bool BehaviourWasKeyReleased(int keyCode)
    {
        return Input::WasReleasedInStep(keyCode);
    }

    glm::vec3 FromBehaviour(const ghost::Vector3& vector)
    {
        return glm::vec3(vector.x, vector.y, vector.z);
    }

    glm::quat FromBehaviour(const ghost::Rotation& rotation)
    {
        return glm::quat(rotation.w, rotation.x, rotation.y, rotation.z);
    }

    bool BehaviourRaycast(const ghost::Vector3& origin, const ghost::Vector3& direction, float maxDistance,
                          unsigned int layers, ghost::RayHit& outHit)
    {
        return g_behaviourScene != nullptr &&
               g_behaviourScene->CastForBehaviour(0, FromBehaviour(origin), glm::vec3(0.0f),
                                                  glm::quat(1.0f, 0.0f, 0.0f, 0.0f), FromBehaviour(direction),
                                                  maxDistance, layers, outHit);
    }

    bool BehaviourSphereCast(const ghost::Vector3& origin, float radius, const ghost::Vector3& direction,
                             float maxDistance, unsigned int layers, ghost::RayHit& outHit)
    {
        return g_behaviourScene != nullptr &&
               g_behaviourScene->CastForBehaviour(1, FromBehaviour(origin), glm::vec3(radius),
                                                  glm::quat(1.0f, 0.0f, 0.0f, 0.0f), FromBehaviour(direction),
                                                  maxDistance, layers, outHit);
    }

    bool BehaviourBoxCast(const ghost::Vector3& center, const ghost::Vector3& halfExtents,
                          const ghost::Rotation& rotation, const ghost::Vector3& direction, float maxDistance,
                          unsigned int layers, ghost::RayHit& outHit)
    {
        return g_behaviourScene != nullptr &&
               g_behaviourScene->CastForBehaviour(2, FromBehaviour(center), FromBehaviour(halfExtents),
                                                  FromBehaviour(rotation), FromBehaviour(direction), maxDistance,
                                                  layers, outHit);
    }

    int BehaviourOverlapSphere(const ghost::Vector3& center, float radius, unsigned int layers,
                               std::vector<std::string>& outNames)
    {
        outNames.clear();
        if (g_behaviourScene == nullptr)
        {
            return 0;
        }
        return g_behaviourScene->OverlapForBehaviour(false, FromBehaviour(center), glm::vec3(radius),
                                                     glm::quat(1.0f, 0.0f, 0.0f, 0.0f), layers, outNames);
    }

    int BehaviourOverlapBox(const ghost::Vector3& center, const ghost::Vector3& halfExtents,
                            const ghost::Rotation& rotation, unsigned int layers,
                            std::vector<std::string>& outNames)
    {
        outNames.clear();
        if (g_behaviourScene == nullptr)
        {
            return 0;
        }
        return g_behaviourScene->OverlapForBehaviour(true, FromBehaviour(center), FromBehaviour(halfExtents),
                                                     FromBehaviour(rotation), layers, outNames);
    }

    unsigned int BehaviourLayerMask(const std::string& layerName)
    {
        return (g_behaviourScene != nullptr) ? g_behaviourScene->LayerMaskForBehaviour(layerName) : 0u;
    }

    ghost::Rotation ToBehaviourRotation(const Rotation& rotation)
    {
        return ghost::Rotation{rotation.x, rotation.y, rotation.z, rotation.w};
    }

    ghost::Transform BehaviourTransformOf(const TransformComponent& transform)
    {
        ghost::Transform view;
        view.x = transform.x;
        view.y = transform.y;
        view.z = transform.z;
        view.rotation = ToBehaviourRotation(transform.rotation);
        view.scaleX = transform.scaleX;
        view.scaleY = transform.scaleY;
        view.scaleZ = transform.scaleZ;
        return view;
    }

    ghost::Rotation BehaviourRotationAboutAxis(const ghost::Vector3& axis, float degrees)
    {
        return ToBehaviourRotation(RotationMath::AboutAxis(glm::vec3(axis.x, axis.y, axis.z), degrees));
    }

    // The joints an entity holds and writes (inverse-kinematics.md D3), as a
    // behaviour sees them and back. A turn's numbers are copied as they are:
    // the Animator checks them, and makes them whole, on the way in.
    ghost::Vector3 BehaviourVectorOf(const glm::vec3& vector)
    {
        return ghost::Vector3{vector.x, vector.y, vector.z};
    }

    glm::vec3 VectorOf(const ghost::Vector3& vector)
    {
        return glm::vec3(vector.x, vector.y, vector.z);
    }

    ghost::Rotation BehaviourTurnOf(const glm::quat& turn)
    {
        return ghost::Rotation{turn.x, turn.y, turn.z, turn.w};
    }

    glm::quat TurnOf(const ghost::Rotation& rotation)
    {
        // glm takes w first.
        return glm::quat(rotation.w, rotation.x, rotation.y, rotation.z);
    }

    ghost::JointReach BehaviourReachOf(const HeldJointReach& held)
    {
        ghost::JointReach view;
        view.joint = held.joint;
        view.target = BehaviourVectorOf(held.reach.target);
        view.hasRotation = held.reach.hasRotation;
        view.rotation = BehaviourTurnOf(held.reach.rotation);
        view.hasPole = held.reach.hasPole;
        view.pole = BehaviourVectorOf(held.reach.pole);
        view.weight = held.reach.weight;
        view.middleJoint = held.reach.middleJoint;
        view.rootJoint = held.reach.rootJoint;
        return view;
    }

    HeldJointReach HeldReachOf(const ghost::JointReach& view)
    {
        HeldJointReach held;
        held.joint = view.joint;
        held.reach.target = VectorOf(view.target);
        held.reach.hasRotation = view.hasRotation;
        held.reach.rotation = TurnOf(view.rotation);
        held.reach.hasPole = view.hasPole;
        held.reach.pole = VectorOf(view.pole);
        held.reach.weight = view.weight;
        held.reach.middleJoint = view.middleJoint;
        held.reach.rootJoint = view.rootJoint;
        return held;
    }

    ghost::JointWrite BehaviourWriteOf(const HeldJointWrite& held)
    {
        ghost::JointWrite view;
        view.joint = held.joint;
        view.hasRotation = held.write.hasRotation;
        view.rotation = BehaviourTurnOf(held.write.rotation);
        view.isAdded = held.write.isAdded;
        view.hasScale = held.write.hasScale;
        view.scale = BehaviourVectorOf(held.write.scale);
        view.hasTint = held.write.hasTint;
        view.tint = BehaviourVectorOf(held.write.tint);
        view.weight = held.write.weight;
        return view;
    }

    HeldJointWrite HeldWriteOf(const ghost::JointWrite& view)
    {
        HeldJointWrite held;
        held.joint = view.joint;
        held.write.hasRotation = view.hasRotation;
        held.write.rotation = TurnOf(view.rotation);
        held.write.isAdded = view.isAdded;
        held.write.hasScale = view.hasScale;
        held.write.scale = VectorOf(view.scale);
        held.write.hasTint = view.hasTint;
        held.write.tint = VectorOf(view.tint);
        held.write.weight = view.weight;
        return held;
    }

    ghost::Rotation BehaviourRotationFromEuler(float xDegrees, float yDegrees, float zDegrees)
    {
        return ToBehaviourRotation(RotationMath::FromEulerDegrees(xDegrees, yDegrees, zDegrees));
    }

    // The pointer and the camera (ui-objects.md D5). Every read is Input's,
    // behind its gate: a stopped game's buttons, and any in the Scene view, are
    // deaf, as its keys are. And each is false off the Game view, so a click on
    // the editor around it is no click of the game's.
    float BehaviourPointerX()
    {
        float pointerX = -1.0f;
        float pointerY = -1.0f;
        if (g_behaviourScene != nullptr)
        {
            g_behaviourScene->PointerOnView(pointerX, pointerY);
        }
        return pointerX;
    }

    float BehaviourPointerY()
    {
        float pointerX = -1.0f;
        float pointerY = -1.0f;
        if (g_behaviourScene != nullptr)
        {
            g_behaviourScene->PointerOnView(pointerX, pointerY);
        }
        return pointerY;
    }

    bool IsPointerOnView()
    {
        float pointerX = -1.0f;
        float pointerY = -1.0f;
        return g_behaviourScene != nullptr && g_behaviourScene->PointerOnView(pointerX, pointerY);
    }

    bool BehaviourIsPointerDown()
    {
        return IsPointerOnView() && Input::IsMouseDown(MouseButton::Left);
    }

    bool BehaviourWasPointerPressed()
    {
        return IsPointerOnView() && Input::WasMousePressedInStep(MouseButton::Left);
    }

    bool BehaviourWasPointerReleased()
    {
        return IsPointerOnView() && Input::WasMouseReleasedInStep(MouseButton::Left);
    }

    bool BehaviourPointerOver(std::string& outName)
    {
        return g_behaviourScene != nullptr && g_behaviourScene->PointerOverForBehaviour(outName);
    }

    bool BehaviourCameraTransform(ghost::Transform& outTransform)
    {
        TransformComponent transform;
        if (g_behaviourScene == nullptr || !g_behaviourScene->GameCameraTransform(transform))
        {
            return false;
        }
        outTransform = BehaviourTransformOf(transform);
        return true;
    }

    // A joint of any object's rigged mesh, where the world has it now
    // (SceneService::ReadJoint; skeletal-animation.md D4).
    bool BehaviourJointTransform(const std::string& objectName, const std::string& joint,
                                 ghost::Transform& outTransform)
    {
        TransformComponent transform;
        if (g_behaviourScene == nullptr ||
            !g_behaviourScene->ReadJoint(g_behaviourScene->FindObject(objectName), joint, transform))
        {
            return false;
        }
        outTransform = BehaviourTransformOf(transform);
        return true;
    }

    const ghost::HostApi kBehaviourHost = {
        &BehaviourIsKeyDown,
        &BehaviourWasKeyPressed,
        &BehaviourWasKeyReleased,
        &BehaviourRaycast,
        &BehaviourSphereCast,
        &BehaviourBoxCast,
        &BehaviourOverlapSphere,
        &BehaviourOverlapBox,
        &BehaviourLayerMask,
        &BehaviourRotationAboutAxis,
        &BehaviourRotationFromEuler,
        &BehaviourPointerX,
        &BehaviourPointerY,
        &BehaviourIsPointerDown,
        &BehaviourWasPointerPressed,
        &BehaviourWasPointerReleased,
        &BehaviourPointerOver,
        &BehaviourCameraTransform,
        &BehaviourJointTransform,
    };

    // "#RRGGBB", the '#' optional: what the renderer can read (SceneRenderer's
    // ParseHexColor), so a colour a behaviour writes is one that draws.
    bool IsReadableColor(const std::string& color)
    {
        size_t digitsStart = (!color.empty() && color[0] == '#') ? 1 : 0;
        if (color.size() - digitsStart != 6)
        {
            return false;
        }
        for (size_t index = digitsStart; index < color.size(); ++index)
        {
            if (std::isxdigit(static_cast<unsigned char>(color[index])) == 0)
            {
                return false;
            }
        }
        return true;
    }

    // A component from its spec and back: one place for each, so a scene
    // applied, an inspector edit and an inspector read can never disagree
    // about which field is which.
    MeshRendererComponent MeshRendererOf(const MeshRendererSpec& spec)
    {
        MeshRendererComponent meshRenderer;
        meshRenderer.meshName = spec.mesh;
        meshRenderer.colorHex = spec.colorHex;
        meshRenderer.textureName = spec.texture;
        meshRenderer.tilingX = spec.tilingX;
        meshRenderer.tilingY = spec.tilingY;
        meshRenderer.stochastic = spec.stochastic;
        meshRenderer.uvOffsetX = spec.uvOffsetX;
        meshRenderer.uvOffsetY = spec.uvOffsetY;
        meshRenderer.groundRoad = spec.groundRoad;
        meshRenderer.roughness = spec.roughness;
        meshRenderer.emissiveHex = spec.emissive;
        meshRenderer.emissiveIntensity = spec.emissiveIntensity;
        meshRenderer.opacity = spec.opacity;
        meshRenderer.metallic = spec.metallic;
        meshRenderer.normalMapName = spec.normalMap;
        meshRenderer.normalScale = spec.normalScale;
        meshRenderer.metallicRoughnessMapName = spec.metallicRoughnessMap;
        meshRenderer.transmission = spec.transmission;
        meshRenderer.ior = spec.ior;
        meshRenderer.coat = spec.coat;
        meshRenderer.coatRoughness = spec.coatRoughness;
        meshRenderer.sheen = spec.sheen;
        meshRenderer.sheenRoughness = spec.sheenRoughness;
        meshRenderer.detail = spec.detail;
        meshRenderer.detailMillimetres = spec.detailMillimetres;
        meshRenderer.detailStrength = spec.detailStrength;
        // Nearest first, the most a renderer draws with; a distance that is
        // no number is no limit.
        meshRenderer.lods = spec.lods;
        std::stable_sort(meshRenderer.lods.begin(), meshRenderer.lods.end(), [](const MeshLod& first, const MeshLod& second)
        {
            return first.fromDistance < second.fromDistance;
        });
        if (meshRenderer.lods.size() > static_cast<size_t>(MaximumMeshLods))
        {
            meshRenderer.lods.resize(static_cast<size_t>(MaximumMeshLods));
        }
        meshRenderer.drawDistance = std::isfinite(spec.drawDistance) ? std::max(spec.drawDistance, 0.0f) : 0.0f;
        meshRenderer.castsShadows = spec.castsShadows;
        meshRenderer.showsInFeeds = spec.showsInFeeds;
        meshRenderer.shadowMeshName = spec.shadowMesh;
        return meshRenderer;
    }

    MeshRendererSpec MeshRendererSpecOf(const MeshRendererComponent& meshRenderer)
    {
        MeshRendererSpec spec;
        spec.mesh = meshRenderer.meshName;
        spec.colorHex = meshRenderer.colorHex;
        spec.texture = meshRenderer.textureName;
        spec.tilingX = meshRenderer.tilingX;
        spec.tilingY = meshRenderer.tilingY;
        spec.stochastic = meshRenderer.stochastic;
        spec.uvOffsetX = meshRenderer.uvOffsetX;
        spec.uvOffsetY = meshRenderer.uvOffsetY;
        spec.groundRoad = meshRenderer.groundRoad;
        spec.roughness = meshRenderer.roughness;
        spec.emissive = meshRenderer.emissiveHex;
        spec.emissiveIntensity = meshRenderer.emissiveIntensity;
        spec.opacity = meshRenderer.opacity;
        spec.metallic = meshRenderer.metallic;
        spec.normalMap = meshRenderer.normalMapName;
        spec.normalScale = meshRenderer.normalScale;
        spec.metallicRoughnessMap = meshRenderer.metallicRoughnessMapName;
        spec.transmission = meshRenderer.transmission;
        spec.ior = meshRenderer.ior;
        spec.coat = meshRenderer.coat;
        spec.coatRoughness = meshRenderer.coatRoughness;
        spec.sheen = meshRenderer.sheen;
        spec.sheenRoughness = meshRenderer.sheenRoughness;
        spec.detail = meshRenderer.detail;
        spec.detailMillimetres = meshRenderer.detailMillimetres;
        spec.detailStrength = meshRenderer.detailStrength;
        spec.lods = meshRenderer.lods;
        spec.drawDistance = meshRenderer.drawDistance;
        spec.castsShadows = meshRenderer.castsShadows;
        spec.showsInFeeds = meshRenderer.showsInFeeds;
        spec.shadowMesh = meshRenderer.shadowMeshName;
        return spec;
    }

    ColliderComponent ColliderOf(const ColliderSpec& spec)
    {
        ColliderComponent collider;
        collider.shape = spec.shape;
        collider.layer = spec.layer;
        collider.mesh = spec.mesh;
        collider.isTrigger = spec.isTrigger;
        collider.sizeX = spec.sizeX;
        collider.sizeY = spec.sizeY;
        collider.sizeZ = spec.sizeZ;
        collider.centerX = spec.centerX;
        collider.centerY = spec.centerY;
        collider.centerZ = spec.centerZ;
        collider.friction = spec.friction;
        collider.restitution = spec.restitution;
        return collider;
    }

    ColliderSpec ColliderSpecOf(const ColliderComponent& collider)
    {
        ColliderSpec spec;
        spec.shape = collider.shape;
        spec.layer = collider.layer;
        spec.mesh = collider.mesh;
        spec.isTrigger = collider.isTrigger;
        spec.sizeX = collider.sizeX;
        spec.sizeY = collider.sizeY;
        spec.sizeZ = collider.sizeZ;
        spec.centerX = collider.centerX;
        spec.centerY = collider.centerY;
        spec.centerZ = collider.centerZ;
        spec.friction = collider.friction;
        spec.restitution = collider.restitution;
        return spec;
    }

    RigidbodyComponent RigidbodyOf(const RigidbodySpec& spec)
    {
        RigidbodyComponent rigidbody;
        rigidbody.collisionDetection = spec.collisionDetection;
        rigidbody.mass = spec.mass;
        rigidbody.velocityX = spec.velocityX;
        rigidbody.velocityY = spec.velocityY;
        rigidbody.velocityZ = spec.velocityZ;
        rigidbody.angularVelocityX = spec.angularVelocityX;
        rigidbody.angularVelocityY = spec.angularVelocityY;
        rigidbody.angularVelocityZ = spec.angularVelocityZ;
        rigidbody.linearDamping = spec.linearDamping;
        rigidbody.angularDamping = spec.angularDamping;
        rigidbody.isKinematic = spec.isKinematic;
        rigidbody.useGravity = spec.useGravity;
        rigidbody.freezePositionX = spec.freezePositionX;
        rigidbody.freezePositionY = spec.freezePositionY;
        rigidbody.freezePositionZ = spec.freezePositionZ;
        rigidbody.freezeRotationX = spec.freezeRotationX;
        rigidbody.freezeRotationY = spec.freezeRotationY;
        rigidbody.freezeRotationZ = spec.freezeRotationZ;
        rigidbody.interpolate = spec.interpolate;
        return rigidbody;
    }

    RigidbodySpec RigidbodySpecOf(const RigidbodyComponent& rigidbody)
    {
        RigidbodySpec spec;
        spec.collisionDetection = rigidbody.collisionDetection;
        spec.mass = rigidbody.mass;
        spec.velocityX = rigidbody.velocityX;
        spec.velocityY = rigidbody.velocityY;
        spec.velocityZ = rigidbody.velocityZ;
        spec.angularVelocityX = rigidbody.angularVelocityX;
        spec.angularVelocityY = rigidbody.angularVelocityY;
        spec.angularVelocityZ = rigidbody.angularVelocityZ;
        spec.linearDamping = rigidbody.linearDamping;
        spec.angularDamping = rigidbody.angularDamping;
        spec.isKinematic = rigidbody.isKinematic;
        spec.useGravity = rigidbody.useGravity;
        spec.freezePositionX = rigidbody.freezePositionX;
        spec.freezePositionY = rigidbody.freezePositionY;
        spec.freezePositionZ = rigidbody.freezePositionZ;
        spec.freezeRotationX = rigidbody.freezeRotationX;
        spec.freezeRotationY = rigidbody.freezeRotationY;
        spec.freezeRotationZ = rigidbody.freezeRotationZ;
        spec.interpolate = rigidbody.interpolate;
        return spec;
    }

    CameraComponent CameraOf(const CameraSpec& spec)
    {
        CameraComponent camera;
        camera.fieldOfView = spec.fieldOfView;
        camera.nearPlane = spec.nearPlane;
        camera.farPlane = spec.farPlane;
        camera.feedWidth = spec.feedWidth;
        camera.feedHeight = spec.feedHeight;
        camera.feedLook = spec.feedLook;
        return camera;
    }

    CameraSpec CameraSpecOf(const CameraComponent& camera)
    {
        CameraSpec spec;
        spec.fieldOfView = camera.fieldOfView;
        spec.nearPlane = camera.nearPlane;
        spec.farPlane = camera.farPlane;
        spec.feedWidth = camera.feedWidth;
        spec.feedHeight = camera.feedHeight;
        spec.feedLook = camera.feedLook;
        return spec;
    }

    LightComponent LightOf(const LightSpec& spec)
    {
        LightComponent light;
        light.isSpot = spec.kind == "spot";
        light.colorHex = spec.colorHex;
        light.intensity = spec.intensity;
        light.range = spec.range;
        light.spotAngle = spec.spotAngle;
        light.innerSpotAngle = spec.innerSpotAngle;
        light.castsShadows = spec.castsShadows;
        return light;
    }

    LightSpec LightSpecOf(const LightComponent& light)
    {
        LightSpec spec;
        spec.kind = light.isSpot ? "spot" : "point";
        spec.colorHex = light.colorHex;
        spec.intensity = light.intensity;
        spec.range = light.range;
        spec.spotAngle = light.spotAngle;
        spec.innerSpotAngle = light.innerSpotAngle;
        spec.castsShadows = light.castsShadows;
        return spec;
    }

    DecalComponent DecalOf(const DecalSpec& spec)
    {
        DecalComponent decal;
        decal.imageName = spec.image;
        decal.colorHex = spec.colorHex;
        decal.opacity = spec.opacity;
        decal.roughness = spec.roughness;
        decal.wear = spec.wear;
        decal.reach = spec.reach;
        decal.surfaceName = spec.surface;
        decal.order = spec.order;
        return decal;
    }

    DecalSpec DecalSpecOf(const DecalComponent& decal)
    {
        DecalSpec spec;
        spec.image = decal.imageName;
        spec.colorHex = decal.colorHex;
        spec.opacity = decal.opacity;
        spec.roughness = decal.roughness;
        spec.wear = decal.wear;
        spec.reach = decal.reach;
        spec.surface = decal.surfaceName;
        spec.order = decal.order;
        return spec;
    }

    // A layer named as the scene names it; any other name is the world's, as
    // an unknown sprite is the square.
    RenderLayer RenderLayerOf(const std::string& name)
    {
        RenderLayer layer = RenderLayer::World;
        RenderLayerFromName(name, layer);
        return layer;
    }

    SpriteRendererComponent SpriteRendererOf(const SpriteRendererSpec& spec)
    {
        SpriteRendererComponent spriteRenderer;
        spriteRenderer.spriteName = spec.sprite;
        spriteRenderer.colorHex = spec.colorHex;
        spriteRenderer.opacity = spec.opacity;
        spriteRenderer.cornerRadius = spec.cornerRadius;
        spriteRenderer.startDegrees = spec.startDegrees;
        spriteRenderer.endDegrees = spec.endDegrees;
        spriteRenderer.thickness = spec.thickness;
        spriteRenderer.outlineWidth = spec.outlineWidth;
        spriteRenderer.outlineColorHex = spec.outlineColorHex;
        spriteRenderer.fill = spec.fill;
        spriteRenderer.softness = spec.softness;
        spriteRenderer.backdropBlur = spec.backdropBlur;
        spriteRenderer.layer = RenderLayerOf(spec.layer);
        spriteRenderer.order = spec.order;
        return spriteRenderer;
    }

    SpriteRendererSpec SpriteRendererSpecOf(const SpriteRendererComponent& spriteRenderer)
    {
        SpriteRendererSpec spec;
        spec.sprite = spriteRenderer.spriteName;
        spec.colorHex = spriteRenderer.colorHex;
        spec.opacity = spriteRenderer.opacity;
        spec.cornerRadius = spriteRenderer.cornerRadius;
        spec.startDegrees = spriteRenderer.startDegrees;
        spec.endDegrees = spriteRenderer.endDegrees;
        spec.thickness = spriteRenderer.thickness;
        spec.outlineWidth = spriteRenderer.outlineWidth;
        spec.outlineColorHex = spriteRenderer.outlineColorHex;
        spec.fill = spriteRenderer.fill;
        spec.softness = spriteRenderer.softness;
        spec.backdropBlur = spriteRenderer.backdropBlur;
        spec.layer = RenderLayerName(spriteRenderer.layer);
        spec.order = spriteRenderer.order;
        return spec;
    }

    TextRendererComponent TextRendererOf(const TextRendererSpec& spec)
    {
        TextRendererComponent textRenderer;
        textRenderer.text = spec.text;
        textRenderer.colorHex = spec.colorHex;
        textRenderer.size = spec.size;
        textRenderer.align = spec.align;
        textRenderer.font = spec.font;
        textRenderer.opacity = spec.opacity;
        textRenderer.layer = RenderLayerOf(spec.layer);
        textRenderer.order = spec.order;
        textRenderer.letterSpacing = spec.letterSpacing;
        textRenderer.tabularFigures = spec.tabularFigures;
        textRenderer.softness = spec.softness;
        return textRenderer;
    }

    TextRendererSpec TextRendererSpecOf(const TextRendererComponent& textRenderer)
    {
        TextRendererSpec spec;
        spec.text = textRenderer.text;
        spec.colorHex = textRenderer.colorHex;
        spec.size = textRenderer.size;
        spec.align = textRenderer.align;
        spec.font = textRenderer.font;
        spec.opacity = textRenderer.opacity;
        spec.layer = RenderLayerName(textRenderer.layer);
        spec.order = textRenderer.order;
        spec.letterSpacing = textRenderer.letterSpacing;
        spec.tabularFigures = textRenderer.tabularFigures;
        spec.softness = textRenderer.softness;
        return spec;
    }

    // Its settings only: the particles are the game's, and whoever makes the
    // component gives it its set.
    ParticleSystemComponent ParticleSystemOf(const ParticleSystemSpec& spec)
    {
        ParticleSystemComponent particleSystem;
        ParticleModeFromName(spec.mode, particleSystem.mode);
        ParticleSpaceFromName(spec.space, particleSystem.space);
        particleSystem.meshRenderer = MeshRendererOf(spec.meshRenderer);
        particleSystem.softMetres = spec.softMetres;
        particleSystem.sunGlow = spec.sunGlow;
        particleSystem.crisp = spec.crisp;
        particleSystem.glow = std::clamp(spec.glow, 0.0f, 1.0f);
        particleSystem.brightness = std::max(spec.brightness, 0.0f);
        particleSystem.flat = spec.flat;
        particleSystem.solid = spec.solid;
        particleSystem.seenThroughMetres = std::max(spec.seenThroughMetres, 0.0f);
        particleSystem.dustShade = std::clamp(spec.dustShade, 0.0f, 0.98f);
        particleSystem.nearMetres = std::max(spec.nearMetres, 0.0f);
        particleSystem.image = spec.image;
        particleSystem.imageColumns = std::clamp(spec.imageColumns, 1, 64);
        particleSystem.imageRows = std::clamp(spec.imageRows, 1, 64);
        particleSystem.litAcross = spec.litAcross;
        particleSystem.litSixWays = spec.litSixWays;
        particleSystem.ofGround = spec.ofGround;
        particleSystem.veil = spec.veil;
        particleSystem.motion = spec.motion;
        return particleSystem;
    }

    ParticleSystemSpec ParticleSystemSpecOf(const ParticleSystemComponent& particleSystem)
    {
        ParticleSystemSpec spec;
        spec.mode = ParticleModeName(particleSystem.mode);
        spec.space = ParticleSpaceName(particleSystem.space);
        spec.meshRenderer = MeshRendererSpecOf(particleSystem.meshRenderer);
        spec.softMetres = particleSystem.softMetres;
        spec.sunGlow = particleSystem.sunGlow;
        spec.crisp = particleSystem.crisp;
        spec.glow = particleSystem.glow;
        spec.brightness = particleSystem.brightness;
        spec.flat = particleSystem.flat;
        spec.solid = particleSystem.solid;
        spec.seenThroughMetres = particleSystem.seenThroughMetres;
        spec.dustShade = particleSystem.dustShade;
        spec.nearMetres = particleSystem.nearMetres;
        spec.image = particleSystem.image;
        spec.imageColumns = particleSystem.imageColumns;
        spec.imageRows = particleSystem.imageRows;
        spec.litAcross = particleSystem.litAcross;
        spec.litSixWays = particleSystem.litSixWays;
        spec.ofGround = particleSystem.ofGround;
        spec.veil = particleSystem.veil;
        spec.motion = particleSystem.motion;
        return spec;
    }

    // An Animator's settings; whoever makes the component gives it its state.
    AnimatorComponent AnimatorOf(const AnimatorSpec& spec)
    {
        AnimatorComponent animator;
        animator.clip = spec.clip;
        animator.speed = spec.speed;
        animator.loop = spec.loop;
        return animator;
    }

    AnimatorSpec AnimatorSpecOf(const AnimatorComponent& animator)
    {
        AnimatorSpec spec;
        spec.clip = animator.clip;
        spec.speed = animator.speed;
        spec.loop = animator.loop;
        return spec;
    }

    // The matrix an object's mesh is drawn with, as the renderer's: moved,
    // turned, then scaled by its half-extents.
    glm::mat4 ObjectModel(const TransformComponent& transform)
    {
        glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(transform.x, transform.y, transform.z));
        model = model * glm::mat4_cast(RotationMath::ToQuat(transform.rotation));
        return glm::scale(model, glm::vec3(transform.scaleX, transform.scaleY, transform.scaleZ));
    }

    // A Transform's numbers from the spec and back; the parent is no number,
    // and each caller says what becomes of it.
    TransformComponent TransformOf(const TransformSpec& spec)
    {
        TransformComponent transform;
        transform.x = spec.x;
        transform.y = spec.y;
        transform.z = spec.z;
        transform.rotation = spec.rotation;
        transform.scaleX = spec.scaleX;
        transform.scaleY = spec.scaleY;
        transform.scaleZ = spec.scaleZ;
        return transform;
    }

    void CopyNumbers(const TransformComponent& transform, TransformSpec& spec)
    {
        spec.x = transform.x;
        spec.y = transform.y;
        spec.z = transform.z;
        spec.rotation = transform.rotation;
        spec.scaleX = transform.scaleX;
        spec.scaleY = transform.scaleY;
        spec.scaleZ = transform.scaleZ;
    }

    // Copies a value a behaviour wrote back over the component's, when it is a
    // number. False when it refused one.
    bool CopyFinite(float written, float& target)
    {
        if (!std::isfinite(written))
        {
            return false;
        }
        target = written;
        return true;
    }
}

SceneService::SceneService()
{
    worldGeneration = ++g_lastWorldGeneration;
    NoteObjectsChanged();
    physicsWorld = std::make_unique<PhysicsWorld>();
    registry.on_destroy<PhysicsBodyComponent>().connect<&SceneService::OnBodyComponentDestroyed>(this);
    registry.on_destroy<PhysicsCharacterComponent>().connect<&SceneService::OnCharacterComponentDestroyed>(this);
    registry.on_destroy<RagdollComponent>().connect<&SceneService::OnRagdollComponentDestroyed>(this);
}

SceneService::~SceneService()
{
    DestroyBehaviourInstances();
    isWorldGoing = true;
    registry.clear();
    entitiesByName.clear();
    physicsWorld.reset();
}

void SceneService::OnBodyComponentDestroyed(entt::registry& changedRegistry, entt::entity entity)
{
    if (isWorldGoing || physicsWorld == nullptr)
    {
        return;
    }
    physicsWorld->Remove(changedRegistry.get<PhysicsBodyComponent>(entity).body);
}

void SceneService::OnCharacterComponentDestroyed(entt::registry& changedRegistry, entt::entity entity)
{
    if (isWorldGoing || physicsWorld == nullptr)
    {
        return;
    }
    physicsWorld->RemoveCharacter(changedRegistry.get<PhysicsCharacterComponent>(entity).character);
}

void SceneService::OnRagdollComponentDestroyed(entt::registry& changedRegistry, entt::entity entity)
{
    if (isWorldGoing || physicsWorld == nullptr)
    {
        return;
    }
    physicsWorld->RemoveRagdoll(changedRegistry.get<RagdollComponent>(entity).ragdoll);
}

void SceneService::RestoreSimulatedBodies()
{
    std::vector<entt::entity> restored;
    SceneBodies::RestoreSimulated(registry, restored);
    for (entt::entity entity : restored)
    {
        PlaceChildrenOf(entity);
    }
}

bool SceneService::ColliderPoints(entt::entity entity, const ColliderComponent& collider,
                                  std::shared_ptr<const std::vector<glm::vec3>>& outPoints,
                                  std::uint64_t& outKey)
{
    const MeshRendererComponent* render = registry.try_get<MeshRendererComponent>(entity);
    const std::string& meshName = !collider.mesh.empty() ? collider.mesh
                                                         : (render != nullptr ? render->meshName : collider.mesh);
    if (meshName.empty())
    {
        return false;
    }

    // A mesh the game made for this object: its own vertices and indices.
    const GeneratedMeshComponent* generated = registry.try_get<GeneratedMeshComponent>(entity);
    if (IsMadeMeshName(meshName) && generated != nullptr && generated->mesh != nullptr)
    {
        std::uint64_t key = std::hash<const void*>()(generated->mesh.get()) ^
                            (static_cast<std::uint64_t>(generated->version) * 0x9e3779b97f4a7c15ull);
        auto kept = colliderPoints.find(key);
        if (kept == colliderPoints.end())
        {
            auto corners = std::make_shared<std::vector<glm::vec3>>();
            const GeneratedMesh& mesh = *generated->mesh;
            corners->reserve(mesh.indices.size());
            for (unsigned int index : mesh.indices)
            {
                if (index < mesh.vertices.size())
                {
                    corners->push_back(mesh.vertices[index].position);
                }
            }
            kept = colliderPoints.emplace(key, corners).first;
        }
        outPoints = kept->second;
        outKey = key;
        return true;
    }

    // A mesh file: asked for, so it is read though nothing draws it, and
    // there once it is in.
    AssetService* assets = Contexts::Get<AssetService>();
    assets->MeshForName(meshName);
    unsigned long long generation = 0;
    const std::vector<MeshVertex>* vertices = assets->MeshVerticesForName(meshName, generation);
    if (vertices == nullptr || vertices->size() < 3)
    {
        return false;
    }
    std::uint64_t key = std::hash<std::string>()(meshName) ^
                        (static_cast<std::uint64_t>(generation) * 0x9e3779b97f4a7c15ull);
    auto kept = colliderPoints.find(key);
    if (kept == colliderPoints.end())
    {
        auto corners = std::make_shared<std::vector<glm::vec3>>();
        corners->reserve(vertices->size());
        for (const MeshVertex& vertex : *vertices)
        {
            corners->push_back(vertex.position);
        }
        kept = colliderPoints.emplace(key, corners).first;
    }
    outPoints = kept->second;
    outKey = key;
    return true;
}

void SceneService::SyncBodiesIn(float stepSeconds)
{
    SceneBodies::SyncIn(registry, *physicsWorld, authoredScene.physics, stepSeconds,
                        [this](entt::entity entity, const ColliderComponent& collider,
                               std::shared_ptr<const std::vector<glm::vec3>>& outPoints, std::uint64_t& outKey)
                        {
                            return ColliderPoints(entity, collider, outPoints, outKey);
                        },
                        [this](const std::string& name)
                        {
                            return FindEntity(name);
                        });
}

void SceneService::SyncBodies()
{
    RestoreSimulatedBodies();
    SyncBodiesIn(0.0f);
}

void SceneService::Step(float deltaTime, bool playing)
{
    // The touches a game reads are this call's steps' alone.
    begunTouches.clear();
    touchesBegun.clear();
    areTouchesFound = false;
    // And what shoved a character.
    for (auto&& [entity, character] : registry.storage<CharacterControllerComponent>().each())
    {
        (void)entity;
        character.shoveBody = 0;
        character.shoveOwner = 0;
        character.shoveVelocity = glm::vec3(0.0f);
        character.shoveSpeed = 0.0f;
    }

    if (playing)
    {
        // The clips first, so a behaviour or a game reading a joint this
        // frame reads the pose the frame draws: a prop held in a hand does
        // not trail it by a frame.
        AdvanceAnimators(deltaTime);
        // Particles stand where they are while a game holds the world, as the
        // bodies do.
        if (!areBodiesHeld)
        {
            MoveParticles(deltaTime);
        }
        if (areBodiesHeld)
        {
            // Held at the game's word (HoldBodies): no step, no behaviour and
            // no time taken into the accumulator, so nothing is owed when
            // they are let go. The world is still made to agree with what
            // was written; a pose a frame was drawn at between two steps
            // stays in its Transform (SceneBodies::SyncIn knows it), so the
            // picture stands where it stood.
            SyncBodiesIn(0.0f);
            PhysicsTiming::NoteFrame(0, true, static_cast<int>(groundTiles.size()));
        }
        else
        {
            StepPhysics(deltaTime);
        }
    }
    else
    {
        SyncBodies();
    }

    // A force is for the steps of the Step it was given before.
    bodyPushes.clear();
}

void SceneService::UseBehaviours(const ghost::ModuleBehaviours& behaviours)
{
    std::string problem;
    if (!behaviourModule.Use(behaviours, &kBehaviourHost, problem))
    {
        LogService::Log("[SceneService] Behaviours not used: " + problem + ".");
        return;
    }

    LogService::Log("[SceneService] The game's module carries " + std::to_string(behaviourModule.Count()) +
                    (behaviourModule.Count() == 1 ? " behaviour." : " behaviours."));
    CreateBehaviourInstances();
}

void SceneService::WriteAuthoredEnvironment(const EnvironmentSpec& environment)
{
    authoredScene.environment = environment;
}

void SceneService::WriteAuthoredTransform(const std::string& name, const TransformComponent& transform)
{
    entt::entity entity = FindEntity(name);
    if (entity != entt::null && registry.all_of<TransformComponent>(entity))
    {
        OwnTransform(entity) = transform;
        PlaceChildrenOf(entity);
    }

    for (EntitySpec& entitySpec : authoredScene.entities)
    {
        if (entitySpec.name != name)
        {
            continue;
        }

        CopyNumbers(transform, entitySpec.transform);
        break;
    }
}

bool SceneService::ReadLocalTransform(const std::string& name, TransformComponent& outTransform) const
{
    entt::entity entity = FindEntity(name);
    if (entity == entt::null || !registry.all_of<TransformComponent>(entity))
    {
        return false;
    }
    const ParentComponent* parent = registry.try_get<ParentComponent>(entity);
    outTransform = (parent != nullptr) ? parent->local : registry.get<TransformComponent>(entity);
    return true;
}

bool SceneService::WorldToLocal(const std::string& name, const TransformComponent& world,
                                TransformComponent& outLocal) const
{
    entt::entity entity = FindEntity(name);
    if (entity == entt::null)
    {
        return false;
    }
    const ParentComponent* parent = registry.try_get<ParentComponent>(entity);
    if (parent == nullptr || parent->parent == entt::null || !registry.valid(parent->parent) ||
        !registry.all_of<TransformComponent>(parent->parent))
    {
        outLocal = world;
        return true;
    }
    outLocal = TransformHierarchy::Relative(registry.get<TransformComponent>(parent->parent), world);
    return true;
}

bool SceneService::ReadParent(const std::string& name, std::string& outParent) const
{
    entt::entity entity = FindEntity(name);
    if (entity == entt::null)
    {
        return false;
    }
    const ParentComponent* parent = registry.try_get<ParentComponent>(entity);
    if (parent == nullptr || parent->parentName.empty())
    {
        return false;
    }
    outParent = parent->parentName;
    return true;
}

bool SceneService::SetAuthoredParent(const std::string& name, const std::string& parent, std::string& outProblem)
{
    entt::entity entity = FindEntity(name);
    if (entity == entt::null || !registry.all_of<TransformComponent>(entity))
    {
        outProblem = "No object is named \"" + name + "\".";
        return false;
    }
    entt::entity newParent = entt::null;
    if (!parent.empty())
    {
        newParent = FindEntity(parent);
        if (newParent == entt::null || !registry.all_of<TransformComponent>(newParent))
        {
            outProblem = "No object is named \"" + parent + "\".";
            return false;
        }
        if (IsSelfOrAbove(entity, newParent))
        {
            outProblem = "\"" + parent + "\" is " + name + " or below it, so it cannot be its parent.";
            return false;
        }
    }

    // Where it is now is where it stays: its own Transform is that place seen
    // from the new parent.
    TransformComponent world = registry.get<TransformComponent>(entity);
    TransformComponent local = world;
    UnlinkChild(entity);
    if (newParent == entt::null)
    {
        registry.remove<ParentComponent>(entity);
    }
    else
    {
        local = TransformHierarchy::Relative(registry.get<TransformComponent>(newParent), world);
        ParentComponent child;
        child.parentName = parent;
        child.local = local;
        registry.emplace_or_replace<ParentComponent>(entity, child);
        LinkChild(entity, newParent);
    }
    NoteObjectsChanged();

    for (EntitySpec& entitySpec : authoredScene.entities)
    {
        if (entitySpec.name == name)
        {
            entitySpec.transform.parent = parent;
            CopyNumbers(local, entitySpec.transform);
            break;
        }
    }

    PlaceChildrenOf(entity);
    return true;
}

TransformComponent& SceneService::OwnTransform(entt::entity entity)
{
    ParentComponent* parent = registry.try_get<ParentComponent>(entity);
    if (parent != nullptr)
    {
        return parent->local;
    }
    return registry.get<TransformComponent>(entity);
}

std::vector<entt::entity> SceneService::ChildrenOf(entt::entity parent) const
{
    std::unordered_map<entt::entity, std::vector<entt::entity>>::const_iterator found = childrenByParent.find(parent);
    if (found == childrenByParent.end())
    {
        return {};
    }
    return found->second;
}

void SceneService::LinkChild(entt::entity child, entt::entity parent)
{
    registry.get<ParentComponent>(child).parent = parent;
    childrenByParent[parent].push_back(child);
}

void SceneService::UnlinkChild(entt::entity child)
{
    ParentComponent* parent = registry.valid(child) ? registry.try_get<ParentComponent>(child) : nullptr;
    if (parent == nullptr || parent->parent == entt::null)
    {
        return;
    }
    std::unordered_map<entt::entity, std::vector<entt::entity>>::iterator siblings =
        childrenByParent.find(parent->parent);
    if (siblings != childrenByParent.end())
    {
        siblings->second.erase(std::remove(siblings->second.begin(), siblings->second.end(), child),
                               siblings->second.end());
        if (siblings->second.empty())
        {
            childrenByParent.erase(siblings);
        }
    }
    parent->parent = entt::null;
}

bool SceneService::IsSelfOrAbove(entt::entity ancestor, entt::entity entity) const
{
    // A walk up from `entity`, at most one step for every child there is, so a
    // loop above it that `ancestor` is no part of cannot hold it.
    auto placed = registry.view<ParentComponent>();
    size_t stepsLeft = placed.size() + 1;
    entt::entity current = entity;
    while (current != entt::null && stepsLeft > 0)
    {
        if (current == ancestor)
        {
            return true;
        }
        --stepsLeft;
        const ParentComponent* parent = registry.valid(current) ? registry.try_get<ParentComponent>(current) : nullptr;
        if (parent == nullptr)
        {
            return false;
        }
        current = parent->parent;
    }
    return false;
}

void SceneService::ResolveParents()
{
    if (waitingChildren.empty())
    {
        return;
    }

    // Only the children still waiting for their parent: one whose parent is
    // not made yet stands as a root until it is — a scene may list a child
    // before its parent, and an undone delete puts a child back before the
    // parent it is waiting for. A loop, which only names written in a turn of
    // their own can close (the parser opens a file's; SetAuthoredParent
    // refuses one), is opened at the child that would close it, which stands
    // as a root.
    std::vector<entt::entity> stillWaiting;
    std::vector<entt::entity> cut;
    for (entt::entity child : waitingChildren)
    {
        ParentComponent* parent = registry.valid(child) ? registry.try_get<ParentComponent>(child) : nullptr;
        if (parent == nullptr || parent->parent != entt::null)
        {
            continue;
        }
        entt::entity found = FindEntity(parent->parentName);
        if (found == entt::null || found == child)
        {
            stillWaiting.push_back(child);
            continue;
        }
        if (IsSelfOrAbove(child, found))
        {
            cut.push_back(child);
            continue;
        }
        LinkChild(child, found);
        NoteObjectsChanged();
    }
    waitingChildren = std::move(stillWaiting);

    for (entt::entity child : cut)
    {
        const std::string& name = registry.get<NameComponent>(child).name;
        LogService::Log("[SceneService] " + name + "'s parents lead back to it; it stands as a root.");
        registry.get<TransformComponent>(child) = registry.get<ParentComponent>(child).local;
        registry.remove<ParentComponent>(child);
        NoteObjectsChanged();
        for (EntitySpec& entitySpec : authoredScene.entities)
        {
            if (entitySpec.name == name)
            {
                entitySpec.transform.parent.clear();
                break;
            }
        }
    }
}

void SceneService::PlaceChildren()
{
    auto placed = registry.view<ParentComponent>();
    if (placed.size() == 0)
    {
        return;
    }
    ++placementPass;
    if (placementPass == 0)
    {
        ++placementPass;
    }
    for (entt::entity child : placed)
    {
        PlaceChild(child);
    }
}

void SceneService::PlaceChild(entt::entity child)
{
    // Nothing here emplaces or removes, so the reference holds through the
    // parent's placing above it.
    ParentComponent& parent = registry.get<ParentComponent>(child);
    if (parent.placedInPass == placementPass)
    {
        return;
    }
    parent.placedInPass = placementPass;

    TransformComponent world = parent.local;
    if (parent.parent != entt::null && registry.valid(parent.parent) &&
        registry.all_of<TransformComponent>(parent.parent))
    {
        if (registry.all_of<ParentComponent>(parent.parent))
        {
            PlaceChild(parent.parent);
        }
        world = TransformHierarchy::Compose(registry.get<TransformComponent>(parent.parent), parent.local);
    }
    registry.get<TransformComponent>(child) = world;
}

void SceneService::PlaceChildrenOf(entt::entity entity)
{
    // The entity itself first, when it is a child, from where its parent is
    // now; then everything below it, through the index of children, so a
    // write costs what hangs below the written entity and no more.
    const ParentComponent* own = registry.try_get<ParentComponent>(entity);
    if (own != nullptr)
    {
        TransformComponent world = own->local;
        if (own->parent != entt::null && registry.valid(own->parent) &&
            registry.all_of<TransformComponent>(own->parent))
        {
            world = TransformHierarchy::Compose(registry.get<TransformComponent>(own->parent), own->local);
        }
        registry.get<TransformComponent>(entity) = world;
    }
    if (childrenByParent.empty() || childrenByParent.find(entity) == childrenByParent.end())
    {
        return;
    }

    // At most one placing for every child there is, so a loop could not hold
    // it either.
    size_t placingsLeft = registry.view<ParentComponent>().size();
    std::vector<entt::entity> pending;
    pending.push_back(entity);
    while (!pending.empty())
    {
        entt::entity above = pending.back();
        pending.pop_back();
        std::unordered_map<entt::entity, std::vector<entt::entity>>::const_iterator children =
            childrenByParent.find(above);
        if (children == childrenByParent.end())
        {
            continue;
        }
        const TransformComponent& aboveWorld = registry.get<TransformComponent>(above);
        for (entt::entity child : children->second)
        {
            if (placingsLeft == 0)
            {
                return;
            }
            --placingsLeft;
            registry.get<TransformComponent>(child) =
                TransformHierarchy::Compose(aboveWorld, registry.get<ParentComponent>(child).local);
            pending.push_back(child);
        }
    }
}

void SceneService::NoteObjectsChanged()
{
    objectsVersion = ++g_lastObjectsVersion;
}

SceneObjectHandle SceneService::HandleOf(entt::entity entity) const
{
    SceneObjectHandle handle;
    if (entity != entt::null && registry.valid(entity))
    {
        handle.entity = entity;
        handle.world = worldGeneration;
    }
    return handle;
}

entt::entity SceneService::EntityOf(SceneObjectHandle handle) const
{
    if (handle.entity == entt::null || handle.world != worldGeneration || !registry.valid(handle.entity) ||
        !registry.all_of<TransformComponent>(handle.entity))
    {
        return entt::null;
    }
    return handle.entity;
}

SceneObjectHandle SceneService::FindObject(const std::string& name) const
{
    return HandleOf(FindEntity(name));
}

bool SceneService::IsSpawned(const std::string& name) const
{
    entt::entity entity = FindEntity(name);
    return entity != entt::null && registry.all_of<SpawnedComponent>(entity);
}

bool SceneService::IsAlive(SceneObjectHandle handle) const
{
    return EntityOf(handle) != entt::null;
}

std::string SceneService::NameOf(SceneObjectHandle handle) const
{
    entt::entity entity = EntityOf(handle);
    return (entity == entt::null) ? std::string() : registry.get<NameComponent>(entity).name;
}

SceneObjectHandle SceneService::SpawnObject(const EntitySpec& entitySpec, SceneObjectHandle parent)
{
    if (entitySpec.name.empty() || FindEntity(entitySpec.name) != entt::null)
    {
        return SceneObjectHandle();
    }
    entt::entity parentEntity = EntityOf(parent);
    if (!parent.IsNull() && parentEntity == entt::null)
    {
        return SceneObjectHandle();
    }

    EntitySpec spawned = entitySpec;
    if (parentEntity != entt::null)
    {
        spawned.transform.parent = registry.get<NameComponent>(parentEntity).name;
    }
    entt::entity entity = CreateEntity(spawned);
    registry.emplace<SpawnedComponent>(entity);
    ResolveParents();
    // It, and any child that waited for it, which ResolveParents linked.
    PlaceChildrenOf(entity);
    // Behaviours are made for every entity that lacks one, which walks them
    // all: only when this one has one to make.
    if (!spawned.behaviourName.empty())
    {
        CreateBehaviourInstances();
    }
    return HandleOf(entity);
}

bool SceneService::Despawn(SceneObjectHandle handle)
{
    entt::entity entity = EntityOf(handle);
    if (entity == entt::null)
    {
        return false;
    }
    DestroyEntity(entity);
    return true;
}

bool SceneService::WriteTransform(SceneObjectHandle handle, const TransformComponent& transform)
{
    entt::entity entity = EntityOf(handle);
    if (entity == entt::null)
    {
        return false;
    }
    OwnTransform(entity) = transform;
    PlaceChildrenOf(entity);
    return true;
}

bool SceneService::ReadTransform(SceneObjectHandle handle, TransformComponent& outWorld) const
{
    entt::entity entity = EntityOf(handle);
    if (entity == entt::null)
    {
        return false;
    }
    outWorld = registry.get<TransformComponent>(entity);
    return true;
}

bool SceneService::ReadLocalTransform(SceneObjectHandle handle, TransformComponent& outLocal) const
{
    entt::entity entity = EntityOf(handle);
    if (entity == entt::null)
    {
        return false;
    }
    const ParentComponent* parent = registry.try_get<ParentComponent>(entity);
    outLocal = (parent != nullptr) ? parent->local : registry.get<TransformComponent>(entity);
    return true;
}

bool SceneService::WriteText(SceneObjectHandle handle, const std::string& text)
{
    entt::entity entity = EntityOf(handle);
    TextRendererComponent* textRenderer =
        (entity == entt::null) ? nullptr : registry.try_get<TextRendererComponent>(entity);
    if (textRenderer == nullptr)
    {
        return false;
    }
    textRenderer->text = text;
    return true;
}

bool SceneService::WriteSpriteColor(SceneObjectHandle handle, const std::string& colorHex)
{
    entt::entity entity = EntityOf(handle);
    SpriteRendererComponent* spriteRenderer =
        (entity == entt::null) ? nullptr : registry.try_get<SpriteRendererComponent>(entity);
    if (spriteRenderer == nullptr || !IsReadableColor(colorHex))
    {
        return false;
    }
    spriteRenderer->colorHex = colorHex;
    return true;
}

bool SceneService::WriteSpriteRenderer(SceneObjectHandle handle, const SpriteRendererSpec& spriteRenderer)
{
    entt::entity entity = EntityOf(handle);
    SpriteRendererComponent* component =
        (entity == entt::null) ? nullptr : registry.try_get<SpriteRendererComponent>(entity);
    if (component == nullptr || !IsReadableColor(spriteRenderer.colorHex) ||
        !IsReadableColor(spriteRenderer.outlineColorHex))
    {
        return false;
    }
    *component = SpriteRendererOf(spriteRenderer);
    return true;
}

bool SceneService::WriteDecal(SceneObjectHandle handle, const DecalSpec& decal)
{
    entt::entity entity = EntityOf(handle);
    DecalComponent* component = (entity == entt::null) ? nullptr : registry.try_get<DecalComponent>(entity);
    if (component == nullptr || !IsReadableColor(decal.colorHex))
    {
        return false;
    }
    *component = DecalOf(decal);
    return true;
}

bool SceneService::WriteTextRenderer(SceneObjectHandle handle, const TextRendererSpec& textRenderer)
{
    entt::entity entity = EntityOf(handle);
    TextRendererComponent* component =
        (entity == entt::null) ? nullptr : registry.try_get<TextRendererComponent>(entity);
    if (component == nullptr || !IsReadableColor(textRenderer.colorHex))
    {
        return false;
    }
    *component = TextRendererOf(textRenderer);
    return true;
}

bool SceneService::MeasureText(const std::string& font, const std::string& text, TextMeasure& outMeasure) const
{
    TextRendererSpec textRenderer;
    textRenderer.font = font;
    textRenderer.text = text;
    return MeasureText(textRenderer, outMeasure);
}

bool SceneService::MeasureText(const TextRendererSpec& textRenderer, TextMeasure& outMeasure) const
{
    const GhostText::Font* face = Contexts::Get<AssetService>()->FontForName(textRenderer.font);
    if (face == nullptr || !(face->LineUnits() > 0.0f))
    {
        return false;
    }
    GhostText::TextSpacing spacing;
    spacing.letterSpacingEms = textRenderer.letterSpacing;
    spacing.tabularFigures = textRenderer.tabularFigures;
    GhostText::LaidLine line =
        GhostText::TextLayout::Lay(*face, textRenderer.text, GhostText::TextAlign::Left, spacing);
    outMeasure.width = line.width;
    outMeasure.ascent = face->Ascent() / face->LineUnits();
    outMeasure.descent = face->Descent() / face->LineUnits();
    outMeasure.baseline = line.baselineY;
    return true;
}

bool SceneService::WriteMeshColor(SceneObjectHandle handle, const std::string& colorHex)
{
    entt::entity entity = EntityOf(handle);
    MeshRendererComponent* meshRenderer =
        (entity == entt::null) ? nullptr : registry.try_get<MeshRendererComponent>(entity);
    if (meshRenderer == nullptr || !IsReadableColor(colorHex))
    {
        return false;
    }
    meshRenderer->colorHex = colorHex;
    return true;
}

bool SceneService::WriteMeshUvOffset(SceneObjectHandle handle, float uvOffsetX, float uvOffsetY)
{
    entt::entity entity = EntityOf(handle);
    MeshRendererComponent* meshRenderer =
        (entity == entt::null) ? nullptr : registry.try_get<MeshRendererComponent>(entity);
    if (meshRenderer == nullptr || !std::isfinite(uvOffsetX) || !std::isfinite(uvOffsetY))
    {
        return false;
    }
    meshRenderer->uvOffsetX = uvOffsetX;
    meshRenderer->uvOffsetY = uvOffsetY;
    return true;
}

bool SceneService::WriteOutline(SceneObjectHandle handle, const OutlineComponent& outline)
{
    entt::entity entity = EntityOf(handle);
    if (entity == entt::null || !registry.all_of<MeshRendererComponent>(entity) || !IsReadableColor(outline.colorHex) ||
        !IsReadableColor(outline.edgeColorHex))
    {
        return false;
    }
    for (float value : {outline.opacity, outline.linePoints, outline.edgePoints, outline.edgeOpacity,
                        outline.fillOpacity, outline.inFrontMetres, outline.mostMetres})
    {
        if (!std::isfinite(value))
        {
            return false;
        }
    }
    registry.emplace_or_replace<OutlineComponent>(entity, outline);
    return true;
}

bool SceneService::ClearOutline(SceneObjectHandle handle)
{
    entt::entity entity = EntityOf(handle);
    return entity != entt::null && registry.remove<OutlineComponent>(entity) > 0;
}

void SceneService::RefreshAnimator(entt::entity entity, AnimatorComponent& animator)
{
    if (animator.state == nullptr)
    {
        animator.state = std::make_shared<AnimatorState>();
    }
    const MeshRendererComponent* render = registry.try_get<MeshRendererComponent>(entity);
    std::shared_ptr<const MeshRig> rig =
        (render != nullptr) ? Contexts::Get<AssetService>()->RigForName(render->meshName) : nullptr;
    animator.state->UseRig(rig);
    if (animator.state->PlayingName() != animator.clip)
    {
        if (!animator.state->Play(animator.clip, 0.0f))
        {
            const NameComponent* name = registry.try_get<NameComponent>(entity);
            LogService::Log("[SceneService] The Animator of \"" + ((name != nullptr) ? name->name : std::string()) +
                            "\" plays \"" + animator.clip + "\", which " + render->meshName +
                            " has no clip by; it stands in its rest pose.");
        }
    }
}

bool SceneService::PoseAnimator(entt::entity entity)
{
    AnimatorComponent* animator = registry.try_get<AnimatorComponent>(entity);
    if (animator == nullptr)
    {
        return false;
    }
    RefreshAnimator(entity, *animator);
    // Where the object is drawn now: what a joint it holds on a point in the
    // world is reached through (inverse-kinematics.md D6).
    const TransformComponent* transform = registry.try_get<TransformComponent>(entity);
    if (transform != nullptr)
    {
        animator->state->UsePlacement(ObjectModel(*transform));
    }
    // A limp one is posed as its limbs lie, seen from where its object is.
    const RagdollComponent* limp = registry.try_get<RagdollComponent>(entity);
    if (limp != nullptr && transform != nullptr)
    {
        std::vector<RigNodePose> pose;
        RagdollPose::LocalPose(limp->binding, SceneBodies::ShownLimbs(*limp), ObjectModel(*transform), pose);
        animator->state->Hold(pose);
    }
    return animator->state->Pose();
}

AnimatorComponent* SceneService::RiggedAnimatorOf(SceneObjectHandle handle, std::string& outProblem)
{
    entt::entity entity = EntityOf(handle);
    if (entity == entt::null)
    {
        outProblem = "there is no such object (its handle is dead)";
        return nullptr;
    }
    AnimatorComponent* animator = registry.try_get<AnimatorComponent>(entity);
    if (animator == nullptr)
    {
        outProblem = "it has no Animator";
        return nullptr;
    }
    RefreshAnimator(entity, *animator);
    if (animator->state->Rig() == nullptr)
    {
        outProblem = "its mesh carries no rig";
        return nullptr;
    }
    return animator;
}

bool SceneService::ReachJoint(SceneObjectHandle handle, const std::string& joint, const JointReach& reach,
                              std::string* outProblem)
{
    std::string problem;
    AnimatorComponent* animator = RiggedAnimatorOf(handle, problem);
    if (animator == nullptr || !animator->state->Reach(joint, reach, problem))
    {
        if (outProblem != nullptr)
        {
            *outProblem = problem;
        }
        return false;
    }
    return true;
}

bool SceneService::WriteJoint(SceneObjectHandle handle, const std::string& joint, const JointWrite& write,
                              std::string* outProblem)
{
    std::string problem;
    AnimatorComponent* animator = RiggedAnimatorOf(handle, problem);
    if (animator == nullptr || !animator->state->Write(joint, write, problem))
    {
        if (outProblem != nullptr)
        {
            *outProblem = problem;
        }
        return false;
    }
    return true;
}

bool SceneService::ClearJoints(SceneObjectHandle handle, const std::vector<std::string>& joints)
{
    entt::entity entity = EntityOf(handle);
    AnimatorComponent* animator = (entity != entt::null) ? registry.try_get<AnimatorComponent>(entity) : nullptr;
    if (animator == nullptr)
    {
        return false;
    }
    RefreshAnimator(entity, *animator);
    if (joints.empty())
    {
        animator->state->Clear(std::string());
        return true;
    }
    for (const std::string& joint : joints)
    {
        if (!joint.empty())
        {
            animator->state->Clear(joint);
        }
    }
    return true;
}

bool SceneService::SpringJoint(SceneObjectHandle handle, const std::string& joint, const JointSpring& spring,
                               std::string* outProblem)
{
    std::string problem;
    AnimatorComponent* animator = RiggedAnimatorOf(handle, problem);
    if (animator == nullptr || !animator->state->Spring(joint, spring, problem))
    {
        if (outProblem != nullptr)
        {
            *outProblem = problem;
        }
        return false;
    }
    return true;
}

bool SceneService::ClearSprings(SceneObjectHandle handle, const std::string& joint)
{
    entt::entity entity = EntityOf(handle);
    AnimatorComponent* animator = (entity != entt::null) ? registry.try_get<AnimatorComponent>(entity) : nullptr;
    if (animator == nullptr)
    {
        return false;
    }
    RefreshAnimator(entity, *animator);
    animator->state->ClearSpring(joint);
    return true;
}

bool SceneService::StartRagdoll(SceneObjectHandle handle, const RagdollSpec& spec, const RagdollThrow& thrown,
                                std::string* outProblem)
{
    std::string problem;
    AnimatorComponent* animator = RiggedAnimatorOf(handle, problem);
    entt::entity entity = EntityOf(handle);
    bool isStarted = false;
    if (animator != nullptr && registry.all_of<RagdollComponent>(entity))
    {
        problem = "it is limp already";
    }
    else if (animator != nullptr && PoseAnimator(entity))
    {
        isStarted = SceneBodies::StartRagdoll(registry, *physicsWorld, authoredScene.physics, entity,
                                              *animator->state->Rig(), animator->state->NodeMatrices(), spec, thrown,
                                              problem);
    }
    if (!isStarted && outProblem != nullptr)
    {
        *outProblem = problem;
    }
    return isStarted;
}

bool SceneService::StopRagdoll(SceneObjectHandle handle)
{
    entt::entity entity = EntityOf(handle);
    if (entity == entt::null || !registry.all_of<RagdollComponent>(entity))
    {
        return false;
    }
    // Posed once more where its object is now, which is the pose it keeps.
    PoseAnimator(entity);
    registry.remove<RagdollComponent>(entity);
    return true;
}

bool SceneService::PushRagdoll(SceneObjectHandle handle, const glm::vec3& velocity)
{
    entt::entity entity = EntityOf(handle);
    const RagdollComponent* limp = (entity != entt::null) ? registry.try_get<RagdollComponent>(entity) : nullptr;
    if (limp == nullptr || !std::isfinite(velocity.x) || !std::isfinite(velocity.y) || !std::isfinite(velocity.z))
    {
        return false;
    }
    physicsWorld->PushRagdoll(limp->ragdoll, velocity);
    return true;
}

bool SceneService::ReadRagdoll(SceneObjectHandle handle, RagdollReading& outReading) const
{
    outReading = RagdollReading();
    entt::entity entity = EntityOf(handle);
    const RagdollComponent* limp = (entity != entt::null) ? registry.try_get<RagdollComponent>(entity) : nullptr;
    std::vector<PhysicsWorld::State> limbs;
    if (limp == nullptr || !physicsWorld->ReadRagdoll(limp->ragdoll, limbs, &outReading.lowest) || limbs.empty())
    {
        return false;
    }
    outReading.position = limbs[0].position;
    outReading.rotation = limbs[0].rotation;
    outReading.drawnPosition = SceneBodies::ShownLimbs(*limp)[0].position;
    for (const PhysicsWorld::State& limb : limbs)
    {
        outReading.velocity += limb.velocity / static_cast<float>(limbs.size());
        outReading.quickestLimb = std::max(outReading.quickestLimb, glm::length(limb.velocity));
        outReading.isAwake = outReading.isAwake || limb.isAwake;
    }
    return true;
}

void SceneService::PoseAnimators()
{
    auto animators = registry.view<AnimatorComponent>();
    for (entt::entity entity : animators)
    {
        PoseAnimator(entity);
    }
}

void SceneService::MoveParticles(float deltaTime)
{
    particleSeconds += deltaTime;
    // A run begins with none of what the stopped world was shown moving.
    PreviewParticles(std::string(), 0.0f);
    auto systems = registry.view<TransformComponent, ParticleSystemComponent>();
    for (entt::entity entity : systems)
    {
        const ParticleSystemComponent& system = systems.get<ParticleSystemComponent>(entity);
        if (system.motion.has_value() && system.mode == ParticleMode::Puff && system.particles != nullptr)
        {
            MoveSystem(entity, system.motion.value().perSecond, deltaTime);
        }
    }
}

void SceneService::MoveSystem(entt::entity entity, float perSecond, float deltaTime)
{
    ParticleSystemComponent& system = registry.get<ParticleSystemComponent>(entity);
    const ParticleMotion& motion = system.motion.value();
    ParticleSet& set = *system.particles;
    if (perSecond > 0.0f)
    {
        const TransformComponent& transform = registry.get<TransformComponent>(entity);
        ParticleThrow thrown;
        thrown.position = glm::vec3(transform.x, transform.y, transform.z);
        thrown.way = RotationMath::ToQuat(transform.rotation) * glm::vec3(0.0f, 0.0f, -1.0f);
        // Whole ones, the rest owed to the next frame. Throw's chance of one
        // more is of what is left over, which is then none.
        set.owed += std::min(perSecond * deltaTime, motion.most);
        thrown.count = std::floor(set.owed);
        set.owed -= thrown.count;
        ParticleMover::Throw(motion, thrown, set);
    }
    ParticleMover::Step(motion, particleWind, particleSeconds, deltaTime, set);
}

bool SceneService::PreviewParticles(const std::string& name, float deltaTime)
{
    constexpr float kShownAtOnce = 30.0f;
    if (name != previewedParticles)
    {
        ClearParticles(FindObject(previewedParticles));
        previewedParticles = name;
    }
    entt::entity entity = name.empty() ? entt::entity(entt::null) : EntityOf(FindObject(name));
    const ParticleSystemComponent* system =
        (entity == entt::null) ? nullptr : registry.try_get<ParticleSystemComponent>(entity);
    if (system == nullptr || !system->motion.has_value() || system->mode != ParticleMode::Puff ||
        system->particles == nullptr)
    {
        return false;
    }
    const ParticleMotion& motion = system->motion.value();
    const float life = std::max(motion.lifeSeconds + 0.5f * motion.lifeSecondsMore, 0.05f);
    particleSeconds += deltaTime;
    MoveSystem(entity, (motion.perSecond > 0.0f) ? motion.perSecond : kShownAtOnce / life, deltaTime);
    return true;
}

int SceneService::EmitParticles(SceneObjectHandle handle, const ParticleThrow& thrown)
{
    entt::entity entity = EntityOf(handle);
    ParticleSystemComponent* system =
        (entity == entt::null) ? nullptr : registry.try_get<ParticleSystemComponent>(entity);
    if (system == nullptr || !system->motion.has_value() || system->particles == nullptr)
    {
        return 0;
    }
    return ParticleMover::Throw(system->motion.value(), thrown, *system->particles);
}

void SceneService::ClearParticles(SceneObjectHandle handle)
{
    if (ParticleSet* set = Particles(handle))
    {
        set->meshes.clear();
        set->puffs.clear();
        set->veils.clear();
        set->moved.clear();
        set->owed = 0.0f;
    }
}

void SceneService::AdvanceAnimators(float deltaTime)
{
    auto animators = registry.view<AnimatorComponent>();
    for (entt::entity entity : animators)
    {
        AnimatorComponent& animator = animators.get<AnimatorComponent>(entity);
        RefreshAnimator(entity, animator);
        animator.state->Advance(deltaTime, animator.speed, animator.loop);
    }
}

bool SceneService::PlayClip(SceneObjectHandle handle, const std::string& clip, const ClipPlay& play)
{
    entt::entity entity = EntityOf(handle);
    AnimatorComponent* animator = (entity != entt::null) ? registry.try_get<AnimatorComponent>(entity) : nullptr;
    if (animator == nullptr)
    {
        return false;
    }
    // Posed first, so a fade starts from what is shown now.
    PoseAnimator(entity);
    const std::shared_ptr<const MeshRig>& rig = animator->state->Rig();
    if (rig == nullptr || (!clip.empty() && Animation::FindClip(*rig, clip) < 0) || !std::isfinite(play.speed))
    {
        return false;
    }
    animator->clip = clip;
    animator->speed = play.speed;
    animator->loop = play.loop;
    animator->state->Play(clip, std::isfinite(play.fadeSeconds) ? std::max(play.fadeSeconds, 0.0f) : 0.0f);
    return true;
}

bool SceneService::SetClipSpeed(SceneObjectHandle handle, float speed)
{
    entt::entity entity = EntityOf(handle);
    AnimatorComponent* animator = (entity != entt::null) ? registry.try_get<AnimatorComponent>(entity) : nullptr;
    if (animator == nullptr || !std::isfinite(speed))
    {
        return false;
    }
    animator->speed = speed;
    return true;
}

bool SceneService::SetClipLooping(SceneObjectHandle handle, bool loop)
{
    entt::entity entity = EntityOf(handle);
    AnimatorComponent* animator = (entity != entt::null) ? registry.try_get<AnimatorComponent>(entity) : nullptr;
    if (animator == nullptr)
    {
        return false;
    }
    animator->loop = loop;
    return true;
}

bool SceneService::ReadAnimator(SceneObjectHandle handle, AnimatorReading& outReading)
{
    entt::entity entity = EntityOf(handle);
    AnimatorComponent* animator = (entity != entt::null) ? registry.try_get<AnimatorComponent>(entity) : nullptr;
    if (animator == nullptr)
    {
        return false;
    }
    PoseAnimator(entity);
    const AnimatorState& state = *animator->state;
    outReading = AnimatorReading();
    outReading.clip = animator->clip;
    outReading.hasClip = state.ClipIndex() >= 0;
    outReading.seconds = state.Seconds();
    outReading.clipSeconds = state.ClipSeconds();
    outReading.speed = animator->speed;
    outReading.loop = animator->loop;
    outReading.isFinished = state.IsFinished();
    outReading.isFading = state.IsFading();
    if (state.Rig() != nullptr)
    {
        for (const RigClip& clip : state.Rig()->clips)
        {
            outReading.clips.push_back(clip.name);
        }
        for (const RigNode& node : state.Rig()->nodes)
        {
            outReading.joints.push_back(node.name);
        }
    }
    // What the game holds and writes, each reach with the joints its chain
    // turns as the rig names them.
    outReading.writes = state.Writes();
    outReading.reaches = state.Reaches();
    outReading.springs = state.Springs();
    for (size_t index = 0; index < outReading.reaches.size(); ++index)
    {
        std::string root;
        std::string middle;
        state.ReachChainJoints(index, root, middle);
        outReading.reaches[index].reach.rootJoint = root;
        outReading.reaches[index].reach.middleJoint = middle;
    }
    return true;
}

bool SceneService::ReadJoint(SceneObjectHandle handle, const std::string& joint, TransformComponent& outWorld)
{
    entt::entity entity = EntityOf(handle);
    if (entity == entt::null || !registry.all_of<TransformComponent>(entity))
    {
        return false;
    }

    // The node's matrix in the mesh's space: the pose's, or the rest's.
    glm::mat4 nodeMatrix(1.0f);
    AnimatorComponent* animator = registry.try_get<AnimatorComponent>(entity);
    if (animator != nullptr)
    {
        if (!PoseAnimator(entity))
        {
            return false;
        }
        int node = Animation::FindNode(*animator->state->Rig(), joint);
        if (node < 0)
        {
            return false;
        }
        nodeMatrix = animator->state->NodeMatrices()[static_cast<size_t>(node)];
    }
    else
    {
        const MeshRendererComponent* render = registry.try_get<MeshRendererComponent>(entity);
        std::shared_ptr<const MeshRig> rig =
            (render != nullptr) ? Contexts::Get<AssetService>()->RigForName(render->meshName) : nullptr;
        int node = (rig != nullptr) ? Animation::FindNode(*rig, joint) : -1;
        if (node < 0)
        {
            return false;
        }
        std::vector<RigNodePose> local;
        std::vector<glm::mat4> world;
        Animation::RestPose(*rig, local);
        Animation::WorldMatrices(*rig, local, world);
        nodeMatrix = world[static_cast<size_t>(node)];
    }

    RigNodePose placed = Animation::PoseOfMatrix(ObjectModel(registry.get<TransformComponent>(entity)) * nodeMatrix);
    outWorld = TransformComponent();
    outWorld.x = placed.translation.x;
    outWorld.y = placed.translation.y;
    outWorld.z = placed.translation.z;
    outWorld.rotation = RotationMath::Normalized(RotationMath::FromQuat(placed.rotation));
    outWorld.scaleX = placed.scale.x;
    outWorld.scaleY = placed.scale.y;
    outWorld.scaleZ = placed.scale.z;
    return true;
}

ParticleSet* SceneService::Particles(SceneObjectHandle handle)
{
    entt::entity entity = EntityOf(handle);
    ParticleSystemComponent* particleSystem =
        (entity == entt::null) ? nullptr : registry.try_get<ParticleSystemComponent>(entity);
    return (particleSystem != nullptr) ? particleSystem->particles.get() : nullptr;
}

void SceneService::SetGeneratedMesh(const std::string& name, GeneratedMesh mesh)
{
    // The same mesh as the one it has keeps that one, and its version, so
    // nothing that draws it makes it again (raster's buffers, the path
    // tracer's structure; path-tracing.md M5).
    std::map<std::string, GeneratedMeshComponent>::const_iterator kept = generatedMeshes.find(name);
    if (kept == generatedMeshes.end() || kept->second.mesh == nullptr || !IsSameMesh(*kept->second.mesh, mesh))
    {
        generatedMeshes[name] = MadeMeshOf(std::move(mesh), nextGeneratedMeshVersion++);
    }

    entt::entity entity = FindEntity(name);
    if (entity != entt::null)
    {
        PutMadeMesh(entity);
    }
}

void SceneService::ClearGeneratedMesh(const std::string& name)
{
    generatedMeshes.erase(name);

    entt::entity entity = FindEntity(name);
    if (entity != entt::null)
    {
        PutMadeMesh(entity);
    }
}

bool SceneService::SetSharedMesh(const std::string& meshName, GeneratedMesh mesh)
{
    if (!IsSharedMeshName(meshName))
    {
        LogService::Log("[Scene] No shared mesh \"" + meshName + "\": its name must start with \"" +
                        std::string(SharedMeshPrefix) + "\".");
        return false;
    }
    std::map<std::string, GeneratedMeshComponent>::const_iterator kept = sharedMeshes.find(meshName);
    if (kept != sharedMeshes.end() && kept->second.mesh != nullptr && IsSameMesh(*kept->second.mesh, mesh))
    {
        return true;
    }
    sharedMeshes[meshName] = MadeMeshOf(std::move(mesh), nextGeneratedMeshVersion++);

    auto drawn = registry.view<MeshRendererComponent>();
    for (entt::entity entity : drawn)
    {
        if (drawn.get<MeshRendererComponent>(entity).meshName == meshName)
        {
            PutMadeMesh(entity);
        }
    }
    return true;
}

void SceneService::ClearSharedMesh(const std::string& meshName)
{
    if (sharedMeshes.erase(meshName) == 0)
    {
        return;
    }
    auto drawn = registry.view<MeshRendererComponent>();
    for (entt::entity entity : drawn)
    {
        if (drawn.get<MeshRendererComponent>(entity).meshName == meshName)
        {
            PutMadeMesh(entity);
        }
    }
}

const GeneratedMeshComponent* SceneService::SharedMesh(const std::string& meshName) const
{
    std::map<std::string, GeneratedMeshComponent>::const_iterator found = sharedMeshes.find(meshName);
    return (found != sharedMeshes.end()) ? &found->second : nullptr;
}

void SceneService::PutMadeMesh(entt::entity entity)
{
    const GeneratedMeshComponent* made = nullptr;
    const MeshRendererComponent* meshRenderer = registry.try_get<MeshRendererComponent>(entity);
    if (meshRenderer != nullptr && IsSharedMeshName(meshRenderer->meshName))
    {
        made = SharedMesh(meshRenderer->meshName);
    }
    else
    {
        const NameComponent* name = registry.try_get<NameComponent>(entity);
        std::map<std::string, GeneratedMeshComponent>::const_iterator own =
            (name != nullptr) ? generatedMeshes.find(name->name) : generatedMeshes.end();
        made = (own != generatedMeshes.end()) ? &own->second : nullptr;
    }
    if (made != nullptr)
    {
        registry.emplace_or_replace<GeneratedMeshComponent>(entity, *made);
    }
    else
    {
        registry.remove<GeneratedMeshComponent>(entity);
    }
}

namespace
{
    // The layout of a layer the engine lays for a GroundLayer component with
    // no game's layer (ground-layer-component.md D4): a grid of one chunk of
    // one texel, its coverage that texel, with the layer past it, so it is
    // whole on all of the object's ground.
    GroundLayerSpec SceneLaidGroundLayer()
    {
        GroundLayerSpec spec;
        spec.chunksX = 1;
        spec.chunksZ = 1;
        spec.texelsPerChunkSide = 1;
        spec.coverageTexelsPerChunkSide = 1;
        spec.residentChunks = 1;
        spec.beyond = GroundLayerChunkState::Full;
        return spec;
    }
}

std::shared_ptr<GroundLayer> SceneService::SetGroundLayer(const std::string& name, const GroundLayerSpec& spec)
{
    std::string problem = GroundLayer::Problem(spec);
    if (!problem.empty())
    {
        LogService::Log("[Scene] No ground layer for \"" + name + "\": " + problem);
        return nullptr;
    }

    // An object with the GroundLayer component keeps its look: the game's
    // spec is the layout (ground-layer-component.md D4).
    GroundLayerSpec laid = spec;
    GroundLayerComponent component;
    auto kept = groundLayers.find(name);
    if (kept != groundLayers.end() && kept->second.isFromScene && kept->second.layer != nullptr)
    {
        static_cast<GroundLayerLook&>(laid) = static_cast<const GroundLayerLook&>(kept->second.layer->Spec());
        component.isFromScene = true;
        problem = GroundLayer::Problem(laid);
        if (!problem.empty())
        {
            LogService::Log("[Scene] No ground layer for \"" + name + "\" in its component's look: " + problem);
            return nullptr;
        }
    }
    component.layer = std::make_shared<GroundLayer>(laid);
    groundLayers[name] = component;

    entt::entity entity = FindEntity(name);
    if (entity != entt::null)
    {
        registry.emplace_or_replace<GroundLayerComponent>(entity, component);
    }
    return component.layer;
}

std::string SceneService::GroundLayerLookProblem(const std::string& name, const GroundLayerLook& look) const
{
    auto kept = groundLayers.find(name);
    GroundLayerSpec spec = (kept != groundLayers.end() && kept->second.layer != nullptr) ? kept->second.layer->Spec()
                                                                                         : SceneLaidGroundLayer();
    static_cast<GroundLayerLook&>(spec) = look;
    return GroundLayer::Problem(spec);
}

void SceneService::PutGroundLayerLook(const std::string& name, const std::optional<GroundLayerLook>& look)
{
    auto kept = groundLayers.find(name);
    if (!look.has_value())
    {
        // The component gone: a layer laid for it goes too, and a game's
        // keeps the look it has, its own again.
        if (kept != groundLayers.end())
        {
            if (kept->second.isLaidByScene)
            {
                groundLayers.erase(kept);
            }
            else
            {
                kept->second.isFromScene = false;
            }
        }
        return;
    }

    if (kept != groundLayers.end() && kept->second.layer != nullptr)
    {
        std::string problem;
        if (!kept->second.layer->SetLook(look.value(), problem))
        {
            LogService::Log("[Scene] The GroundLayer of \"" + name + "\" keeps its look: " + problem);
        }
        kept->second.isFromScene = true;
        return;
    }

    // No game laid one: the engine lays it whole on all of the object's
    // ground.
    GroundLayerSpec spec = SceneLaidGroundLayer();
    static_cast<GroundLayerLook&>(spec) = look.value();
    std::string problem = GroundLayer::Problem(spec);
    if (!problem.empty())
    {
        LogService::Log("[Scene] No ground layer for the GroundLayer of \"" + name + "\": " + problem);
        return;
    }
    GroundLayerComponent component;
    component.layer = std::make_shared<GroundLayer>(spec);
    component.isFromScene = true;
    component.isLaidByScene = true;
    groundLayers[name] = component;
}

void SceneService::ClearGroundLayer(const std::string& name)
{
    groundLayers.erase(name);

    entt::entity entity = FindEntity(name);
    if (entity != entt::null)
    {
        registry.remove<GroundLayerComponent>(entity);
    }
}

std::shared_ptr<Heightfield> SceneService::SetHeightfield(const std::string& name, const HeightfieldSpec& spec)
{
    std::string problem = Heightfield::Problem(spec);
    if (!problem.empty())
    {
        LogService::Log("[Scene] No heightfield for \"" + name + "\": " + problem);
        return nullptr;
    }

    HeightfieldComponent component;
    component.heightfield = std::make_shared<Heightfield>(spec);
    heightfields[name] = component;

    entt::entity entity = FindEntity(name);
    if (entity != entt::null)
    {
        registry.emplace_or_replace<HeightfieldComponent>(entity, component);
    }
    return component.heightfield;
}

void SceneService::ClearHeightfield(const std::string& name)
{
    heightfields.erase(name);

    entt::entity entity = FindEntity(name);
    if (entity != entt::null)
    {
        registry.remove<HeightfieldComponent>(entity);
    }
}

void SceneService::RenameAuthoredEntity(const std::string& name, const std::string& newName)
{
    entt::entity entity = FindEntity(name);
    if (entity != entt::null)
    {
        UnindexName(name, entity);
        registry.get<NameComponent>(entity).name = newName;
        IndexName(newName, entity);
    }

    for (EntitySpec& entitySpec : authoredScene.entities)
    {
        if (entitySpec.name == name)
        {
            entitySpec.name = newName;
        }
        // Its children name it as their parent, and keep naming it.
        if (entitySpec.transform.parent == name)
        {
            entitySpec.transform.parent = newName;
        }
    }
    auto placed = registry.view<ParentComponent>();
    for (entt::entity child : placed)
    {
        ParentComponent& parent = placed.get<ParentComponent>(child);
        if (parent.parentName == name)
        {
            parent.parentName = newName;
        }
    }
    NoteObjectsChanged();
    // A child that waited for the new name has its parent now.
    ResolveParents();
    PlaceChildren();

    // The mesh is the object's, so it goes with the name; the entity carries
    // its component across already.
    auto generated = generatedMeshes.find(name);
    if (generated != generatedMeshes.end())
    {
        GeneratedMeshComponent component = generated->second;
        generatedMeshes.erase(generated);
        generatedMeshes[newName] = component;
    }
    auto groundLayer = groundLayers.find(name);
    if (groundLayer != groundLayers.end())
    {
        GroundLayerComponent component = groundLayer->second;
        groundLayers.erase(groundLayer);
        groundLayers[newName] = component;
    }
    auto heightfield = heightfields.find(name);
    if (heightfield != heightfields.end())
    {
        HeightfieldComponent component = heightfield->second;
        heightfields.erase(heightfield);
        heightfields[newName] = component;
    }
}

entt::entity SceneService::GameCamera()
{
    auto cameras = registry.view<NameComponent, TransformComponent, CameraComponent>();
    for (const EntitySpec& entitySpec : authoredScene.entities)
    {
        if (!entitySpec.camera.has_value())
        {
            continue;
        }

        for (entt::entity entity : cameras)
        {
            if (cameras.get<NameComponent>(entity).name == entitySpec.name)
            {
                return entity;
            }
        }
    }
    return entt::null;
}

bool SceneService::ReadEntityComponents(const std::string& name, EntitySpec& outEntity) const
{
    auto namedEntities = registry.view<NameComponent>();
    for (entt::entity entity : namedEntities)
    {
        if (namedEntities.get<NameComponent>(entity).name != name)
        {
            continue;
        }

        const MeshRendererComponent* meshRenderer = registry.try_get<MeshRendererComponent>(entity);
        const ColliderComponent* collider = registry.try_get<ColliderComponent>(entity);
        const RigidbodyComponent* rigidbody = registry.try_get<RigidbodyComponent>(entity);
        const CameraComponent* camera = registry.try_get<CameraComponent>(entity);
        const JointComponent* joint = registry.try_get<JointComponent>(entity);
        const CharacterControllerComponent* character = registry.try_get<CharacterControllerComponent>(entity);
        const VehicleComponent* vehicle = registry.try_get<VehicleComponent>(entity);
        const WheelComponent* wheel = registry.try_get<WheelComponent>(entity);
        const LightComponent* light = registry.try_get<LightComponent>(entity);
        const DecalComponent* decal = registry.try_get<DecalComponent>(entity);
        const SpriteRendererComponent* spriteRenderer = registry.try_get<SpriteRendererComponent>(entity);
        const TextRendererComponent* textRenderer = registry.try_get<TextRendererComponent>(entity);
        const ParticleSystemComponent* particleSystem = registry.try_get<ParticleSystemComponent>(entity);
        const AnimatorComponent* animator = registry.try_get<AnimatorComponent>(entity);
        outEntity.name = name;
        outEntity.meshRenderer.reset();
        outEntity.collider.reset();
        outEntity.rigidbody.reset();
        outEntity.camera.reset();
        outEntity.joint.reset();
        outEntity.characterController.reset();
        outEntity.vehicle.reset();
        outEntity.wheel.reset();
        outEntity.light.reset();
        outEntity.decal.reset();
        outEntity.spriteRenderer.reset();
        outEntity.textRenderer.reset();
        outEntity.particleSystem.reset();
        outEntity.animator.reset();
        if (meshRenderer != nullptr)
        {
            outEntity.meshRenderer = MeshRendererSpecOf(*meshRenderer);
        }
        if (collider != nullptr)
        {
            outEntity.collider = ColliderSpecOf(*collider);
        }
        if (rigidbody != nullptr)
        {
            outEntity.rigidbody = RigidbodySpecOf(*rigidbody);
        }
        if (camera != nullptr)
        {
            outEntity.camera = CameraSpecOf(*camera);
        }
        if (joint != nullptr)
        {
            outEntity.joint = joint->spec;
        }
        if (character != nullptr)
        {
            outEntity.characterController = character->spec;
        }
        if (vehicle != nullptr)
        {
            outEntity.vehicle = vehicle->spec;
        }
        if (wheel != nullptr)
        {
            outEntity.wheel = wheel->spec;
        }
        if (light != nullptr)
        {
            outEntity.light = LightSpecOf(*light);
        }
        if (decal != nullptr)
        {
            outEntity.decal = DecalSpecOf(*decal);
        }
        if (spriteRenderer != nullptr)
        {
            outEntity.spriteRenderer = SpriteRendererSpecOf(*spriteRenderer);
        }
        if (textRenderer != nullptr)
        {
            outEntity.textRenderer = TextRendererSpecOf(*textRenderer);
        }
        if (particleSystem != nullptr)
        {
            outEntity.particleSystem = ParticleSystemSpecOf(*particleSystem);
        }
        if (animator != nullptr)
        {
            outEntity.animator = AnimatorSpecOf(*animator);
        }
        // The look its layer is drawn in, when the object has the component;
        // the authored scene's when no layer could be laid in it (a look
        // GroundLayer::Problem refuses), so the component is not lost.
        const GroundLayerComponent* groundLayer = registry.try_get<GroundLayerComponent>(entity);
        outEntity.groundLayer.reset();
        if (groundLayer != nullptr && groundLayer->isFromScene && groundLayer->layer != nullptr)
        {
            outEntity.groundLayer = static_cast<const GroundLayerLook&>(groundLayer->layer->Spec());
        }

        // As the authored scene names it: the registry holds only what was
        // made of it.
        outEntity.behaviourName.clear();
        outEntity.behaviourFields.clear();
        for (const EntitySpec& entitySpec : authoredScene.entities)
        {
            if (entitySpec.name == name)
            {
                outEntity.behaviourName = entitySpec.behaviourName;
                outEntity.behaviourFields = entitySpec.behaviourFields;
                if (!outEntity.groundLayer.has_value())
                {
                    outEntity.groundLayer = entitySpec.groundLayer;
                }
                break;
            }
        }
        return true;
    }
    return false;
}

void SceneService::WriteAuthoredComponents(const std::string& name, const EntitySpec& entitySpec)
{
    auto namedEntities = registry.view<NameComponent>();
    for (entt::entity entity : namedEntities)
    {
        if (namedEntities.get<NameComponent>(entity).name != name)
        {
            continue;
        }

        if (entitySpec.meshRenderer.has_value())
        {
            registry.emplace_or_replace<MeshRendererComponent>(entity, MeshRendererOf(entitySpec.meshRenderer.value()));
        }
        else
        {
            registry.remove<MeshRendererComponent>(entity);
        }
        PutMadeMesh(entity);

        if (entitySpec.collider.has_value())
        {
            registry.emplace_or_replace<ColliderComponent>(entity, ColliderOf(entitySpec.collider.value()));
        }
        else
        {
            registry.remove<ColliderComponent>(entity);
        }

        if (entitySpec.rigidbody.has_value())
        {
            registry.emplace_or_replace<RigidbodyComponent>(entity, RigidbodyOf(entitySpec.rigidbody.value()));
        }
        else
        {
            registry.remove<RigidbodyComponent>(entity);
        }

        if (entitySpec.joint.has_value())
        {
            registry.emplace_or_replace<JointComponent>(entity, JointComponent{entitySpec.joint.value()});
        }
        else
        {
            registry.remove<JointComponent>(entity);
        }

        if (entitySpec.characterController.has_value())
        {
            CharacterControllerComponent walker;
            const CharacterControllerComponent* before = registry.try_get<CharacterControllerComponent>(entity);
            if (before != nullptr)
            {
                walker = *before;
            }
            walker.spec = entitySpec.characterController.value();
            registry.emplace_or_replace<CharacterControllerComponent>(entity, walker);
        }
        else
        {
            registry.remove<CharacterControllerComponent>(entity);
        }

        if (entitySpec.vehicle.has_value())
        {
            VehicleComponent made;
            made.spec = entitySpec.vehicle.value();
            registry.emplace_or_replace<VehicleComponent>(entity, made);
        }
        else
        {
            registry.remove<VehicleComponent>(entity);
        }
        if (entitySpec.wheel.has_value())
        {
            WheelComponent made;
            made.spec = entitySpec.wheel.value();
            registry.emplace_or_replace<WheelComponent>(entity, made);
        }
        else
        {
            registry.remove<WheelComponent>(entity);
        }

        // A camera given or taken is a change to the list of what the Scene
        // view outlines as a camera (GameHost::DrawEditorOverlay keeps that
        // list by ObjectsVersion).
        bool hadCamera = registry.all_of<CameraComponent>(entity);
        if (entitySpec.camera.has_value())
        {
            registry.emplace_or_replace<CameraComponent>(entity, CameraOf(entitySpec.camera.value()));
        }
        else
        {
            registry.remove<CameraComponent>(entity);
        }
        if (hadCamera != entitySpec.camera.has_value())
        {
            NoteObjectsChanged();
        }

        if (entitySpec.light.has_value())
        {
            registry.emplace_or_replace<LightComponent>(entity, LightOf(entitySpec.light.value()));
        }
        else
        {
            registry.remove<LightComponent>(entity);
        }

        if (entitySpec.decal.has_value())
        {
            registry.emplace_or_replace<DecalComponent>(entity, DecalOf(entitySpec.decal.value()));
        }
        else
        {
            registry.remove<DecalComponent>(entity);
        }

        if (entitySpec.spriteRenderer.has_value())
        {
            registry.emplace_or_replace<SpriteRendererComponent>(entity,
                                                                 SpriteRendererOf(entitySpec.spriteRenderer.value()));
        }
        else
        {
            registry.remove<SpriteRendererComponent>(entity);
        }

        if (entitySpec.textRenderer.has_value())
        {
            registry.emplace_or_replace<TextRendererComponent>(entity, TextRendererOf(entitySpec.textRenderer.value()));
        }
        else
        {
            registry.remove<TextRendererComponent>(entity);
        }

        // Its settings written, its particles kept: an edit of how they are
        // drawn is not the game's to write them again.
        if (entitySpec.particleSystem.has_value())
        {
            ParticleSystemComponent written = ParticleSystemOf(entitySpec.particleSystem.value());
            const ParticleSystemComponent* existing = registry.try_get<ParticleSystemComponent>(entity);
            written.particles = (existing != nullptr && existing->particles != nullptr)
                                    ? existing->particles
                                    : std::make_shared<ParticleSet>();
            registry.emplace_or_replace<ParticleSystemComponent>(entity, std::move(written));
        }
        else
        {
            registry.remove<ParticleSystemComponent>(entity);
        }

        // Its settings written, its playing kept: a clip of another name is
        // cut to (PoseAnimators), the same one plays on.
        if (entitySpec.animator.has_value())
        {
            AnimatorComponent written = AnimatorOf(entitySpec.animator.value());
            const AnimatorComponent* existing = registry.try_get<AnimatorComponent>(entity);
            written.state = (existing != nullptr && existing->state != nullptr) ? existing->state
                                                                                 : std::make_shared<AnimatorState>();
            registry.emplace_or_replace<AnimatorComponent>(entity, std::move(written));
        }
        else
        {
            registry.remove<AnimatorComponent>(entity);
        }

        // Its look onto the layer it has, the texels kept, or a layer laid
        // or taken away with the component (ground-layer-component.md D5).
        PutGroundLayerLook(name, entitySpec.groundLayer);
        auto groundLayer = groundLayers.find(name);
        if (groundLayer != groundLayers.end())
        {
            registry.emplace_or_replace<GroundLayerComponent>(entity, groundLayer->second);
        }
        else
        {
            registry.remove<GroundLayerComponent>(entity);
        }

        // The instance goes through the module that made it before the
        // component that points at it does, whether the behaviour is going or
        // being swapped for another.
        BehaviourComponent* behaviour = registry.try_get<BehaviourComponent>(entity);
        bool keepsBehaviour = !entitySpec.behaviourName.empty();
        if (behaviour != nullptr && (!keepsBehaviour || behaviour->name != entitySpec.behaviourName))
        {
            if (behaviour->instance != nullptr)
            {
                behaviourModule.Destroy(behaviour->name, behaviour->instance);
                behaviour->instance = nullptr;
            }
            registry.remove<BehaviourComponent>(entity);
            behaviour = nullptr;
        }
        if (keepsBehaviour && behaviour == nullptr)
        {
            BehaviourComponent added;
            added.name = entitySpec.behaviourName;
            registry.emplace<BehaviourComponent>(entity, added);
            CreateBehaviourInstances();
        }
        break;
    }

    for (EntitySpec& authored : authoredScene.entities)
    {
        if (authored.name != name)
        {
            continue;
        }

        authored.meshRenderer = entitySpec.meshRenderer;
        authored.collider = entitySpec.collider;
        authored.rigidbody = entitySpec.rigidbody;
        authored.camera = entitySpec.camera;
        authored.joint = entitySpec.joint;
        authored.groundLayer = entitySpec.groundLayer;
        authored.characterController = entitySpec.characterController;
        authored.vehicle = entitySpec.vehicle;
        authored.wheel = entitySpec.wheel;
        authored.light = entitySpec.light;
        authored.decal = entitySpec.decal;
        authored.spriteRenderer = entitySpec.spriteRenderer;
        authored.textRenderer = entitySpec.textRenderer;
        authored.particleSystem = entitySpec.particleSystem;
        authored.animator = entitySpec.animator;
        authored.behaviourName = entitySpec.behaviourName;
        authored.behaviourFields = entitySpec.behaviourFields;
        break;
    }
}

void SceneService::OnPlayStart()
{
    sceneAtPlayStart = authoredScene;
    physicsAccumulator = 0.0f;
}

void SceneService::OnPlayStop()
{
    // Moved out first: ApplyScene assigns what it is given to authoredScene,
    // and the copy has no further use once it is back.
    SceneSpec restored = std::move(sceneAtPlayStart);
    sceneAtPlayStart = SceneSpec();
    ApplyScene(restored);
    physicsAccumulator = 0.0f;
}

namespace
{
    double MicrosecondsBetween(std::chrono::steady_clock::time_point from, std::chrono::steady_clock::time_point to)
    {
        return std::chrono::duration<double, std::micro>(to - from).count();
    }

    // What a substep stepped, counted outside its timers.
    void CountBodies(entt::registry& registry, PhysicsTiming::Substep& outMeasured)
    {
        outMeasured.colliders = static_cast<int>(registry.view<ColliderComponent>().size());
        auto rigidbodies = registry.view<RigidbodyComponent>();
        for (entt::entity entity : rigidbodies)
        {
            ++outMeasured.rigidbodies;
            if (rigidbodies.get<RigidbodyComponent>(entity).isKinematic)
            {
                continue;
            }
            ++outMeasured.moving;
        }
    }
}

void SceneService::StepPhysics(float deltaTime)
{
    // Fixed-timestep accumulator. The frame's time is clamped/jumpy and whole
    // frames can be skipped, so integrating raw dt would be framerate-dependent.
    // The time is the one the game was handed, not the clock's, so a held run
    // stands still and a stepped one moves by exactly one substep.
    physicsAccumulator += deltaTime;

    // What the last frame drew between two steps goes back to where the
    // bodies are, before a behaviour reads it or SyncIn takes it for a write.
    RestoreSimulatedBodies();

    int steps = 0;
    while (physicsAccumulator >= World::FixedTimestep && steps < World::MaxSubstepsPerFrame)
    {
        // Hand the behaviours the keyboard's edges. Passing (steps == 0) makes
        // Pressed/Released fire on the FIRST substep only: edges from frames
        // that ran no substep survive to here, and a frame that runs two
        // substeps does not double-fire a single tap.
        Input::BeginBehaviourStep(steps == 0);

        // Behaviours first (one may set a velocity that physics then integrates
        // this same substep), then physics. Their deltaTime is the fixed substep,
        // matching the physics step, so behaviour is framerate-independent.
        // Each part timed, and what was stepped counted, for get_state's
        // game.physics (PhysicsTiming.h).
        PhysicsTiming::Substep measured;
        std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        RunBehaviours(World::FixedTimestep);
        std::chrono::steady_clock::time_point behavioursRan = std::chrono::steady_clock::now();
        SyncBodiesIn(World::FixedTimestep);
        // Every child is placed again only when a character moved: a scene
        // with none pays nothing for them (Sands' sync went from 9 to 700
        // microseconds a substep while this was done regardless).
        if (SceneBodies::StepCharacters(registry, *physicsWorld, World::FixedTimestep, physicsStepNumber + 1))
        {
            PlaceChildren();
        }
        SceneBodies::DriveVehicles(registry, *physicsWorld);
        ApplyBodyPushes();
        std::chrono::steady_clock::time_point syncedIn = std::chrono::steady_clock::now();
        physicsWorld->Step(World::FixedTimestep);
        std::chrono::steady_clock::time_point solved = std::chrono::steady_clock::now();
        ++physicsStepNumber;
        // A character that stood on a moving body is where it was carried.
        if (SceneBodies::ReadCharacters(registry, *physicsWorld, World::FixedTimestep))
        {
            PlaceChildren();
        }
        // What the step moved: the bodies it wrote, and each chassis whose
        // wheels were placed under it.
        movedBodies.clear();
        SceneBodies::SyncOut(registry, *physicsWorld, physicsStepNumber, &movedBodies);
        SceneBodies::ReadVehicles(registry, *physicsWorld, &movedBodies);
        SceneBodies::ReadRagdolls(registry, *physicsWorld, physicsStepNumber);
        std::chrono::steady_clock::time_point stepped = std::chrono::steady_clock::now();
        FollowMovedBodies(movedBodies);
        std::chrono::steady_clock::time_point followed = std::chrono::steady_clock::now();
        measured.touching = static_cast<int>(physicsWorld->Touching().size());
        // Kept for a game that asks (TouchesBegun), before any callback
        // changes the world.
        for (const PhysicsWorld::Contact& contact : physicsWorld->Began())
        {
            BegunTouch touch;
            // A ground handed over in tiles is named by the tile met.
            touch.firstBody = (contact.firstTile != 0) ? contact.firstTile : contact.first;
            touch.secondBody = (contact.secondTile != 0) ? contact.secondTile : contact.second;
            touch.firstOwner = contact.firstOwner;
            touch.secondOwner = contact.secondOwner;
            touch.point = contact.point;
            touch.normal = contact.normal;
            touch.speed = contact.speed;
            touch.isTrigger = contact.isTrigger;
            begunTouches.push_back(touch);
        }
        DispatchCollisions();
        std::chrono::steady_clock::time_point dispatched = std::chrono::steady_clock::now();

        measured.behaviourMicroseconds = MicrosecondsBetween(started, behavioursRan);
        measured.stepMicroseconds = MicrosecondsBetween(syncedIn, solved);
        measured.syncMicroseconds = MicrosecondsBetween(behavioursRan, syncedIn) + MicrosecondsBetween(solved, stepped);
        measured.followMicroseconds = MicrosecondsBetween(stepped, followed);
        measured.dispatchMicroseconds = MicrosecondsBetween(followed, dispatched);
        CountBodies(registry, measured);
        measured.asleep = std::max(0, measured.moving - physicsWorld->AwakeBodyCount());
        PhysicsTiming::NoteSubstep(measured);

        physicsAccumulator -= World::FixedTimestep;
        ++steps;
    }
    PhysicsTiming::NoteFrame(steps, false, static_cast<int>(groundTiles.size()));

    // Spiral-of-death guard: if we hit the substep cap with time to spare, drop
    // the backlog rather than let it grow unbounded.
    if (steps == World::MaxSubstepsPerFrame && physicsAccumulator > World::FixedTimestep)
    {
        physicsAccumulator = 0.0f;
    }

    // The frame is drawn between the last two steps, by how far into the next
    // one the clock is. A frame handed exactly one step of time is a run
    // stepped by hand or captured at the step rate (GameHost::StepNow,
    // capture_frames), whatever the clock left over before it was held: that
    // one is drawn where the bodies are, so what is read after it is the
    // step's own numbers.
    float alpha = physicsAccumulator / World::FixedTimestep;
    bool isSteppedByHand = deltaTime == World::FixedTimestep;
    if (!isSteppedByHand && alpha > 0.0f && alpha < 1.0f && physicsStepNumber > 0)
    {
        SceneBodies::ShowRagdollsBetween(registry, alpha, physicsStepNumber);
        std::vector<entt::entity> shown;
        SceneBodies::ShowBetween(registry, alpha, physicsStepNumber, shown);
        for (entt::entity entity : shown)
        {
            PlaceChildrenOf(entity);
        }
    }
}

void SceneService::FollowMovedBodies(const std::vector<entt::entity>& moved)
{
    // A step that moved no body leaves every Transform where it was: nothing
    // to work back and nothing to place (sands-engine.md E98; every child of
    // the scene was placed here every substep before, 651 of a substep's 695
    // microseconds in Sands with nothing moving).
    if (moved.empty())
    {
        return;
    }

    // The solver moves a body where it is in the world. A child body's own
    // Transform is worked back from where it was left, in its parent's space
    // (D6: a Rigidbody may be a child's, simulated in the world as in Unity);
    // a kinematic one the solver never moves keeps its own as its behaviour
    // wrote it. Every one of them first, a body that rested under a parent
    // that moved among them, and then what hangs below each moved body is
    // placed under it: whoever else writes a Transform places what hangs
    // below it as it writes.
    auto childBodies = registry.view<ParentComponent, RigidbodyComponent, TransformComponent>();
    for (entt::entity child : childBodies)
    {
        ParentComponent& parent = childBodies.get<ParentComponent>(child);
        if (childBodies.get<RigidbodyComponent>(child).isKinematic || parent.parent == entt::null ||
            !registry.valid(parent.parent) || !registry.all_of<TransformComponent>(parent.parent))
        {
            continue;
        }
        parent.local = TransformHierarchy::Relative(registry.get<TransformComponent>(parent.parent),
                                                    childBodies.get<TransformComponent>(child));
    }
    for (entt::entity entity : moved)
    {
        if (registry.valid(entity) && registry.all_of<TransformComponent>(entity))
        {
            PlaceChildrenOf(entity);
        }
    }
}

entt::entity SceneService::CreateEntity(const EntitySpec& entitySpec)
{
    entt::entity entity = registry.create();

    registry.emplace<NameComponent>(entity, NameComponent{entitySpec.name});
    IndexName(entitySpec.name, entity);

    // A child stands where its own numbers put it until its parent is found
    // and it is placed (ResolveParents, PlaceChildren), which every caller
    // does once it has made what it makes.
    TransformComponent transform = TransformOf(entitySpec.transform);
    registry.emplace<TransformComponent>(entity, transform);
    if (!entitySpec.transform.parent.empty())
    {
        ParentComponent parent;
        parent.parentName = entitySpec.transform.parent;
        parent.local = transform;
        registry.emplace<ParentComponent>(entity, parent);
        waitingChildren.push_back(entity);
    }
    NoteObjectsChanged();

    PutGroundLayerLook(entitySpec.name, entitySpec.groundLayer);
    auto groundLayer = groundLayers.find(entitySpec.name);
    if (groundLayer != groundLayers.end())
    {
        registry.emplace<GroundLayerComponent>(entity, groundLayer->second);
    }
    auto heightfield = heightfields.find(entitySpec.name);
    if (heightfield != heightfields.end())
    {
        registry.emplace<HeightfieldComponent>(entity, heightfield->second);
    }

    // Only the components the spec gives the object: an absent one is
    // absent, so what is not drawn, touched or moved is left out of the
    // renderer's, the solver's and the ray's views altogether.
    if (entitySpec.meshRenderer.has_value())
    {
        registry.emplace<MeshRendererComponent>(entity, MeshRendererOf(entitySpec.meshRenderer.value()));
    }
    // The mesh its game made for it, its own or the one it shares, as the
    // game last handed it over.
    PutMadeMesh(entity);

    if (entitySpec.collider.has_value())
    {
        registry.emplace<ColliderComponent>(entity, ColliderOf(entitySpec.collider.value()));
    }

    if (entitySpec.rigidbody.has_value())
    {
        registry.emplace<RigidbodyComponent>(entity, RigidbodyOf(entitySpec.rigidbody.value()));
    }

    if (entitySpec.joint.has_value())
    {
        registry.emplace<JointComponent>(entity, JointComponent{entitySpec.joint.value()});
    }

    if (entitySpec.characterController.has_value())
    {
        CharacterControllerComponent walker;
        walker.spec = entitySpec.characterController.value();
        registry.emplace<CharacterControllerComponent>(entity, walker);
    }

    if (entitySpec.vehicle.has_value())
    {
        VehicleComponent made;
        made.spec = entitySpec.vehicle.value();
        registry.emplace<VehicleComponent>(entity, made);
    }
    if (entitySpec.wheel.has_value())
    {
        WheelComponent made;
        made.spec = entitySpec.wheel.value();
        registry.emplace<WheelComponent>(entity, made);
    }

    if (entitySpec.camera.has_value())
    {
        registry.emplace<CameraComponent>(entity, CameraOf(entitySpec.camera.value()));
    }

    if (entitySpec.light.has_value())
    {
        registry.emplace<LightComponent>(entity, LightOf(entitySpec.light.value()));
    }

    if (entitySpec.decal.has_value())
    {
        registry.emplace<DecalComponent>(entity, DecalOf(entitySpec.decal.value()));
    }

    if (entitySpec.spriteRenderer.has_value())
    {
        registry.emplace<SpriteRendererComponent>(entity, SpriteRendererOf(entitySpec.spriteRenderer.value()));
    }

    if (entitySpec.textRenderer.has_value())
    {
        registry.emplace<TextRendererComponent>(entity, TextRendererOf(entitySpec.textRenderer.value()));
    }

    // With no particles: they are the game's to write.
    if (entitySpec.particleSystem.has_value())
    {
        ParticleSystemComponent particleSystem = ParticleSystemOf(entitySpec.particleSystem.value());
        particleSystem.particles = std::make_shared<ParticleSet>();
        registry.emplace<ParticleSystemComponent>(entity, std::move(particleSystem));
    }

    // At its clip's first frame: posed when it is first drawn or read
    // (PoseAnimators), and moved on only by a run (D8).
    if (entitySpec.animator.has_value())
    {
        AnimatorComponent animator = AnimatorOf(entitySpec.animator.value());
        animator.state = std::make_shared<AnimatorState>();
        registry.emplace<AnimatorComponent>(entity, std::move(animator));
    }

    // The name only: the instance comes from the game's module, made by
    // CreateBehaviourInstances. A source nobody has made a file of yet runs
    // nothing.
    if (!entitySpec.behaviourName.empty())
    {
        BehaviourComponent behaviour;
        behaviour.name = entitySpec.behaviourName;
        registry.emplace<BehaviourComponent>(entity, behaviour);
    }
    return entity;
}

entt::entity SceneService::FindEntity(const std::string& name) const
{
    auto found = entitiesByName.find(name);
    if (found == entitiesByName.end())
    {
        return entt::null;
    }
    entt::entity entity = found->second.entity;
    const NameComponent* named = registry.valid(entity) ? registry.try_get<NameComponent>(entity) : nullptr;
    if (named != nullptr && named->name == name)
    {
        return entity;
    }

    // Nothing the index does not hear of renames or destroys an entity; were
    // something to, the search it replaced still answers.
    auto namedEntities = registry.view<NameComponent>();
    for (entt::entity other : namedEntities)
    {
        if (namedEntities.get<NameComponent>(other).name == name)
        {
            return other;
        }
    }
    return entt::null;
}

void SceneService::IndexName(const std::string& name, entt::entity entity)
{
    NamedEntity& named = entitiesByName[name];
    named.entity = entity;
    named.count++;
}

void SceneService::UnindexName(const std::string& name, entt::entity entity)
{
    auto found = entitiesByName.find(name);
    if (found == entitiesByName.end())
    {
        return;
    }
    found->second.count--;
    if (found->second.count <= 0)
    {
        entitiesByName.erase(found);
        return;
    }
    if (found->second.entity != entity)
    {
        return;
    }

    // Another entity has the name too: it answers for it now. Only a scene
    // written by hand gives two objects one name, so this search is rare.
    found->second.entity = entt::null;
    auto namedEntities = registry.view<NameComponent>();
    for (entt::entity other : namedEntities)
    {
        if (other != entity && namedEntities.get<NameComponent>(other).name == name)
        {
            found->second.entity = other;
            break;
        }
    }
}

void SceneService::DestroyEntity(entt::entity entity)
{
    // Its children first, and theirs before them. ResolveParents keeps loops
    // out, so the walk down ends.
    for (entt::entity child : ChildrenOf(entity))
    {
        if (registry.valid(child))
        {
            DestroyEntity(child);
        }
    }
    UnlinkChild(entity);
    childrenByParent.erase(entity);
    NoteObjectsChanged();

    BehaviourComponent* behaviour = registry.try_get<BehaviourComponent>(entity);
    if (behaviour != nullptr && behaviour->instance != nullptr)
    {
        behaviourModule.Destroy(behaviour->name, behaviour->instance);
        behaviour->instance = nullptr;
    }
    const NameComponent* named = registry.try_get<NameComponent>(entity);
    if (named != nullptr)
    {
        UnindexName(named->name, entity);
    }
    registry.destroy(entity);
}

bool SceneService::AddAuthoredEntity(const EntitySpec& entitySpec)
{
    if (entitySpec.name.empty() || FindEntity(entitySpec.name) != entt::null)
    {
        return false;
    }

    authoredScene.entities.push_back(entitySpec);
    CreateEntity(entitySpec);
    ResolveParents();
    PlaceChildren();
    CreateBehaviourInstances();
    return true;
}

bool SceneService::InsertAuthoredEntity(const EntitySpec& entitySpec, size_t index)
{
    if (entitySpec.name.empty() || FindEntity(entitySpec.name) != entt::null)
    {
        return false;
    }

    size_t place = std::min(index, authoredScene.entities.size());
    authoredScene.entities.insert(authoredScene.entities.begin() + place, entitySpec);
    CreateEntity(entitySpec);
    ResolveParents();
    PlaceChildren();
    CreateBehaviourInstances();
    return true;
}

bool SceneService::ReplaceAuthoredEntity(const EntitySpec& entitySpec)
{
    entt::entity entity = FindEntity(entitySpec.name);
    if (entity == entt::null)
    {
        return false;
    }

    // The spec's parent, as it says, its numbers already in that parent's
    // space: nothing is kept in the world here, unlike SetAuthoredParent.
    TransformComponent transform = TransformOf(entitySpec.transform);
    const ParentComponent* current = registry.try_get<ParentComponent>(entity);
    std::string currentParent = (current != nullptr) ? current->parentName : std::string();
    if (currentParent != entitySpec.transform.parent)
    {
        UnlinkChild(entity);
        if (entitySpec.transform.parent.empty())
        {
            registry.remove<ParentComponent>(entity);
        }
        else
        {
            ParentComponent parent;
            parent.parentName = entitySpec.transform.parent;
            parent.local = transform;
            registry.emplace_or_replace<ParentComponent>(entity, parent);
            waitingChildren.push_back(entity);
        }
        NoteObjectsChanged();
        for (EntitySpec& authored : authoredScene.entities)
        {
            if (authored.name == entitySpec.name)
            {
                authored.transform.parent = entitySpec.transform.parent;
                break;
            }
        }
        ResolveParents();
    }
    WriteAuthoredTransform(entitySpec.name, transform);
    WriteAuthoredComponents(entitySpec.name, entitySpec);
    return true;
}

namespace
{
    // The object by this name and every object below it, as the authored
    // scene names their parents, in the scene's order.
    std::vector<std::string> AuthoredSubtree(const SceneSpec& scene, const std::string& name)
    {
        std::set<std::string> inside;
        inside.insert(name);
        // Each pass takes in the children of what is in; a pass that takes in
        // nothing ends it, which a loop cannot outlast either.
        bool grew = true;
        while (grew)
        {
            grew = false;
            for (const EntitySpec& entitySpec : scene.entities)
            {
                if (inside.count(entitySpec.name) == 0 && !entitySpec.transform.parent.empty() &&
                    inside.count(entitySpec.transform.parent) != 0)
                {
                    inside.insert(entitySpec.name);
                    grew = true;
                }
            }
        }
        std::vector<std::string> names;
        for (const EntitySpec& entitySpec : scene.entities)
        {
            if (inside.count(entitySpec.name) != 0)
            {
                names.push_back(entitySpec.name);
            }
        }
        return names;
    }
}

std::vector<std::string> SceneService::AuthoredSubtreeOf(const std::string& name) const
{
    return AuthoredSubtree(authoredScene, name);
}

bool SceneService::RemoveAuthoredEntity(const std::string& name)
{
    entt::entity entity = FindEntity(name);
    std::vector<std::string> removed = AuthoredSubtree(authoredScene, name);
    bool wasAuthored = std::find(removed.begin(), removed.end(), name) != removed.end();
    if (entity == entt::null && !wasAuthored)
    {
        return false;
    }
    if (!wasAuthored)
    {
        removed.push_back(name);
    }

    authoredScene.entities.erase(std::remove_if(authoredScene.entities.begin(), authoredScene.entities.end(),
                                                [&removed](const EntitySpec& entitySpec)
                                                {
                                                    return std::find(removed.begin(), removed.end(),
                                                                     entitySpec.name) != removed.end();
                                                }),
                                 authoredScene.entities.end());
    if (entity != entt::null)
    {
        DestroyEntity(entity);
    }
    for (const std::string& gone : removed)
    {
        generatedMeshes.erase(gone);
        groundLayers.erase(gone);
        heightfields.erase(gone);
    }
    return true;
}

bool SceneService::SpawnEntity(const EntitySpec& entitySpec)
{
    return !SpawnObject(entitySpec).IsNull();
}

bool SceneService::DespawnEntity(const std::string& name)
{
    return Despawn(FindObject(name));
}

bool SceneService::WriteEntityTransform(const std::string& name, const TransformComponent& transform)
{
    return WriteTransform(FindObject(name), transform);
}

bool SceneService::WriteEntityText(const std::string& name, const std::string& text)
{
    return WriteText(FindObject(name), text);
}

bool SceneService::WriteEntitySpriteColor(const std::string& name, const std::string& colorHex)
{
    return WriteSpriteColor(FindObject(name), colorHex);
}

void SceneService::ApplyScene(const SceneSpec& spec)
{
    // What is applied is what was authored, until the editor says otherwise.
    authoredScene = spec;

    // The instances were made by the game's module and are destroyed through
    // it, before the components that point at them go.
    DestroyBehaviourInstances();

    // Full replace: wipe the registry and rebuild from the spec, and the
    // physics world with it: no body, contact, sleep or id of the old world
    // is remembered, so the same scene applied again steps the same way.
    isWorldGoing = true;
    colorWaves.clear();
    registry.clear();
    physicsWorld.reset();
    physicsWorld = std::make_unique<PhysicsWorld>();
    isWorldGoing = false;
    physicsStepNumber = 0;
    colliderPoints.clear();
    // What was the old world's alone: its ground tiles, the forces waiting
    // for its next step and the touches its last steps began.
    groundTiles.clear();
    bodyPushes.clear();
    begunTouches.clear();
    touchesBegun.clear();
    areTouchesFound = false;
    screenWeather = ScreenWeather();
    SceneBodies::UseSettings(*physicsWorld, spec.physics);
    entitiesByName.clear();
    childrenByParent.clear();
    waitingChildren.clear();
    // Every handle into the world before is dead from here on.
    worldGeneration = ++g_lastWorldGeneration;
    NoteObjectsChanged();

    for (const auto& entitySpec : spec.entities)
    {
        CreateEntity(entitySpec);
    }
    ResolveParents();
    PlaceChildren();

    hasStayBehaviour = false;
    // Bodies exist from the load, not from Play (jolt-physics.md D7).
    SyncBodies();
    physicsWorld->FinishFilling();

    CreateBehaviourInstances();

    LogService::Log("[SceneService] Applied " +
                    std::to_string(spec.entities.size()) + " entities.");
}

void SceneService::DispatchCollisions()
{
    // Copied first, called after: nothing a callback does (a body despawned,
    // a scene applied) can change which touches this substep is told of.
    std::vector<PhysicsWorld::Contact> began = physicsWorld->Began();
    std::vector<PhysicsWorld::Contact> ended = physicsWorld->Ended();
    std::vector<PhysicsWorld::Contact> stood;
    if (hasStayBehaviour)
    {
        // Every touch standing but the ones that began in this step, which
        // are told as Enter. Both lists are sorted by their pair.
        const std::vector<PhysicsWorld::Contact>& touching = physicsWorld->Touching();
        size_t beganIndex = 0;
        for (const PhysicsWorld::Contact& contact : touching)
        {
            while (beganIndex < began.size() &&
                   (began[beganIndex].first < contact.first ||
                    (began[beganIndex].first == contact.first && began[beganIndex].second < contact.second)))
            {
                ++beganIndex;
            }
            if (beganIndex < began.size() && began[beganIndex].first == contact.first &&
                began[beganIndex].second == contact.second)
            {
                continue;
            }
            stood.push_back(contact);
        }
    }

    auto tell = [this](const std::vector<PhysicsWorld::Contact>& contacts, int callback)
    {
        for (const PhysicsWorld::Contact& contact : contacts)
        {
            entt::entity first = SceneBodies::EntityOf(registry, contact.firstOwner, contact.first);
            entt::entity second = SceneBodies::EntityOf(registry, contact.secondOwner, contact.second);
            if (first == entt::null || second == entt::null)
            {
                continue;
            }
            // An overlap with a trigger is told as one, and never as a Stay.
            int told = callback;
            if (contact.isTrigger)
            {
                if (callback == ghost::detail::CollisionStayCallback)
                {
                    continue;
                }
                told = (callback == ghost::detail::CollisionEnterCallback) ? ghost::detail::TriggerEnterCallback
                                                                             : ghost::detail::TriggerExitCallback;
            }
            // The world's normal runs from the pair's first body to its second.
            CallCollision(first, second, told, contact.point, -contact.normal, contact.speed);
            if (registry.valid(first) && registry.valid(second))
            {
                CallCollision(second, first, told, contact.point, contact.normal, contact.speed);
            }
        }
    };
    tell(began, ghost::detail::CollisionEnterCallback);
    tell(stood, ghost::detail::CollisionStayCallback);
    tell(ended, ghost::detail::CollisionExitCallback);
}

void SceneService::CreateBehaviourInstances()
{
    if (!behaviourModule.IsLoaded())
    {
        return;
    }

    int created = 0;
    int missing = 0;
    auto behaviours = registry.view<BehaviourComponent, NameComponent>();
    for (entt::entity entity : behaviours)
    {
        BehaviourComponent& behaviour = behaviours.get<BehaviourComponent>(entity);
        if (behaviour.instance != nullptr || behaviour.isDisabled)
        {
            continue;
        }

        int callbacks = behaviourModule.CallbacksOf(behaviour.name);
        if (callbacks < 0)
        {
            // Named, and not in the module: logged below, run never.
            ++missing;
            continue;
        }

        const std::string& name = behaviours.get<NameComponent>(entity).name;
        try
        {
            behaviour.instance = behaviourModule.Create(behaviour.name);
            behaviour.callbacks = callbacks;
            hasStayBehaviour = hasStayBehaviour || (callbacks & ghost::detail::CollisionStayCallback) != 0;
        }
        catch (const std::exception& exception)
        {
            LogService::Log("[SceneService] The behaviour of " + name + " threw while it was being made: " +
                              exception.what() + ". It is off until the scene is built again.");
            behaviour.isDisabled = true;
        }
        catch (...)
        {
            LogService::Log("[SceneService] The behaviour of " + name +
                              " threw while it was being made. It is off until the scene is built again.");
            behaviour.isDisabled = true;
        }

        if (behaviour.instance != nullptr)
        {
            ++created;
        }
    }

    if (created > 0 || missing > 0)
    {
        LogService::Log("[SceneService] Behaviours: " + std::to_string(created) + " made" +
                        (missing > 0 ? ", " + std::to_string(missing) + " named and not in the game's module"
                                     : std::string()) +
                        ".");
    }
}

void SceneService::DestroyBehaviourInstances()
{
    auto behaviours = registry.view<BehaviourComponent>();
    for (entt::entity entity : behaviours)
    {
        BehaviourComponent& behaviour = behaviours.get<BehaviourComponent>(entity);
        if (behaviour.instance != nullptr)
        {
            behaviourModule.Destroy(behaviour.name, behaviour.instance);
            behaviour.instance = nullptr;
        }
    }
}

void SceneService::RunBehaviours(float step)
{
    auto behaviours = registry.view<BehaviourComponent, TransformComponent>();
    for (entt::entity entity : behaviours)
    {
        BehaviourComponent& behaviour = behaviours.get<BehaviourComponent>(entity);
        if (behaviour.instance == nullptr || behaviour.isDisabled ||
            (behaviour.callbacks & ghost::detail::UpdateCallback) == 0)
        {
            continue;
        }

        InvokeBehaviour(entity, behaviour, "Update", [step](ghost::Behaviour& instance, ghost::Entity& view)
        {
            instance.Update(view, step);
        });
    }
}

void SceneService::CallCollision(entt::entity entity, entt::entity other, int callback, const glm::vec3& point,
                                 const glm::vec3& normal, float speed)
{
    BehaviourComponent* behaviour = registry.try_get<BehaviourComponent>(entity);
    if (behaviour == nullptr || behaviour->instance == nullptr || behaviour->isDisabled ||
        (behaviour->callbacks & callback) == 0 || !registry.all_of<TransformComponent>(entity))
    {
        return;
    }

    const NameComponent* name = registry.try_get<NameComponent>(entity);
    const NameComponent* otherName = registry.try_get<NameComponent>(other);
    ghost::Collision collision;
    collision.otherName = (otherName != nullptr) ? otherName->name : std::string();
    collision.point = ghost::Vector3{point.x, point.y, point.z};
    collision.normal = ghost::Vector3{normal.x, normal.y, normal.z};
    collision.speed = speed;

    const char* callbackName = "OnCollisionEnter";
    if (callback == ghost::detail::CollisionStayCallback)
    {
        callbackName = "OnCollisionStay";
    }
    else if (callback == ghost::detail::CollisionExitCallback)
    {
        callbackName = "OnCollisionExit";
    }
    else if (callback == ghost::detail::TriggerEnterCallback)
    {
        callbackName = "OnTriggerEnter";
    }
    else if (callback == ghost::detail::TriggerExitCallback)
    {
        callbackName = "OnTriggerExit";
    }
    bool isEntering = callback == ghost::detail::CollisionEnterCallback ||
                      callback == ghost::detail::TriggerEnterCallback;
    // A touch that stands is told every step: only its beginning and its end
    // are worth a line.
    if (callback != ghost::detail::CollisionStayCallback)
    {
        LogService::Log(std::string("[SceneService] ") + callbackName + ": " +
                        ((name != nullptr) ? name->name : std::string()) +
                        (isEntering ? " touched " : " parted from ") +
                        collision.otherName);
    }

    InvokeBehaviour(entity, *behaviour, callbackName,
                    [&collision, callback](ghost::Behaviour& instance, ghost::Entity& view)
                    {
                        if (callback == ghost::detail::TriggerEnterCallback)
                        {
                            instance.OnTriggerEnter(view, collision.otherName);
                        }
                        else if (callback == ghost::detail::TriggerExitCallback)
                        {
                            instance.OnTriggerExit(view, collision.otherName);
                        }
                        else if (callback == ghost::detail::CollisionEnterCallback)
                        {
                            instance.OnCollisionEnter(view, collision);
                        }
                        else if (callback == ghost::detail::CollisionStayCallback)
                        {
                            instance.OnCollisionStay(view, collision);
                        }
                        else
                        {
                            instance.OnCollisionExit(view, collision);
                        }
                    });
}

void SceneService::ApplyBehaviourPhysics(entt::entity entity, RigidbodyComponent& rigidbody,
                                         const ghost::Rigidbody& rigidbodyView)
{
    auto isFinite = [](const ghost::Vector3& vector)
    {
        return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
    };

    // A kick is its change of velocity, written where the velocity is kept:
    // the next SyncIn sets it, with whatever else the behaviour wrote there.
    const ghost::Vector3& impulse = rigidbodyView.pendingImpulse;
    if (!rigidbody.isKinematic && isFinite(impulse) && rigidbody.mass > 0.0f)
    {
        rigidbody.velocityX += impulse.x / rigidbody.mass;
        rigidbody.velocityY += impulse.y / rigidbody.mass;
        rigidbody.velocityZ += impulse.z / rigidbody.mass;
    }

    // A force and a torque are the body's for the step about to be taken.
    const ghost::Vector3& force = rigidbodyView.pendingForce;
    const ghost::Vector3& torque = rigidbodyView.pendingTorque;
    bool hasForce = isFinite(force) && (force.x != 0.0f || force.y != 0.0f || force.z != 0.0f);
    bool hasTorque = isFinite(torque) && (torque.x != 0.0f || torque.y != 0.0f || torque.z != 0.0f);
    const PhysicsBodyComponent* held = registry.try_get<PhysicsBodyComponent>(entity);
    if (held != nullptr && !rigidbody.isKinematic)
    {
        if (hasForce)
        {
            physicsWorld->AddForce(held->body, glm::vec3(force.x, force.y, force.z));
        }
        if (hasTorque)
        {
            physicsWorld->AddTorque(held->body, glm::vec3(torque.x, torque.y, torque.z));
        }
    }

    // A move is the Transform, in the world, written: SyncIn sends a
    // kinematic body there over the step and puts any other there at once.
    if (!rigidbodyView.hasPendingPosition && !rigidbodyView.hasPendingRotation)
    {
        return;
    }
    TransformComponent world = registry.get<TransformComponent>(entity);
    if (rigidbodyView.hasPendingPosition && isFinite(rigidbodyView.pendingPosition))
    {
        world.x = rigidbodyView.pendingPosition.x;
        world.y = rigidbodyView.pendingPosition.y;
        world.z = rigidbodyView.pendingPosition.z;
    }
    const ghost::Rotation& turned = rigidbodyView.pendingRotation;
    if (rigidbodyView.hasPendingRotation && std::isfinite(turned.x) && std::isfinite(turned.y) &&
        std::isfinite(turned.z) && std::isfinite(turned.w))
    {
        Rotation written;
        written.x = turned.x;
        written.y = turned.y;
        written.z = turned.z;
        written.w = turned.w;
        world.rotation = RotationMath::Normalized(written);
    }
    registry.get<TransformComponent>(entity) = world;
    ParentComponent* parent = registry.try_get<ParentComponent>(entity);
    if (parent != nullptr && parent->parent != entt::null && registry.valid(parent->parent) &&
        registry.all_of<TransformComponent>(parent->parent))
    {
        parent->local = TransformHierarchy::Relative(registry.get<TransformComponent>(parent->parent), world);
    }
    PlaceChildrenOf(entity);
}

bool SceneService::InvokeBehaviour(entt::entity entity, BehaviourComponent& behaviour, const char* callbackName,
                                   const std::function<void(ghost::Behaviour&, ghost::Entity&)>& call)
{
    // Fetched fresh for the one call: nothing here emplaces, so the references
    // hold until it returns, and none is kept past it.
    const std::string& name = registry.get<NameComponent>(entity).name;
    // Its own Transform, in its parent's space when it has one, is what it
    // reads and writes; where that puts it in the world, read only.
    TransformComponent& transform = OwnTransform(entity);
    const ghost::Transform worldView = BehaviourTransformOf(registry.get<TransformComponent>(entity));
    RigidbodyComponent* rigidbody = registry.try_get<RigidbodyComponent>(entity);
    ColliderComponent* collider = registry.try_get<ColliderComponent>(entity);
    MeshRendererComponent* meshRenderer = registry.try_get<MeshRendererComponent>(entity);
    SpriteRendererComponent* spriteRenderer = registry.try_get<SpriteRendererComponent>(entity);
    TextRendererComponent* textRenderer = registry.try_get<TextRendererComponent>(entity);
    AnimatorComponent* animator = registry.try_get<AnimatorComponent>(entity);

    ghost::Transform transformView = BehaviourTransformOf(transform);

    // A copy of each component the entity has, and a null pointer for each it
    // has not (components.md D4): the behaviour reaches its entity through
    // these for the one call, and never the registry.
    ghost::Rigidbody rigidbodyView;
    if (rigidbody != nullptr)
    {
        rigidbodyView.velocityX = rigidbody->velocityX;
        rigidbodyView.velocityY = rigidbody->velocityY;
        rigidbodyView.velocityZ = rigidbody->velocityZ;
        rigidbodyView.angularVelocityX = rigidbody->angularVelocityX;
        rigidbodyView.angularVelocityY = rigidbody->angularVelocityY;
        rigidbodyView.angularVelocityZ = rigidbody->angularVelocityZ;
        rigidbodyView.useGravity = rigidbody->useGravity;
        rigidbodyView.mass = rigidbody->mass;
        rigidbodyView.isKinematic = rigidbody->isKinematic;
    }

    VehicleComponent* vehicle = registry.try_get<VehicleComponent>(entity);
    ghost::Vehicle vehicleView;
    if (vehicle != nullptr)
    {
        vehicleView.throttle = vehicle->throttle;
        vehicleView.steering = vehicle->steering;
        vehicleView.brake = vehicle->brake;
        vehicleView.handbrake = vehicle->handbrake;
        vehicleView.speed = vehicle->speed;
    }

    CharacterControllerComponent* character = registry.try_get<CharacterControllerComponent>(entity);
    ghost::CharacterController characterView;
    if (character != nullptr)
    {
        characterView.velocityX = character->velocityX;
        characterView.velocityY = character->velocityY;
        characterView.velocityZ = character->velocityZ;
        characterView.isGrounded = character->isGrounded;
        characterView.groundNormal = ghost::Vector3{character->groundNormal.x, character->groundNormal.y,
                                                    character->groundNormal.z};
    }

    ghost::Collider colliderView;
    if (collider != nullptr)
    {
        colliderView.restitution = collider->restitution;
        colliderView.friction = collider->friction;
    }

    ghost::MeshRenderer meshRendererView;
    if (meshRenderer != nullptr)
    {
        meshRendererView.color = meshRenderer->colorHex;
    }

    ghost::SpriteRenderer spriteRendererView;
    if (spriteRenderer != nullptr)
    {
        spriteRendererView.color = spriteRenderer->colorHex;
    }

    ghost::TextRenderer textRendererView;
    if (textRenderer != nullptr)
    {
        textRendererView.text = textRenderer->text;
        textRendererView.color = textRenderer->colorHex;
    }

    // The clip as its state plays it: the rig its mesh has now, the clip the
    // component names.
    ghost::Animator animatorView;
    if (animator != nullptr)
    {
        RefreshAnimator(entity, *animator);
        animatorView.clip = animator->clip;
        animatorView.speed = animator->speed;
        animatorView.loop = animator->loop;
        animatorView.time = animator->state->Seconds();
        animatorView.length = animator->state->ClipSeconds();
        animatorView.isFinished = animator->state->IsFinished();
        for (const HeldJointReach& held : animator->state->Reaches())
        {
            animatorView.reaches.push_back(BehaviourReachOf(held));
        }
        for (const HeldJointWrite& held : animator->state->Writes())
        {
            animatorView.writes.push_back(BehaviourWriteOf(held));
        }
    }

    ghost::Entity view{name,
                       transformView,
                       (rigidbody != nullptr) ? &rigidbodyView : nullptr,
                       (collider != nullptr) ? &colliderView : nullptr,
                       (meshRenderer != nullptr) ? &meshRendererView : nullptr,
                       (spriteRenderer != nullptr) ? &spriteRendererView : nullptr,
                       (textRenderer != nullptr) ? &textRendererView : nullptr,
                       (animator != nullptr) ? &animatorView : nullptr,
                       (character != nullptr) ? &characterView : nullptr,
                       (vehicle != nullptr) ? &vehicleView : nullptr,
                       worldView};

    behaviourEntity = entity;
    SceneService* callingScene = g_behaviourScene;
    g_behaviourScene = this;
    std::string failure;
    try
    {
        call(*behaviour.instance, view);
    }
    catch (const std::exception& exception)
    {
        failure = exception.what();
        if (failure.empty())
        {
            failure = "an exception";
        }
    }
    catch (...)
    {
        failure = "something that is not a std::exception";
    }
    behaviourEntity = entt::null;
    g_behaviourScene = callingScene;

    if (!failure.empty())
    {
        LogService::Log("[SceneService] The behaviour of " + name + " threw in " + callbackName + ": " + failure +
                          ". It is off until the scene is built again.");
        behaviour.isDisabled = true;
        return false;
    }

    // Back out, field by field, keeping the old value of anything that is not
    // one the engine can use: a position or speed that is not a number, a mass
    // that is not positive, a colour that does not parse.
    bool refused = false;
    refused |= !CopyFinite(view.transform.x, transform.x);
    refused |= !CopyFinite(view.transform.y, transform.y);
    refused |= !CopyFinite(view.transform.z, transform.z);
    refused |= !CopyFinite(view.transform.scaleX, transform.scaleX);
    refused |= !CopyFinite(view.transform.scaleY, transform.scaleY);
    refused |= !CopyFinite(view.transform.scaleZ, transform.scaleZ);

    const ghost::Rotation& rotation = view.transform.rotation;
    if (std::isfinite(rotation.x) && std::isfinite(rotation.y) && std::isfinite(rotation.z) &&
        std::isfinite(rotation.w))
    {
        Rotation written;
        written.x = rotation.x;
        written.y = rotation.y;
        written.z = rotation.z;
        written.w = rotation.w;
        transform.rotation = RotationMath::Normalized(written);
    }
    else
    {
        refused = true;
    }

    // Where its own Transform now puts it, and what hangs below it.
    PlaceChildrenOf(entity);

    // Read from the copies, not through the view's pointers: those point at
    // the copies anyway, and are null exactly where there is nothing to write.
    if (rigidbody != nullptr)
    {
        refused |= !CopyFinite(rigidbodyView.velocityX, rigidbody->velocityX);
        refused |= !CopyFinite(rigidbodyView.velocityY, rigidbody->velocityY);
        refused |= !CopyFinite(rigidbodyView.velocityZ, rigidbody->velocityZ);
        refused |= !CopyFinite(rigidbodyView.angularVelocityX, rigidbody->angularVelocityX);
        refused |= !CopyFinite(rigidbodyView.angularVelocityY, rigidbody->angularVelocityY);
        refused |= !CopyFinite(rigidbodyView.angularVelocityZ, rigidbody->angularVelocityZ);
        rigidbody->useGravity = rigidbodyView.useGravity;
        if (std::isfinite(rigidbodyView.mass) && rigidbodyView.mass > 0.0f)
        {
            rigidbody->mass = rigidbodyView.mass;
        }
        else
        {
            refused = true;
        }
        rigidbody->isKinematic = rigidbodyView.isKinematic;
        ApplyBehaviourPhysics(entity, *rigidbody, rigidbodyView);
    }
    if (vehicle != nullptr)
    {
        refused |= !CopyFinite(vehicleView.throttle, vehicle->throttle);
        refused |= !CopyFinite(vehicleView.steering, vehicle->steering);
        refused |= !CopyFinite(vehicleView.brake, vehicle->brake);
        vehicle->handbrake = vehicleView.handbrake;
    }
    if (character != nullptr)
    {
        refused |= !CopyFinite(characterView.velocityX, character->velocityX);
        refused |= !CopyFinite(characterView.velocityY, character->velocityY);
        refused |= !CopyFinite(characterView.velocityZ, character->velocityZ);
    }
    if (collider != nullptr)
    {
        refused |= !CopyFinite(colliderView.restitution, collider->restitution);
        refused |= !CopyFinite(colliderView.friction, collider->friction);
    }

    if (meshRenderer != nullptr && meshRendererView.color != meshRenderer->colorHex)
    {
        if (IsReadableColor(meshRendererView.color))
        {
            meshRenderer->colorHex = meshRendererView.color;
        }
        else
        {
            refused = true;
        }
    }

    // A run's writes, like every behaviour write: Stop puts back the scene's.
    if (spriteRenderer != nullptr && spriteRendererView.color != spriteRenderer->colorHex)
    {
        if (IsReadableColor(spriteRendererView.color))
        {
            spriteRenderer->colorHex = spriteRendererView.color;
        }
        else
        {
            refused = true;
        }
    }
    if (textRenderer != nullptr)
    {
        textRenderer->text = textRendererView.text;
        if (textRendererView.color != textRenderer->colorHex)
        {
            if (IsReadableColor(textRendererView.color))
            {
                textRenderer->colorHex = textRendererView.color;
            }
            else
            {
                refused = true;
            }
        }
    }

    // Another clip, or the same one again, played from its start over the
    // fade the behaviour gave; a clip its mesh has not is refused.
    if (animator != nullptr)
    {
        refused |= !CopyFinite(animatorView.speed, animator->speed);
        animator->loop = animatorView.loop;
        if (animatorView.clip != animator->clip || animatorView.restart)
        {
            const std::shared_ptr<const MeshRig>& rig = animator->state->Rig();
            if (rig != nullptr && (animatorView.clip.empty() || Animation::FindClip(*rig, animatorView.clip) >= 0))
            {
                float fade = std::isfinite(animatorView.fadeSeconds) ? std::max(animatorView.fadeSeconds, 0.0f) : 0.0f;
                animator->clip = animatorView.clip;
                animator->state->Play(animatorView.clip, fade);
            }
            else
            {
                refused = true;
            }
        }

        // The joints it holds and writes, as the behaviour left them
        // (inverse-kinematics.md D3); the same as before changes nothing.
        std::vector<HeldJointWrite> writes;
        for (const ghost::JointWrite& write : animatorView.writes)
        {
            writes.push_back(HeldWriteOf(write));
        }
        std::vector<HeldJointReach> reaches;
        for (const ghost::JointReach& reach : animatorView.reaches)
        {
            reaches.push_back(HeldReachOf(reach));
        }
        std::string problem;
        if (!animator->state->Replace(writes, reaches, problem))
        {
            refused = true;
        }
    }

    if (refused && !behaviour.hasReportedRefusedWrite)
    {
        behaviour.hasReportedRefusedWrite = true;
        LogService::Log("[SceneService] The behaviour of " + name + " wrote something the engine cannot use in " +
                          callbackName + " (a value that is not a number, a mass that is not positive, a colour "
                          "that is not \"#RRGGBB\", a clip its mesh has not, or a joint held or written that its "
                          "rig has not); the old value was kept, and such a joint left out.");
    }
    return true;
}

void SceneService::UsePointerView(const SceneViewMatrices& view, float panelX, float panelY, float panelWidth,
                                   float panelHeight)
{
    pointerView = view;
    pointerPanelX = panelX;
    pointerPanelY = panelY;
    pointerPanelWidth = panelWidth;
    pointerPanelHeight = panelHeight;
}

bool SceneService::PointerOnView(float& outX, float& outY) const
{
    outX = -1.0f;
    outY = -1.0f;
    if (!pointerView.isValid || pointerPanelWidth <= 0.0f || pointerPanelHeight <= 0.0f)
    {
        return false;
    }

    // Input parks the pointer at (-1, -1) while its gate is shut, which is
    // off every view.
    float fractionX = (static_cast<float>(Input::MouseX()) - pointerPanelX) / pointerPanelWidth;
    float fractionY = (static_cast<float>(Input::MouseY()) - pointerPanelY) / pointerPanelHeight;
    if (!(fractionX >= 0.0f && fractionX <= 1.0f && fractionY >= 0.0f && fractionY <= 1.0f))
    {
        return false;
    }
    outX = fractionX;
    outY = fractionY;
    return true;
}

bool SceneService::PointerOverForBehaviour(std::string& outName)
{
    float fractionX = -1.0f;
    float fractionY = -1.0f;
    if (!PointerOnView(fractionX, fractionY))
    {
        return false;
    }

    // From the pointer's place on the view back through the camera: its
    // points on the near and the far plane, top-left window points becoming
    // centre-origin device coordinates with +Y up.
    glm::vec2 device(2.0f * fractionX - 1.0f, 1.0f - 2.0f * fractionY);
    glm::mat4 inverseViewProjection = glm::inverse(pointerView.projection * pointerView.view);
    // The near and far planes' depths as the projection has them: -1 and 1,
    // or 1 and 0 for the picture's reversed one (DepthRange.h).
    bool isReversed = pointerView.projection[2][3] < 0.0f && pointerView.projection[2][2] > 0.0f;
    glm::vec4 nearPoint = inverseViewProjection * glm::vec4(device, isReversed ? 1.0f : -1.0f, 1.0f);
    glm::vec4 farPoint = inverseViewProjection * glm::vec4(device, isReversed ? 0.0f : 1.0f, 1.0f);
    if (nearPoint.w == 0.0f || farPoint.w == 0.0f)
    {
        return false;
    }
    glm::vec3 origin = glm::vec3(nearPoint) / nearPoint.w;
    glm::vec3 direction = glm::vec3(farPoint) / farPoint.w - origin;
    float length = glm::length(direction);
    if (!std::isfinite(length) || length < 1e-6f)
    {
        return false;
    }

    // Nothing left out: this is no ray from inside a body, and a button asks
    // after itself.
    PhysicsWorld::Hit hit;
    if (!physicsWorld->Raycast(origin, direction / length, std::numeric_limits<float>::infinity(),
                               PhysicsWorld::AllLayers, 0, hit))
    {
        return false;
    }
    entt::entity met = SceneBodies::EntityOf(registry, hit.owner, hit.body);
    if (met == entt::null)
    {
        return false;
    }
    outName = registry.get<NameComponent>(met).name;
    return true;
}

bool SceneService::GameCameraTransform(TransformComponent& outTransform)
{
    entt::entity camera = GameCamera();
    if (camera == entt::null)
    {
        return false;
    }
    outTransform = registry.get<TransformComponent>(camera);
    return true;
}

namespace
{
    // What a ground tile's body is owned by in the world: no entity.
    const std::uint64_t kGroundTileOwner = static_cast<std::uint64_t>(entt::to_integral(entt::entity{entt::null}));

    bool IsFinite(const glm::vec3& vector)
    {
        return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
    }

    PhysicsWorld::Ground GroundOf(const GroundTileSpec& spec, const std::uint16_t* samples, const PhysicsSpec& physics)
    {
        PhysicsWorld::Ground ground;
        ground.samples = samples;
        ground.samplesX = spec.samplesX;
        ground.samplesZ = spec.samplesZ;
        ground.sampleMetres = spec.sampleMetres;
        ground.originX = spec.originX;
        ground.originZ = spec.originZ;
        ground.lowest = spec.lowest;
        ground.range = spec.range;
        ground.friction = spec.friction;
        ground.restitution = spec.restitution;
        ground.layer = SceneBodies::LayerIndex(physics, spec.layer);
        ground.owner = kGroundTileOwner;
        return ground;
    }

    // One cast of the world's, for a behaviour and for a game alike: `kind`
    // 0 a ray, 1 a ball of `halfExtents.x`, 2 a box. A direction of no
    // length or a number that is not one meets nothing; a distance that is
    // not a number is no limit.
    bool CastInWorld(const PhysicsWorld& world, int kind, const glm::vec3& origin, const glm::vec3& halfExtents,
                     const glm::quat& rotation, const glm::vec3& direction, float maxDistance, unsigned int layers,
                     PhysicsWorld::BodyId ignored, PhysicsWorld::Hit& outHit)
    {
        float directionLength = glm::length(direction);
        if (!IsFinite(origin) || !std::isfinite(directionLength) || directionLength < 1e-6f)
        {
            return false;
        }
        glm::vec3 along = direction / directionLength;
        float limit = std::isnan(maxDistance) ? std::numeric_limits<float>::infinity() : maxDistance;
        if (kind == 1)
        {
            return world.SphereCast(origin, halfExtents.x, along, limit, layers, ignored, outHit);
        }
        if (kind == 2)
        {
            return world.BoxCast(origin, halfExtents, rotation, along, limit, layers, ignored, outHit);
        }
        return world.Raycast(origin, along, limit, layers, ignored, outHit);
    }
}

bool SceneService::CastForBehaviour(int kind, const glm::vec3& origin, const glm::vec3& halfExtents,
                                    const glm::quat& rotation, const glm::vec3& direction, float maxDistance,
                                    unsigned int layers, ghost::RayHit& outHit)
{
    // Never the asking entity's own body.
    PhysicsWorld::BodyId asking = 0;
    if (behaviourEntity != entt::null && registry.valid(behaviourEntity))
    {
        const PhysicsBodyComponent* held = registry.try_get<PhysicsBodyComponent>(behaviourEntity);
        asking = (held != nullptr) ? held->body : 0;
    }

    PhysicsWorld::Hit hit;
    bool isMet = CastInWorld(*physicsWorld, kind, origin, halfExtents, rotation, direction, maxDistance, layers,
                             asking, hit);
    entt::entity met = isMet ? SceneBodies::EntityOf(registry, hit.owner, hit.body) : entt::null;
    if (met == entt::null)
    {
        return false;
    }

    outHit.name = registry.get<NameComponent>(met).name;
    outHit.distance = hit.distance;
    outHit.point = ghost::Vector3{hit.point.x, hit.point.y, hit.point.z};
    outHit.normal = ghost::Vector3{hit.normal.x, hit.normal.y, hit.normal.z};
    return true;
}

int SceneService::OverlapForBehaviour(bool isBox, const glm::vec3& center, const glm::vec3& halfExtents,
                                      const glm::quat& rotation, unsigned int layers,
                                      std::vector<std::string>& outNames)
{
    PhysicsWorld::BodyId asking = 0;
    if (behaviourEntity != entt::null && registry.valid(behaviourEntity))
    {
        const PhysicsBodyComponent* held = registry.try_get<PhysicsBodyComponent>(behaviourEntity);
        asking = (held != nullptr) ? held->body : 0;
    }

    std::vector<PhysicsWorld::Hit> hits;
    if (isBox)
    {
        physicsWorld->OverlapBox(center, halfExtents, rotation, layers, asking, hits);
    }
    else
    {
        physicsWorld->OverlapSphere(center, halfExtents.x, layers, asking, hits);
    }
    for (const PhysicsWorld::Hit& hit : hits)
    {
        entt::entity met = SceneBodies::EntityOf(registry, hit.owner, hit.body);
        if (met != entt::null)
        {
            outNames.push_back(registry.get<NameComponent>(met).name);
        }
    }
    return static_cast<int>(outNames.size());
}

unsigned int SceneService::LayerMaskForBehaviour(const std::string& layerName) const
{
    int index = SceneBodies::LayerIndex(authoredScene.physics, layerName, true);
    return (index >= 0 && index < PhysicsWorld::MaximumLayers) ? (1u << index) : 0u;
}

GroundTileHandle SceneService::AddGroundTile(const GroundTileSpec& spec, const std::uint16_t* grid)
{
    if (grid == nullptr || spec.samplesX < 2 || spec.samplesZ < 2 || !(spec.sampleMetres > 0.0f) ||
        !std::isfinite(spec.originX) || !std::isfinite(spec.originZ) || !std::isfinite(spec.lowest) ||
        !std::isfinite(spec.range))
    {
        LogService::Log("[SceneService] A ground tile was not made: it needs a grid of two samples a side or more, "
                        "metres between them and heights that are numbers.");
        return GroundTileHandle();
    }

    GroundTile tile;
    tile.spec = spec;
    tile.samples.assign(grid, grid + static_cast<std::size_t>(spec.samplesX) * static_cast<std::size_t>(spec.samplesZ));
    PhysicsWorld::BodyId body = physicsWorld->AddGroundTile(GroundOf(spec, tile.samples.data(), authoredScene.physics));
    if (body == 0)
    {
        LogService::Log("[SceneService] A ground tile was not made: the physics world did not take it.");
        return GroundTileHandle();
    }
    groundTiles.emplace(body, std::move(tile));

    GroundTileHandle handle;
    handle.tile = body;
    handle.world = worldGeneration;
    return handle;
}

bool SceneService::IsAlive(GroundTileHandle tile) const
{
    return tile.tile != 0 && tile.world == worldGeneration && groundTiles.find(tile.tile) != groundTiles.end();
}

bool SceneService::WriteGroundTile(GroundTileHandle tile, const std::uint16_t* grid,
                                   const HeightfieldRectangle& rectangle)
{
    GroundTileWrite write;
    write.tile = tile;
    write.grid = grid;
    write.rectangle = rectangle;
    return WriteGroundTiles(&write, 1) == 1;
}

int SceneService::WriteGroundTiles(const GroundTileWrite* writes, std::size_t count)
{
    // Only the samples that changed are handed to the physics world: the
    // tile is seen as squares of kChangedSquare samples, and each run of
    // squares along a row in which a sample changed is one rectangle
    // written. A game writes the rectangle round what its cells changed,
    // and the changes in it are scattered (sand flowing here and there in
    // a chunk) or smaller than a sample's step; rewriting what did not
    // change (the shape's samples, its edges, the compound's box, what
    // rests there woken) is all cost, and a write's cost is its area
    // (Sands' G87 p4: sixteen sweeping wrote 300,000 samples a frame at
    // the 95th of which 70,000 had changed, 10 ms of the frame). Every
    // tile's runs are then handed over at once, to be written side by side
    // (PhysicsWorld::UpdateGroundTiles).
    constexpr int kChangedSquare = 16;
    std::vector<PhysicsWorld::GroundTileUpdate> updates;
    int taken = 0;
    for (std::size_t writeIndex = 0; writeIndex < count; ++writeIndex)
    {
        const GroundTileWrite& write = writes[writeIndex];
        const HeightfieldRectangle& rectangle = write.rectangle;
        if (!IsAlive(write.tile) || write.grid == nullptr)
        {
            continue;
        }
        GroundTile& held = groundTiles.find(write.tile.tile)->second;
        if (rectangle.minX < 0 || rectangle.minZ < 0 || rectangle.maxX >= held.spec.samplesX ||
            rectangle.maxZ >= held.spec.samplesZ || rectangle.minX > rectangle.maxX || rectangle.minZ > rectangle.maxZ)
        {
            continue;
        }
        taken++;
        int squaresX = (held.spec.samplesX + kChangedSquare - 1) / kChangedSquare;
        int squaresZ = (held.spec.samplesZ + kChangedSquare - 1) / kChangedSquare;
        int firstSquareX = rectangle.minX / kChangedSquare;
        int lastSquareX = rectangle.maxX / kChangedSquare;
        int firstSquareZ = rectangle.minZ / kChangedSquare;
        int lastSquareZ = rectangle.maxZ / kChangedSquare;
        std::vector<unsigned char> changedSquares(static_cast<std::size_t>(squaresX) * static_cast<std::size_t>(squaresZ),
                                                  0);
        bool isAnyChanged = false;
        for (int z = rectangle.minZ; z <= rectangle.maxZ; ++z)
        {
            std::size_t rowStart = static_cast<std::size_t>(z) * static_cast<std::size_t>(held.spec.samplesX);
            std::size_t squareRow = static_cast<std::size_t>(z / kChangedSquare) * static_cast<std::size_t>(squaresX);
            for (int x = rectangle.minX; x <= rectangle.maxX; ++x)
            {
                std::size_t index = rowStart + static_cast<std::size_t>(x);
                if (held.samples[index] != write.grid[index])
                {
                    held.samples[index] = write.grid[index];
                    changedSquares[squareRow + static_cast<std::size_t>(x / kChangedSquare)] = 1;
                    isAnyChanged = true;
                }
            }
        }
        if (!isAnyChanged)
        {
            continue;
        }
        // A tile named twice is one update: its shape is written once, from
        // its samples as both left them.
        auto update = std::find_if(updates.begin(), updates.end(), [&](const PhysicsWorld::GroundTileUpdate& each)
                                   { return each.tile == write.tile.tile; });
        if (update == updates.end())
        {
            PhysicsWorld::GroundTileUpdate made;
            made.tile = write.tile.tile;
            made.ground = GroundOf(held.spec, held.samples.data(), authoredScene.physics);
            updates.push_back(std::move(made));
            update = updates.end() - 1;
        }
        for (int squareZ = firstSquareZ; squareZ <= lastSquareZ; ++squareZ)
        {
            int squareX = firstSquareX;
            while (squareX <= lastSquareX)
            {
                if (changedSquares[static_cast<std::size_t>(squareZ) * static_cast<std::size_t>(squaresX) +
                                   static_cast<std::size_t>(squareX)] == 0)
                {
                    ++squareX;
                    continue;
                }
                int runEnd = squareX;
                while (runEnd + 1 <= lastSquareX &&
                       changedSquares[static_cast<std::size_t>(squareZ) * static_cast<std::size_t>(squaresX) +
                                      static_cast<std::size_t>(runEnd + 1)] != 0)
                {
                    ++runEnd;
                }
                PhysicsWorld::GroundRectangle run;
                run.minX = std::max(rectangle.minX, squareX * kChangedSquare);
                run.maxX = std::min(rectangle.maxX, (runEnd + 1) * kChangedSquare - 1);
                run.minZ = std::max(rectangle.minZ, squareZ * kChangedSquare);
                run.maxZ = std::min(rectangle.maxZ, (squareZ + 1) * kChangedSquare - 1);
                update->rectangles.push_back(run);
                squareX = runEnd + 1;
            }
        }
    }
    if (!updates.empty())
    {
        physicsWorld->UpdateGroundTiles(updates);
    }
    return taken;
}

bool SceneService::RemoveGroundTile(GroundTileHandle tile)
{
    if (!IsAlive(tile))
    {
        return false;
    }
    physicsWorld->RemoveGroundTile(tile.tile);
    groundTiles.erase(tile.tile);
    return true;
}

std::uint64_t SceneService::BodyOf(SceneObjectHandle handle) const
{
    entt::entity entity = EntityOf(handle);
    if (entity == entt::null)
    {
        return 0;
    }
    const PhysicsBodyComponent* held = registry.try_get<PhysicsBodyComponent>(entity);
    if (held != nullptr)
    {
        return held->body;
    }
    const PhysicsCharacterComponent* walker = registry.try_get<PhysicsCharacterComponent>(entity);
    return (walker != nullptr) ? walker->body : 0;
}

bool SceneService::NameBody(std::uint64_t body, std::uint64_t owner, SceneObjectHandle& outObject,
                            GroundTileHandle& outTile) const
{
    outObject = SceneObjectHandle();
    outTile = GroundTileHandle();
    if (groundTiles.find(body) != groundTiles.end())
    {
        outTile.tile = body;
        outTile.world = worldGeneration;
        return true;
    }
    entt::entity entity = SceneBodies::EntityOf(registry, owner, body);
    if (entity == entt::null)
    {
        return false;
    }
    outObject = HandleOf(entity);
    return !outObject.IsNull();
}

bool SceneService::PlaceBody(SceneObjectHandle handle, const glm::vec3& position, const glm::quat& rotation,
                             const glm::vec3& velocity, const glm::vec3& angularVelocity)
{
    entt::entity entity = EntityOf(handle);
    float turnLength = glm::length(rotation);
    if (entity == entt::null || !IsFinite(position) || !IsFinite(velocity) || !IsFinite(angularVelocity) ||
        !std::isfinite(turnLength) || turnLength < 1e-6f ||
        !registry.any_of<ColliderComponent, RigidbodyComponent, CharacterControllerComponent>(entity))
    {
        return false;
    }

    // The Transform, in the world, and its own under a parent worked back,
    // as a behaviour's MovePosition writes it.
    TransformComponent world = registry.get<TransformComponent>(entity);
    world.x = position.x;
    world.y = position.y;
    world.z = position.z;
    world.rotation = RotationMath::FromQuat(rotation / turnLength);
    registry.get<TransformComponent>(entity) = world;
    ParentComponent* parent = registry.try_get<ParentComponent>(entity);
    if (parent != nullptr && parent->parent != entt::null && registry.valid(parent->parent) &&
        registry.all_of<TransformComponent>(parent->parent))
    {
        parent->local = TransformHierarchy::Relative(registry.get<TransformComponent>(parent->parent), world);
    }
    PlaceChildrenOf(entity);

    RigidbodyComponent* rigidbody = registry.try_get<RigidbodyComponent>(entity);
    if (rigidbody != nullptr)
    {
        rigidbody->velocityX = velocity.x;
        rigidbody->velocityY = velocity.y;
        rigidbody->velocityZ = velocity.z;
        rigidbody->angularVelocityX = angularVelocity.x;
        rigidbody->angularVelocityY = angularVelocity.y;
        rigidbody->angularVelocityZ = angularVelocity.z;
    }
    SceneBodies::Place(registry, *physicsWorld, entity);
    return true;
}

bool SceneService::ReadBody(SceneObjectHandle handle, BodyReading& outReading) const
{
    PhysicsWorld::BodyId body = BodyOf(handle);
    PhysicsWorld::State state;
    if (body == 0 || !physicsWorld->Read(body, state))
    {
        return false;
    }
    outReading.position = state.position;
    outReading.rotation = state.rotation;
    outReading.velocity = state.velocity;
    outReading.angularVelocity = state.angularVelocity;
    outReading.isAwake = state.isAwake;
    return true;
}

bool SceneService::AddImpulse(SceneObjectHandle handle, const glm::vec3& impulse)
{
    entt::entity entity = EntityOf(handle);
    RigidbodyComponent* rigidbody = (entity != entt::null) ? registry.try_get<RigidbodyComponent>(entity) : nullptr;
    if (rigidbody == nullptr || rigidbody->isKinematic || !IsFinite(impulse))
    {
        return false;
    }
    // Its change of velocity, written where the velocity is kept, as a
    // behaviour's is: the next step or sync sets it, and wakes the body.
    float mass = std::max(rigidbody->mass, World::MinimumMass);
    rigidbody->velocityX += impulse.x / mass;
    rigidbody->velocityY += impulse.y / mass;
    rigidbody->velocityZ += impulse.z / mass;
    return true;
}

bool SceneService::AddForce(SceneObjectHandle handle, const glm::vec3& force)
{
    entt::entity entity = EntityOf(handle);
    const RigidbodyComponent* rigidbody = (entity != entt::null) ? registry.try_get<RigidbodyComponent>(entity)
                                                                : nullptr;
    if (rigidbody == nullptr || rigidbody->isKinematic || !IsFinite(force))
    {
        return false;
    }
    BodyPush push;
    push.entity = entity;
    push.force = force;
    bodyPushes.push_back(push);
    return true;
}

bool SceneService::AddTorque(SceneObjectHandle handle, const glm::vec3& torque)
{
    entt::entity entity = EntityOf(handle);
    const RigidbodyComponent* rigidbody = (entity != entt::null) ? registry.try_get<RigidbodyComponent>(entity)
                                                                : nullptr;
    if (rigidbody == nullptr || rigidbody->isKinematic || !IsFinite(torque))
    {
        return false;
    }
    BodyPush push;
    push.entity = entity;
    push.torque = torque;
    bodyPushes.push_back(push);
    return true;
}

void SceneService::ApplyBodyPushes()
{
    for (const BodyPush& push : bodyPushes)
    {
        if (!registry.valid(push.entity))
        {
            continue;
        }
        const PhysicsBodyComponent* held = registry.try_get<PhysicsBodyComponent>(push.entity);
        if (held == nullptr)
        {
            continue;
        }
        if (push.force != glm::vec3(0.0f))
        {
            physicsWorld->AddForce(held->body, push.force);
        }
        if (push.torque != glm::vec3(0.0f))
        {
            physicsWorld->AddTorque(held->body, push.torque);
        }
    }
}

bool SceneService::WakeBody(SceneObjectHandle handle)
{
    entt::entity entity = EntityOf(handle);
    const PhysicsBodyComponent* held = (entity != entt::null) ? registry.try_get<PhysicsBodyComponent>(entity)
                                                              : nullptr;
    if (held == nullptr || held->seen.motion != PhysicsBody::Motion::Dynamic)
    {
        return false;
    }
    physicsWorld->Wake(held->body);
    return true;
}

bool SceneService::SleepBody(SceneObjectHandle handle)
{
    entt::entity entity = EntityOf(handle);
    PhysicsBodyComponent* held = (entity != entt::null) ? registry.try_get<PhysicsBodyComponent>(entity) : nullptr;
    RigidbodyComponent* rigidbody = (held != nullptr) ? registry.try_get<RigidbodyComponent>(entity) : nullptr;
    if (rigidbody == nullptr || held->seen.motion != PhysicsBody::Motion::Dynamic)
    {
        return false;
    }
    // It stands where it is: its velocities none in the world, in its
    // Rigidbody and in what was last seen of both, so the next sync finds
    // nothing written.
    physicsWorld->Sleep(held->body);
    rigidbody->velocityX = 0.0f;
    rigidbody->velocityY = 0.0f;
    rigidbody->velocityZ = 0.0f;
    rigidbody->angularVelocityX = 0.0f;
    rigidbody->angularVelocityY = 0.0f;
    rigidbody->angularVelocityZ = 0.0f;
    held->seen.velocity = glm::vec3(0.0f);
    held->seen.angularVelocity = glm::vec3(0.0f);
    held->rigidbodySeen.velocityX = 0.0f;
    held->rigidbodySeen.velocityY = 0.0f;
    held->rigidbodySeen.velocityZ = 0.0f;
    held->rigidbodySeen.angularVelocityX = 0.0f;
    held->rigidbodySeen.angularVelocityY = 0.0f;
    held->rigidbodySeen.angularVelocityZ = 0.0f;
    return true;
}

bool SceneService::AddImpulseAt(SceneObjectHandle handle, const glm::vec3& impulse, const glm::vec3& point)
{
    entt::entity entity = EntityOf(handle);
    PhysicsBodyComponent* held = (entity != entt::null) ? registry.try_get<PhysicsBodyComponent>(entity) : nullptr;
    if (held == nullptr || held->seen.motion != PhysicsBody::Motion::Dynamic || !IsFinite(impulse) ||
        !IsFinite(point) || !registry.all_of<RigidbodyComponent>(entity))
    {
        return false;
    }
    // Whatever velocity was written to its Rigidbody since the last step
    // first, so the impulse adds to it; then the impulse, on the body
    // itself, and the velocities it left read back as seen.
    SceneBodies::GiveVelocities(registry, *physicsWorld, entity);
    physicsWorld->AddImpulseAt(held->body, impulse, point);
    SceneBodies::TakeVelocities(registry, *physicsWorld, entity);
    return true;
}

bool SceneService::AddAngularImpulse(SceneObjectHandle handle, const glm::vec3& impulse)
{
    entt::entity entity = EntityOf(handle);
    PhysicsBodyComponent* held = (entity != entt::null) ? registry.try_get<PhysicsBodyComponent>(entity) : nullptr;
    if (held == nullptr || held->seen.motion != PhysicsBody::Motion::Dynamic || !IsFinite(impulse) ||
        !registry.all_of<RigidbodyComponent>(entity))
    {
        return false;
    }
    SceneBodies::GiveVelocities(registry, *physicsWorld, entity);
    physicsWorld->AddAngularImpulse(held->body, impulse);
    SceneBodies::TakeVelocities(registry, *physicsWorld, entity);
    return true;
}

bool SceneService::DriveVehicle(SceneObjectHandle chassis, float throttle, float steering, float brake, bool handbrake)
{
    entt::entity entity = EntityOf(chassis);
    VehicleComponent* vehicle = (entity != entt::null) ? registry.try_get<VehicleComponent>(entity) : nullptr;
    if (vehicle == nullptr || !std::isfinite(throttle) || !std::isfinite(steering) || !std::isfinite(brake))
    {
        return false;
    }
    vehicle->throttle = throttle;
    vehicle->steering = steering;
    vehicle->brake = brake;
    vehicle->handbrake = handbrake;
    return true;
}

bool SceneService::SetWheelGrip(SceneObjectHandle wheel, float along, float across)
{
    entt::entity entity = EntityOf(wheel);
    WheelComponent* held = (entity != entt::null) ? registry.try_get<WheelComponent>(entity) : nullptr;
    if (held == nullptr || !std::isfinite(along) || !std::isfinite(across))
    {
        return false;
    }
    held->gripAlongScale = std::max(along, 0.0f);
    held->gripAcrossScale = std::max(across, 0.0f);
    return true;
}

bool SceneService::ReadVehicle(SceneObjectHandle chassis, VehicleReading& outReading) const
{
    entt::entity entity = EntityOf(chassis);
    const VehicleComponent* vehicle = (entity != entt::null) ? registry.try_get<VehicleComponent>(entity) : nullptr;
    if (vehicle == nullptr)
    {
        return false;
    }
    outReading = VehicleReading();
    outReading.speedAlong = vehicle->speed;
    outReading.speedAcross = vehicle->sideSpeed;
    const PhysicsVehicleComponent* made = registry.try_get<PhysicsVehicleComponent>(entity);
    if (made == nullptr)
    {
        return true;
    }
    outReading.vehicle = made->vehicle;
    constexpr float radiansToDegrees = 180.0f / 3.14159265358979f;
    for (entt::entity wheelEntity : made->wheels)
    {
        const WheelComponent* wheel = registry.valid(wheelEntity) ? registry.try_get<WheelComponent>(wheelEntity)
                                                                  : nullptr;
        if (wheel == nullptr)
        {
            continue;
        }
        WheelReading reading;
        reading.wheel = HandleOf(wheelEntity);
        reading.isTouching = wheel->hasContact;
        if (wheel->hasContact)
        {
            NameBody(wheel->contactBody, wheel->contactOwner, reading.touchedObject, reading.touchedTile);
            reading.point = wheel->contactPoint;
            reading.normal = wheel->contactNormal;
        }
        reading.ride = wheel->pressedMetres;
        reading.slipAlong = wheel->slipAlong;
        reading.slipAcross = wheel->slipAcross * radiansToDegrees;
        reading.turnSpeed = wheel->angularVelocity;
        reading.steerAngle = wheel->steerRadians * radiansToDegrees;
        outReading.wheels.push_back(reading);
    }
    return true;
}

bool SceneService::MoveCharacter(SceneObjectHandle handle, float velocityX, float velocityZ)
{
    entt::entity entity = EntityOf(handle);
    CharacterControllerComponent* character =
        (entity != entt::null) ? registry.try_get<CharacterControllerComponent>(entity) : nullptr;
    if (character == nullptr || !std::isfinite(velocityX) || !std::isfinite(velocityZ))
    {
        return false;
    }
    character->velocityX = velocityX;
    character->velocityZ = velocityZ;
    return true;
}

bool SceneService::LaunchCharacter(SceneObjectHandle handle, float upwardSpeed)
{
    entt::entity entity = EntityOf(handle);
    CharacterControllerComponent* character =
        (entity != entt::null) ? registry.try_get<CharacterControllerComponent>(entity) : nullptr;
    if (character == nullptr || !std::isfinite(upwardSpeed))
    {
        return false;
    }
    character->velocityY = upwardSpeed;
    return true;
}

bool SceneService::SetCharacterClimb(SceneObjectHandle handle, float slopeLimit, float stepHeight)
{
    entt::entity entity = EntityOf(handle);
    CharacterControllerComponent* character =
        (entity != entt::null) ? registry.try_get<CharacterControllerComponent>(entity) : nullptr;
    if (character == nullptr || !std::isfinite(slopeLimit) || !std::isfinite(stepHeight))
    {
        return false;
    }
    // Taken by the next step or sync, where the character stands.
    character->spec.slopeLimit = std::min(std::max(slopeLimit, 0.0f), 89.0f);
    character->spec.stepHeight = std::max(stepHeight, 0.0f);
    return true;
}

bool SceneService::ReadCharacter(SceneObjectHandle handle, CharacterReading& outReading) const
{
    entt::entity entity = EntityOf(handle);
    const CharacterControllerComponent* character =
        (entity != entt::null) ? registry.try_get<CharacterControllerComponent>(entity) : nullptr;
    const TransformComponent* transform =
        (character != nullptr) ? registry.try_get<TransformComponent>(entity) : nullptr;
    if (character == nullptr || transform == nullptr)
    {
        return false;
    }
    outReading = CharacterReading();
    // Where the last step left it, not where a frame draws it.
    const PhysicsCharacterComponent* made = registry.try_get<PhysicsCharacterComponent>(entity);
    const TransformComponent& stepped = (made != nullptr) ? made->transformSeen : *transform;
    outReading.character = (made != nullptr) ? made->character : 0;
    outReading.position = glm::vec3(stepped.x, stepped.y, stepped.z);
    outReading.velocity = character->velocity;
    outReading.isGrounded = character->isGrounded;
    outReading.groundNormal = character->groundNormal;
    if (character->groundBody != 0)
    {
        NameBody(character->groundBody, character->groundOwner, outReading.groundObject, outReading.groundTile);
        outReading.groundVelocity = character->groundVelocity;
    }
    if (character->shoveBody != 0)
    {
        GroundTileHandle tile;
        NameBody(character->shoveBody, character->shoveOwner, outReading.shovedBy, tile);
        outReading.shoveVelocity = character->shoveVelocity;
        outReading.shoveSpeed = character->shoveSpeed;
    }
    return true;
}

bool SceneService::SetBodyKinematic(SceneObjectHandle handle, bool isKinematic)
{
    entt::entity entity = EntityOf(handle);
    RigidbodyComponent* rigidbody = (entity != entt::null) ? registry.try_get<RigidbodyComponent>(entity) : nullptr;
    if (rigidbody == nullptr)
    {
        return false;
    }
    rigidbody->isKinematic = isKinematic;
    return true;
}

unsigned int SceneService::LayerMask(const std::string& layerName) const
{
    return LayerMaskForBehaviour(layerName);
}

bool SceneService::Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, BodyHit& outHit,
                           unsigned int layers, SceneObjectHandle ignored) const
{
    PhysicsWorld::Hit hit;
    if (!CastInWorld(*physicsWorld, 0, origin, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), direction,
                     maxDistance, layers, BodyOf(ignored), hit) ||
        !NameBody(hit.body, hit.owner, outHit.object, outHit.tile))
    {
        return false;
    }
    outHit.distance = hit.distance;
    outHit.point = hit.point;
    outHit.normal = hit.normal;
    return true;
}

bool SceneService::SphereCast(const glm::vec3& origin, float radius, const glm::vec3& direction, float maxDistance,
                              BodyHit& outHit, unsigned int layers, SceneObjectHandle ignored) const
{
    PhysicsWorld::Hit hit;
    if (!std::isfinite(radius) ||
        !CastInWorld(*physicsWorld, 1, origin, glm::vec3(radius), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), direction,
                     maxDistance, layers, BodyOf(ignored), hit) ||
        !NameBody(hit.body, hit.owner, outHit.object, outHit.tile))
    {
        return false;
    }
    outHit.distance = hit.distance;
    outHit.point = hit.point;
    outHit.normal = hit.normal;
    return true;
}

bool SceneService::BoxCast(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation,
                           const glm::vec3& direction, float maxDistance, BodyHit& outHit, unsigned int layers,
                           SceneObjectHandle ignored) const
{
    PhysicsWorld::Hit hit;
    if (!IsFinite(halfExtents) ||
        !CastInWorld(*physicsWorld, 2, center, halfExtents, rotation, direction, maxDistance, layers,
                     BodyOf(ignored), hit) ||
        !NameBody(hit.body, hit.owner, outHit.object, outHit.tile))
    {
        return false;
    }
    outHit.distance = hit.distance;
    outHit.point = hit.point;
    outHit.normal = hit.normal;
    return true;
}

int SceneService::OverlapSphere(const glm::vec3& center, float radius, std::vector<BodyHit>& outHits,
                                unsigned int layers, SceneObjectHandle ignored) const
{
    outHits.clear();
    if (!IsFinite(center) || !std::isfinite(radius))
    {
        return 0;
    }
    std::vector<PhysicsWorld::Hit> hits;
    physicsWorld->OverlapSphere(center, radius, layers, BodyOf(ignored), hits);
    for (const PhysicsWorld::Hit& hit : hits)
    {
        BodyHit named;
        if (NameBody(hit.body, hit.owner, named.object, named.tile))
        {
            outHits.push_back(named);
        }
    }
    return static_cast<int>(outHits.size());
}

int SceneService::OverlapBox(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation,
                             std::vector<BodyHit>& outHits, unsigned int layers, SceneObjectHandle ignored) const
{
    outHits.clear();
    if (!IsFinite(center) || !IsFinite(halfExtents))
    {
        return 0;
    }
    std::vector<PhysicsWorld::Hit> hits;
    physicsWorld->OverlapBox(center, halfExtents, rotation, layers, BodyOf(ignored), hits);
    for (const PhysicsWorld::Hit& hit : hits)
    {
        BodyHit named;
        if (NameBody(hit.body, hit.owner, named.object, named.tile))
        {
            outHits.push_back(named);
        }
    }
    return static_cast<int>(outHits.size());
}

const std::vector<BodyTouch>& SceneService::TouchesBegun()
{
    if (areTouchesFound)
    {
        return touchesBegun;
    }
    areTouchesFound = true;
    touchesBegun.clear();
    for (const BegunTouch& begun : begunTouches)
    {
        SceneObjectHandle first;
        SceneObjectHandle second;
        GroundTileHandle firstTile;
        GroundTileHandle secondTile;
        if (!NameBody(begun.firstBody, begun.firstOwner, first, firstTile) ||
            !NameBody(begun.secondBody, begun.secondOwner, second, secondTile))
        {
            continue;
        }
        BodyTouch touch;
        touch.point = begun.point;
        touch.speed = begun.speed;
        touch.isTrigger = begun.isTrigger;
        if (!firstTile.IsNull())
        {
            // The object first, the tile it met second: the normal turned
            // to run from the one to the other still.
            touch.first = second;
            touch.tile = firstTile;
            touch.normal = -begun.normal;
        }
        else
        {
            touch.first = first;
            touch.second = second;
            touch.tile = secondTile;
            touch.normal = begun.normal;
        }
        touchesBegun.push_back(touch);
    }
    return touchesBegun;
}
