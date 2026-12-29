#pragma once

// What a behaviour sees of the engine, and all it sees.
//
// A behaviour is a C++ file in a project's src/behaviours/, compiled into the
// project's own module with the rest of its game and registered there by name
// (GHOST_BEHAVIOUR, every-project-native.md D6); an object's Behaviour
// component names it. It includes THIS header and nothing of the engine's, so
// the header
// includes only the standard library and shares no layout with the engine's
// components (Components.h): the runtime copies an entity's components INTO the
// value types below before each call and copies back what a behaviour may
// write, checking it on the way out. A component can change without this
// header changing, and a behaviour reaches only its own entity. The build
// compiles this header on its own (the ghost-behaviour-sdk-check target), so an
// engine include cannot creep in unnoticed.
//
// The engine's functions — Input (keys and the pointer), Scene (rays, turns,
// what the pointer is over) and Camera (the Game view's) — are reached through a table of
// function pointers the engine hands the module before it creates anything
// (ModuleBehaviours::host), not through engine symbols.
//
// A module is compiled against the copy of this header in the editor's bundle,
// so the number below is the contract between the two sides: the module hands
// over the one it was built with, the engine refuses any other, and it is part
// of what a built module is cached under. Bump it whenever anything below
// changes shape.
#define GHOST_BEHAVIOUR_ABI_VERSION 13

// Keeps a symbol to the module that defines it. A module's behaviour registry
// and its host table must be its own: a rebuilt module is loaded beside the one
// it replaces, and each keeps its list. On macOS dyld merges same-named weak
// definitions across every image it loads, so they are marked hidden. A Windows
// DLL exports nothing it is not told to and an inline function's static local
// is one per image already, so there the mark is empty (windows-port.md D2).
#if defined(_WIN32)
#define GHOST_BEHAVIOUR_HIDDEN
#else
#define GHOST_BEHAVIOUR_HIDDEN __attribute__((visibility("hidden")))
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

