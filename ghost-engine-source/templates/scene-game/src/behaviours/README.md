One behaviour per file. A behaviour is a `struct` deriving from `ghost::Behaviour`
(`#include "Behaviour/GhostBehaviour.h"`), registered under its name with
`GHOST_BEHAVIOUR(Name)`; an object runs it when its Behaviour component in
scene.json names it: `{"type": "Behaviour", "name": "Name"}`.

What a behaviour reads and writes is all in `Behaviour/GhostBehaviour.h`: its own
entity (`entity.transform`, in its parent's space when its Transform names a
`"parent"`, and `entity.world`, where that puts it, read only; and
`entity.rigidbody`, `collider`, `meshRenderer`,
`spriteRenderer`, `textRenderer`, `animator`, each null when the object lacks it;
`entity.animator->clip` written crosses to another clip of a rigged mesh,
`entity.animator->reaches` holds a joint (a hand) on a point in the world and
`entity.animator->writes` writes a joint's turn and scale over the clip, and
`ghost::Scene::JointTransform(object, joint, transform)` reads where a joint of
any object's rigged mesh is), the keys
(`ghost::Input::IsDown`, `Pressed`, `Released`, `Axis`), the pointer on the Game
view (`ghost::Input::PointerX`, `PointerY`, `PointerDown`, `PointerPressed`,
`PointerReleased`, and `ghost::Scene::PointerOver(name)`, the first object with a
Collider under it), rays (`ghost::Scene::Raycast`) and the Game view's camera
(`ghost::Camera::Transform`). Input and the pointer answer only while the game is
being played in the Game view. A button is an object with a SpriteRenderer, a
TextRenderer, a Collider and a behaviour that asks:

    std::string over;
    if (ghost::Input::PointerPressed() && ghost::Scene::PointerOver(over) && over == entity.name)
    {
        // clicked
    }