namespace ghost
{
    // A point or a direction in the world, in metres. +Y is up.
    struct Vector3
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    // How something is turned: a unit quaternion, no turn by default. It is one
    // thing, not four numbers — change one component alone and it is a
    // different rotation, and not a unit one — so build it whole, with
    // Scene::RotationAboutAxis or Scene::RotationFromEuler. The runtime
    // normalises whatever a behaviour writes back.
    struct Rotation
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float w = 1.0f;
    };

    // Where the entity is, how it is turned and how big it is. The scale is a
    // HALF-EXTENT along the entity's own axes: scaleY 0.5 is one metre tall.
    struct Transform
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        Rotation rotation;
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float scaleZ = 1.0f;

        Vector3 Position() const
        {
            return Vector3{x, y, z};
        }
    };

    // What moves the entity, if it has a Rigidbody. Without isKinematic the
    // solver owns where the entity is and how it is turned: gravity, its
    // velocity (metres per second) and its angular velocity (radians per
    // second about the world's axes) move and turn it, and what it touches
    // pushes it. Move such a body with a force, an impulse or its velocity; a
    // Transform written to it is a teleport. With isKinematic the behaviour
    // owns it: nothing pushes it, and where its Transform is written, or
    // MovePosition and MoveRotation send it, it arrives over the step, pushing
    // what it meets and carrying what stands on it. The mass must stay above
    // zero.
    struct Rigidbody
    {
        float velocityX = 0.0f;
        float velocityY = 0.0f;
        float velocityZ = 0.0f;
        float angularVelocityX = 0.0f;
        float angularVelocityY = 0.0f;
        float angularVelocityZ = 0.0f;
        float mass = 1.0f;
        bool isKinematic = false;
        bool useGravity = true;

        // A push held for this step: newtons, at the centre of mass. Called
        // every step it is a steady thrust; the heavier the body the less it
        // does.
        void AddForce(const Vector3& force)
        {
            pendingForce.x += force.x;
            pendingForce.y += force.y;
            pendingForce.z += force.z;
        }

        // A kick, all at once: the velocity changes by impulse over mass. A
        // jump is AddImpulse({0, mass * speed, 0}).
        void AddImpulse(const Vector3& impulse)
        {
            pendingImpulse.x += impulse.x;
            pendingImpulse.y += impulse.y;
            pendingImpulse.z += impulse.z;
        }

        // A twist held for this step, newton metres about the world's axes.
        void AddTorque(const Vector3& torque)
        {
            pendingTorque.x += torque.x;
            pendingTorque.y += torque.y;
            pendingTorque.z += torque.z;
        }

        // Where in the WORLD the entity is to be, and how turned, after this
        // step: the way to move a kinematic body (a platform, a door, a
        // paddle). For a body that is not kinematic it is a teleport.
        void MovePosition(const Vector3& position)
        {
            pendingPosition = position;
            hasPendingPosition = true;
        }

        void MoveRotation(const Rotation& rotation)
        {
            pendingRotation = rotation;
            hasPendingRotation = true;
        }

        // What the calls above collected, taken by the engine when the
        // callback returns. Not for a behaviour to read or write.
        Vector3 pendingForce;
        Vector3 pendingImpulse;
        Vector3 pendingTorque;
        Vector3 pendingPosition;
        Rotation pendingRotation;
        bool hasPendingPosition = false;
        bool hasPendingRotation = false;
    };

    // What the entity collides as, if it has a Collider.
    struct Collider
    {
        // How much two surfaces grip, 0 (ice) upward; a touch takes the
        // geometric mean of its two.
        float friction = 0.5f;
        // How much of its speed into a surface a body keeps coming off it, 0
        // to 1; a touch takes the larger of its two.
        float restitution = 0.0f;
    };

    // The entity as a character that walks, if it has a CharacterController:
    // a capsule that slides along walls, climbs slopes and steps and stands on
    // what is under it. Each step, write the velocity it is to move by across
    // the ground into velocityX and velocityZ (metres per second, the
    // world's axes); it stops when they are 0. velocityY is the engine's:
    // gravity while it falls, nothing while it stands. To jump, set
    // velocityY to the take-off speed while isGrounded. Its turn is its
    // Transform's rotation, written as ever.
    struct CharacterController
    {
        float velocityX = 0.0f;
        float velocityY = 0.0f;
        float velocityZ = 0.0f;
        // Whether it stood on something after the last step, and the
        // direction out of that ground. Read only.
        bool isGrounded = false;
        Vector3 groundNormal;
    };

    // The entity as a vehicle, if it has a Vehicle: each step, write what its
    // driver asks. It drives along the entity's own -Z.
    struct Vehicle
    {
        // -1 (reverse) to 1 (ahead); -1 (left) to 1 (right); 0 to 1.
        float throttle = 0.0f;
        float steering = 0.0f;
        float brake = 0.0f;
        bool handbrake = false;
        // How fast it goes ahead, metres per second; below 0 backwards. Read
        // only.
        float speed = 0.0f;
    };

    // A touch between this entity and another, as a behaviour is told of it.
    struct Collision
    {
        // The other entity's name.
        std::string otherName;
        // Where in the world they met, and the direction out of the other
        // entity's surface there, towards this one: as the touch began.
        Vector3 point;
        Vector3 normal;
        // How fast they were closing along that normal as the touch began,
        // metres per second: a landing's loudness.
        float speed = 0.0f;
    };

    // How the entity looks, if it has a MeshRenderer, as far as a behaviour may
    // change it: its colour, as "#RRGGBB". One that does not parse is refused
    // and the old colour kept.
    struct MeshRenderer
    {
        std::string color = "#FFFFFF";
    };

    // A flat shape or image the entity shows, if it has a SpriteRenderer, as
    // far as a behaviour may change it: its colour, "#RRGGBB", refused and kept
    // as it was when it does not parse. A button lights up through this.
    struct SpriteRenderer
    {
        std::string color = "#FFFFFF";
    };

    // The line of text the entity shows, if it has a TextRenderer: its words
    // (UTF-8) and their colour, "#RRGGBB" as above. A score is written here.
    struct TextRenderer
    {
        std::string text;
        std::string color = "#FFFFFF";
    };

    // A joint of the entity's rigged mesh held on a point in the world
    // (inverse-kinematics.md D3): `joint` (a hand, "RightHand") put at
    // `target` by turning the two joints above it (its parent and
    // grandparent, an elbow and a shoulder, or `middleJoint` and `rootJoint`
    // when named) after the clip; the middle one bends toward `pole` when
    // hasPole, and as the clip bent it when not; the joint is turned to
    // `rotation` in the world when hasRotation, and as the clip turned it when
    // not. Out of reach, the arm points straight at the target. weight mixes
    // the clip's pose (0) with the reach's (1).
    struct JointReach
    {
        std::string joint;
        Vector3 target;
        bool hasRotation = false;
        Rotation rotation;
        bool hasPole = false;
        Vector3 pole;
        float weight = 1.0f;
        std::string middleJoint;
        std::string rootJoint;
    };

    // A joint of the entity's rigged mesh written over its clip: its turn in
    // its parent's space when hasRotation, in place of the clip's or, with
    // isAdded, after it (turned by `rotation` from where the clip has it, about
    // its own axes: a finger curled), and its scale when hasScale, in place of
    // the clip's (0 gathers what hangs from it to its point: a head hidden);
    // its tint (linear) when hasTint colours what the joint itself carries.
    // weight mixes the clip's (0) with the write's (1).
    struct JointWrite
    {
        std::string joint;
        bool hasRotation = false;
        Rotation rotation;
        bool isAdded = false;
        bool hasScale = false;
        Vector3 scale = Vector3{1.0f, 1.0f, 1.0f};
        bool hasTint = false;
        Vector3 tint = Vector3{1.0f, 1.0f, 1.0f};
        float weight = 1.0f;
    };

    // The clip the entity plays, if it has an Animator and its MeshRenderer
    // draws a rigged .glb or .gltf (skeletal-animation.md D4). Write another
    // clip and the entity crosses to it from its start over fadeSeconds (0
    // cuts to it); a name its mesh has no clip by is refused and the old one
    // kept. An empty clip is the mesh's rest pose. Set restart to play the
    // clip from its start again though its name is the same — a wave once
    // more; it reads false again at the next call. speed is how fast it plays
    // (1 as made, below 0 backwards), loop whether it starts again at its end
    // or holds its last frame. time (seconds into the clip), length and
    // isFinished (a clip that does not loop, at its end) are as the call
    // began, and only read.
    //
    // reaches and writes are the joints the entity holds on points and writes
    // over its clip (inverse-kinematics.md), as the call began, in the order
    // they were set; what the call leaves in them is what the entity holds
    // from then on, every frame, until changed: one added is held, one taken
    // out is let go, one changed is changed, a joint named twice keeps the
    // later. The writes come first, then the reaches in their order. One the
    // rig cannot take (no such joint, a number that is not one) is refused
    // and left out.
    struct Animator
    {
        std::string clip;
        float speed = 1.0f;
        bool loop = true;
        float fadeSeconds = 0.2f;
        bool restart = false;
        float time = 0.0f;
        float length = 0.0f;
        bool isFinished = false;
        std::vector<JointReach> reaches;
        std::vector<JointWrite> writes;
    };

    // The entity a behaviour belongs to, for the length of one call. It is a
    // copy: what a behaviour writes into it lands on the entity when the call
    // returns. Never keep it, or a pointer into it, past the call.
    //
    // Every entity has a Transform. The other components are pointers, null
    // for one the entity does not have — as Unity's GetComponent answers —
    // so test one before using it: `if (entity.rigidbody != nullptr)`. Using a
    // null one crashes the editor. What they point at is a copy made for the
    // call, like `transform`, and the pointers themselves cannot be changed.
    //
    // `transform` is the entity's own: in its parent's space when its
    // Transform names a parent (Unity's localPosition, localRotation and
    // localScale), so a wheel turns on its car whichever way the car faces, and
    // the world's for an entity with none. `world` is where that puts it in the
    // world, as the call began, for reading: it is not written back.
    struct Entity
    {
        const std::string& name;
        Transform transform;
        Rigidbody* const rigidbody;
        Collider* const collider;
        MeshRenderer* const meshRenderer;
        SpriteRenderer* const spriteRenderer;
        TextRenderer* const textRenderer;
        Animator* const animator;
        CharacterController* const character;
        Vehicle* const vehicle;
        const Transform world;
    };

    // What an AI-written behaviour derives from. Its members are the entity's
    // persistent state: made when the scene is built, kept between calls, and
    // made afresh when the scene is built again (Stop puts a run back that way).
    class Behaviour
    {
    public:
        virtual ~Behaviour() = default;

        // Once per physics step while the game is playing, before the step:
        // a velocity set here is integrated in the same step. deltaTime is that
        // fixed step, in seconds.
        virtual void Update(Entity& entity, float deltaTime)
        {
        }

        // Once when this entity BEGINS touching another: a landing, a hit.
        // Both need a Collider and at least one a Rigidbody; a wall is told of
        // the ball as the ball is of the wall.
        virtual void OnCollisionEnter(Entity& entity, const Collision& collision)
        {
        }

        // Every step two entities go on touching after the one they began in,
        // two bodies at rest on each other included. Define it only when it is
        // needed: it is called for every touch of the entity, every step.
        virtual void OnCollisionStay(Entity& entity, const Collision& collision)
        {
        }

        // Once when they part.
        virtual void OnCollisionExit(Entity& entity, const Collision& collision)
        {
        }

        // A trigger is a Collider with "isTrigger": true, which bodies pass
        // through. Once when this entity and another begin to overlap, one of
        // them a trigger, and once when they stop, with the other's name:
        // both are told, the trigger and what entered it. One of the two
        // needs a Rigidbody.
        virtual void OnTriggerEnter(Entity& entity, const std::string& otherName)
        {
        }

        virtual void OnTriggerExit(Entity& entity, const std::string& otherName)
        {
        }
    };

    // The keys a behaviour can read. The values are the engine's key codes.
    enum class Key : int
    {
        Space = 32,
        Digit0 = 48,
        Digit1 = 49,
        Digit2 = 50,
        Digit3 = 51,
        Digit4 = 52,
        Digit5 = 53,
        Digit6 = 54,
        Digit7 = 55,
        Digit8 = 56,
        Digit9 = 57,
        A = 65,
        B = 66,
        C = 67,
        D = 68,
        E = 69,
        F = 70,
        G = 71,
        H = 72,
        I = 73,
        J = 74,
        K = 75,
        L = 76,
        M = 77,
        N = 78,
        O = 79,
        P = 80,
        Q = 81,
        R = 82,
        S = 83,
        T = 84,
        U = 85,
        V = 86,
        W = 87,
        X = 88,
        Y = 89,
        Z = 90,
        Enter = 257,
        Right = 262,
        Left = 263,
        Down = 264,
        Up = 265,
        LeftShift = 340
    };

    // A pair of keys read as one number: Horizontal is +1 for Right or D and -1
    // for Left or A; Vertical is +1 for Up or W and -1 for Down or S.
    enum class Axis
    {
        Horizontal,
        Vertical
    };

    // What a ray or a cast met: the entity's name, how far along, where on
    // its surface, and the direction out of that surface there.
    struct RayHit
    {
        std::string name;
        float distance = 0.0f;
        Vector3 point;
        Vector3 normal;
    };

    // Every layer of the scene's "physics": what a question asks of when it
    // names none.
    const unsigned int AllLayers = 0xffffffffu;

    // The engine's side of the table, filled in by the runtime. Plain function
    // pointers and plain types, because this is the one place the two sides of
    // the module boundary meet.
    struct HostApi
    {
        bool (*isKeyDown)(int keyCode);
        bool (*wasKeyPressed)(int keyCode);
        bool (*wasKeyReleased)(int keyCode);
        bool (*raycast)(const Vector3& origin, const Vector3& direction, float maxDistance, unsigned int layers,
                        RayHit& outHit);
        bool (*sphereCast)(const Vector3& origin, float radius, const Vector3& direction, float maxDistance,
                           unsigned int layers, RayHit& outHit);
        bool (*boxCast)(const Vector3& center, const Vector3& halfExtents, const Rotation& rotation,
                        const Vector3& direction, float maxDistance, unsigned int layers, RayHit& outHit);
        int (*overlapSphere)(const Vector3& center, float radius, unsigned int layers,
                             std::vector<std::string>& outNames);
        int (*overlapBox)(const Vector3& center, const Vector3& halfExtents, const Rotation& rotation,
                          unsigned int layers, std::vector<std::string>& outNames);
        unsigned int (*layerMask)(const std::string& layerName);
        Rotation (*rotationAboutAxis)(const Vector3& axis, float degrees);
        Rotation (*rotationFromEuler)(float xDegrees, float yDegrees, float zDegrees);
        float (*pointerX)();
        float (*pointerY)();
        bool (*isPointerDown)();
        bool (*wasPointerPressed)();
        bool (*wasPointerReleased)();
        bool (*pointerOver)(std::string& outName);
        bool (*cameraTransform)(Transform& outTransform);
        bool (*jointTransform)(const std::string& objectName, const std::string& joint, Transform& outTransform);
    };

    namespace detail
    {
        // Set once, before any behaviour is made. Defined once per module, by
        // the macro that makes the module a game (GHOST_SCENE_GAME_MODULE).
        // Hidden, so a module's behaviours reach their own module's and never
        // another's.
        extern GHOST_BEHAVIOUR_HIDDEN const HostApi* host;

        // Which of Behaviour's callbacks a behaviour defines, as the module
        // reports them (GhostBehaviourCallbacks), so the engine calls — and
        // logs — only those.
        const int UpdateCallback = 1;
        const int CollisionEnterCallback = 2;
        const int CollisionStayCallback = 4;
        const int CollisionExitCallback = 8;
        const int TriggerEnterCallback = 16;
        const int TriggerExitCallback = 32;

        // Read off the type: `&BehaviourType::Update` names ghost::Behaviour's
        // own member unless BehaviourType declares one of its own.
        template <typename BehaviourType>
        int CallbacksOf()
        {
            int callbacks = 0;
            if (!std::is_same<decltype(&BehaviourType::Update), void (Behaviour::*)(Entity&, float)>::value)
            {
                callbacks |= UpdateCallback;
            }
            if (!std::is_same<decltype(&BehaviourType::OnCollisionEnter),
                              void (Behaviour::*)(Entity&, const Collision&)>::value)
            {
                callbacks |= CollisionEnterCallback;
            }
            if (!std::is_same<decltype(&BehaviourType::OnCollisionStay),
                              void (Behaviour::*)(Entity&, const Collision&)>::value)
            {
                callbacks |= CollisionStayCallback;
            }
            if (!std::is_same<decltype(&BehaviourType::OnCollisionExit),
                              void (Behaviour::*)(Entity&, const Collision&)>::value)
            {
                callbacks |= CollisionExitCallback;
            }
            if (!std::is_same<decltype(&BehaviourType::OnTriggerEnter),
                              void (Behaviour::*)(Entity&, const std::string&)>::value)
            {
                callbacks |= TriggerEnterCallback;
            }
            if (!std::is_same<decltype(&BehaviourType::OnTriggerExit),
                              void (Behaviour::*)(Entity&, const std::string&)>::value)
            {
                callbacks |= TriggerExitCallback;
            }
            return callbacks;
        }
    }

    namespace detail
    {
        // One behaviour a module carries, under the name an object's Behaviour
        // component gives it, with what makes, destroys and describes it — all
        // three the module's own, so an instance is made and deleted by the
        // code that knows its type.
        struct BehaviourRegistration
        {
            const char* name;
            Behaviour* (*create)();
            void (*destroy)(Behaviour* behaviour);
            int (*callbacks)();
            BehaviourRegistration* next;
        };

        // Every behaviour this module registered, newest first. Hidden: dyld
        // merges same-named weak definitions across every image it has loaded,
        // and a rebuilt module, loaded beside the one it replaces, must keep a
        // list of its own (a DLL's is its own already; see GHOST_BEHAVIOUR_HIDDEN).
        GHOST_BEHAVIOUR_HIDDEN inline BehaviourRegistration*& RegisteredBehaviours()
        {
            static BehaviourRegistration* first = nullptr;
            return first;
        }

        // Files a registration as the module loads (GHOST_BEHAVIOUR).
        struct BehaviourRegistrar
        {
            explicit BehaviourRegistrar(BehaviourRegistration& registration)
            {
                registration.next = RegisteredBehaviours();
                RegisteredBehaviours() = &registration;
            }
        };
    }

    // What a module hands the engine about its behaviours, once, as its game
    // is made: the header it was built against, its registrations, and where
    // the engine's table goes.
    struct ModuleBehaviours
    {
        int abiVersion = 0;
        const detail::BehaviourRegistration* first = nullptr;
        const HostApi** host = nullptr;
    };

    // The keyboard. Every read answers "not pressed" unless the game is being
    // played — the Game view up, Play on and no text field focused — so a
    // behaviour may ask every step.
    struct Input
    {
        // True while the key is held down.
        static bool IsDown(Key key)
        {
            return detail::host->isKeyDown(static_cast<int>(key));
        }

        // True only in the step the key went down: one tap is one Pressed.
        static bool Pressed(Key key)
        {
            return detail::host->wasKeyPressed(static_cast<int>(key));
        }

        // True only in the step the key came up.
        static bool Released(Key key)
        {
            return detail::host->wasKeyReleased(static_cast<int>(key));
        }

        // Where the pointer is on the Game view, as fractions of it: 0 at the
        // left edge to 1 at the right, 0 at the top to 1 at the bottom. -1 for
        // both when the pointer is off the view, or the game is not being
        // played.
        static float PointerX()
        {
            return detail::host->pointerX();
        }

        static float PointerY()
        {
            return detail::host->pointerY();
        }

        // The left button, as the keys answer: held, gone down this step, come
        // up this step. Each is false while the pointer is off the Game view,
        // so a click on the editor around it is no click of the game's.
        static bool PointerDown()
        {
            return detail::host->isPointerDown();
        }

        static bool PointerPressed()
        {
            return detail::host->wasPointerPressed();
        }

        static bool PointerReleased()
        {
            return detail::host->wasPointerReleased();
        }

        // -1, 0 or +1 from the pair of keys the axis names.
        static float Axis(ghost::Axis axis)
        {
            Key positiveKey = (axis == ghost::Axis::Horizontal) ? Key::Right : Key::Up;
            Key positiveLetter = (axis == ghost::Axis::Horizontal) ? Key::D : Key::W;
            Key negativeKey = (axis == ghost::Axis::Horizontal) ? Key::Left : Key::Down;
            Key negativeLetter = (axis == ghost::Axis::Horizontal) ? Key::A : Key::S;

            float value = 0.0f;
            if (IsDown(positiveKey) || IsDown(positiveLetter))
            {
                value += 1.0f;
            }
            if (IsDown(negativeKey) || IsDown(negativeLetter))
            {
                value -= 1.0f;
            }
            return value;
        }
    };

    // Questions a behaviour may ask of the world.
    struct Scene
    {
        // The first entity with a Collider a ray from origin along direction
        // meets within maxDistance, never the entity whose behaviour asks. What
        // is only drawn is not met. A collider is met as the shape it is: the
        // box, the ball or the capsule, turned as its entity is. `layers` is a
        // mask of the scene's "physics" layers (Layer below); every layer when
        // left out. False when it meets nothing, or the direction has no
        // length. Bodies are where the last step left them.
        static bool Raycast(const Vector3& origin, const Vector3& direction, float maxDistance, RayHit& outHit,
                            unsigned int layers = AllLayers)
        {
            return detail::host->raycast(origin, direction, maxDistance, layers, outHit);
        }

        // The same, however far.
        static bool Raycast(const Vector3& origin, const Vector3& direction, RayHit& outHit)
        {
            return Raycast(origin, direction, std::numeric_limits<float>::infinity(), outHit);
        }

        // A ball of `radius`, or a box, swept from where it is along
        // direction: the first entity it touches, how far its centre had
        // travelled, and where they touch. Wide enough to find the ground
        // under a character whose feet a thin ray would slip past the edge of.
        static bool SphereCast(const Vector3& origin, float radius, const Vector3& direction, float maxDistance,
                               RayHit& outHit, unsigned int layers = AllLayers)
        {
            return detail::host->sphereCast(origin, radius, direction, maxDistance, layers, outHit);
        }

        static bool BoxCast(const Vector3& center, const Vector3& halfExtents, const Rotation& rotation,
                            const Vector3& direction, float maxDistance, RayHit& outHit,
                            unsigned int layers = AllLayers)
        {
            return detail::host->boxCast(center, halfExtents, rotation, direction, maxDistance, layers, outHit);
        }

        // Every entity with a Collider a ball, or a box, overlaps, the asking
        // entity left out: their names into outNames, and how many. What an
        // explosion reaches, what stands in a doorway.
        static int OverlapSphere(const Vector3& center, float radius, std::vector<std::string>& outNames,
                                 unsigned int layers = AllLayers)
        {
            return detail::host->overlapSphere(center, radius, layers, outNames);
        }

        static int OverlapBox(const Vector3& center, const Vector3& halfExtents, const Rotation& rotation,
                              std::vector<std::string>& outNames, unsigned int layers = AllLayers)
        {
            return detail::host->overlapBox(center, halfExtents, rotation, layers, outNames);
        }

        // The mask of one of the scene's "physics" layers, by its name
        // ("Default" is always one); masks are joined with |. 0 for a name the
        // scene has not.
        static unsigned int Layer(const std::string& layerName)
        {
            return detail::host->layerMask(layerName);
        }

        // The first entity with a Collider under the pointer, looking through
        // the Game view's camera — the asking entity INCLUDED, so a button asks
        // whether the pointer is over itself:
        //
        //     std::string over;
        //     if (Input::PointerPressed() && Scene::PointerOver(over) && over == entity.name) { ... }
        //
        // Colliders are met as Raycast meets them. False when the pointer is
        // off the view, there is no camera, or the game is not being played.
        static bool PointerOver(std::string& outName)
        {
            return detail::host->pointerOver(outName);
        }

        // Where a joint of an object's rigged mesh is in the world now: any
        // node of its rig, by the name its file gives it ("RightHand"), its
        // position, its turn, and its scale times the object's — what a prop
        // held in that hand is put at, step by step. An object with no
        // Animator answers its mesh's rest pose. False for no object by that
        // name, a mesh with no rig, or no joint by that name.
        static bool JointTransform(const std::string& objectName, const std::string& joint, Transform& outTransform)
        {
            return detail::host->jointTransform(objectName, joint, outTransform);
        }

        // A turn of that many degrees about an axis, counter-clockwise looking
        // back down it from its positive end. An axis of no length is no turn.
        static Rotation RotationAboutAxis(const Vector3& axis, float degrees)
        {
            return detail::host->rotationAboutAxis(axis, degrees);
        }

        // Turns in degrees about Z, then X, then Y, each about the world's
        // axes: y is a heading, x a pitch, z a roll.
        static Rotation RotationFromEuler(float xDegrees, float yDegrees, float zDegrees)
        {
            return detail::host->rotationFromEuler(xDegrees, yDegrees, zDegrees);
        }
    };
}

namespace ghost
{
    // The camera the Game view is drawn through: the first object in the scene
    // with a Camera component.
    struct Camera
    {
        // Where it stands, how it is turned and its scale. It looks down its
        // own -Z with its own +Y up, so something meant to stay in front of
        // it — a score, a button — is placed along that. False when the scene
        // has no camera.
        static bool Transform(ghost::Transform& outTransform)
        {
            return detail::host->cameraTransform(outTransform);
        }
    };
}

// Registers a behaviour under a name: `struct Spinner : ghost::Behaviour {...};`
// then `GHOST_BEHAVIOUR(Spinner)`, and an object whose Behaviour component
// names "Spinner" gets an instance of it. GHOST_BEHAVIOUR_AS files a type under
// a name of its own, for a type whose name is not one (`Spinner::Behaviour`).
// Once per behaviour, at namespace scope, in any file of the module.
#define GHOST_BEHAVIOUR_AS(Name, Type) \
    namespace \
    { \
        ghost::Behaviour* GhostCreateBehaviour_##Name() \
        { \
            return new Type(); \
        } \
        void GhostDestroyBehaviour_##Name(ghost::Behaviour* behaviour) \
        { \
            delete behaviour; \
        } \
        ghost::detail::BehaviourRegistration ghostBehaviourRegistration_##Name = { \
            #Name, &GhostCreateBehaviour_##Name, &GhostDestroyBehaviour_##Name, \
            &ghost::detail::CallbacksOf<Type>, nullptr}; \
        ghost::detail::BehaviourRegistrar ghostBehaviourRegistrar_##Name(ghostBehaviourRegistration_##Name); \
    }

#define GHOST_BEHAVIOUR(Type) GHOST_BEHAVIOUR_AS(Type, Type)

// The table a module hands the engine (ghost::ModuleBehaviours), and the one
// definition of the engine's table pointer it needs. Expanded once per module,
// by the macro that makes it a game.
#define GHOST_BEHAVIOUR_HOST_DEFINITION const ghost::HostApi* ghost::detail::host = nullptr;
#define GHOST_MODULE_BEHAVIOURS \
    ghost::ModuleBehaviours{GHOST_BEHAVIOUR_ABI_VERSION, ghost::detail::RegisteredBehaviours(), &ghost::detail::host}
