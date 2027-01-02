#include "Contexts/Game/SceneGame.h"

#include "Contexts/Contexts.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/GroundLayerLookFields.h"
#include "Contexts/Game/ParticleMotionFields.h"
#include "Contexts/Game/VeilLookFields.h"
#include "Contexts/Game/Heightfield.h"
#include "Contexts/Game/SceneParser.h"
#include "Contexts/Game/ScenePicking.h"
#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Game/SceneService.h"
#include "Contexts/Game/SceneSpec.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/HexColor.h"
#include "Infrastructure/SaveFiles.h"
#include "Text/TextLayout.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <unordered_set>

namespace
{
    const std::string kMeshRendererType = "MeshRenderer";
    const std::string kColliderType = "Collider";
    const std::string kRigidbodyType = "Rigidbody";
    const std::string kJointType = "Joint";
    const std::string kCharacterControllerType = "CharacterController";
    const std::string kVehicleType = "Vehicle";
    const std::string kWheelType = "Wheel";
    const std::string kCameraType = "Camera";
    const std::string kLightType = "Light";
    const std::string kDecalType = "Decal";
    const std::string kSpriteRendererType = "SpriteRenderer";
    const std::string kTextRendererType = "TextRenderer";
    const std::string kParticleSystemType = "ParticleSystem";
    const std::string kAnimatorType = "Animator";
    const std::string kGroundLayerType = "GroundLayer";
    const std::string kBehaviourType = "Behaviour";

    // How fast an Animator may play, either way: past a hundred times as made
    // a clip is a blur, and a typo of a zero too many is caught.
    constexpr float kMostClipSpeed = 100.0f;

    // The narrowest and widest lens the inspector takes, in degrees: past
    // either end the projection stops being a picture.
    constexpr float kMinimumFieldOfView = 1.0f;
    constexpr float kMaximumFieldOfView = 179.0f;

    // How often a texture may repeat across a mesh: a hair above none, since
    // none would be one texel over the whole mesh, up to more than a texel
    // per micrometre of any scene this engine draws.
    constexpr float kMinimumTiling = 0.001f;
    constexpr float kMaximumTiling = 100000.0f;

    ComponentField NumberField(const std::string& name, float value)
    {
        ComponentField field;
        field.name = name;
        field.kind = ComponentField::Kind::Number;
        field.number = value;
        return field;
    }

    ComponentField TextField(const std::string& name, const std::string& value)
    {
        ComponentField field;
        field.name = name;
        field.kind = ComponentField::Kind::Text;
        field.text = value;
        return field;
    }

    // A colour, "#RRGGBB" or "" for none, which the editor shows as a swatch.
    ComponentField ColorField(const std::string& name, const std::string& hex)
    {
        ComponentField field;
        field.name = name;
        field.kind = ComponentField::Kind::Color;
        field.text = hex;
        return field;
    }

    ComponentField ToggleField(const std::string& name, bool value)
    {
        ComponentField field;
        field.name = name;
        field.kind = ComponentField::Kind::Toggle;
        field.toggle = value;
        return field;
    }

    // A GroundLayer's colour as its row shows it: "#rrggbb", rounded to bytes
    // where it is not one, and none (empty) where a channel is below 0, as a
    // wet colour that is not set is.
    std::string GroundLayerColorText(const glm::vec3& color)
    {
        if (color.r < 0.0f || color.g < 0.0f || color.b < 0.0f)
        {
            return "";
        }
        glm::vec3 shown = glm::clamp(color, glm::vec3(0.0f), glm::vec3(1.0f));
        return HexColor::Format(Vector4(shown.r, shown.g, shown.b, 1.0f));
    }

    // A GroundLayer's rows (ground-layer-component.md D9): every field of its
    // look, in the group the Inspector folds it in.
    void AppendGroundLayerFields(const GroundLayerLook& look, std::vector<ComponentField>& outFields)
    {
        for (const GroundLayerLookField& lookField : GroundLayerLookFields::All())
        {
            ComponentField field;
            if (lookField.kind == GroundLayerLookField::Kind::Number)
            {
                field = NumberField(lookField.name, look.*(lookField.number));
            }
            else if (lookField.kind == GroundLayerLookField::Kind::Toggle)
            {
                field = ToggleField(lookField.name, look.*(lookField.toggle));
            }
            else
            {
                field = ColorField(lookField.name, GroundLayerColorText(look.*(lookField.color)));
            }
            field.group = lookField.group;
            field.least = lookField.least;
            field.most = lookField.most;
            field.isAboveLeast = lookField.isAboveLeast;
            outFields.push_back(field);
        }
    }

    // A GroundLayer row onto its look: a number or a switch as it is; a
    // colour only where it is another than the one shown, so a colour that
    // is not bytes is not rounded by an edit of another row, and none ("")
    // the field's default. False for a colour that is no "#RRGGBB".
    bool TakeGroundLayerField(const ComponentField& field, GroundLayerLook& look)
    {
        const GroundLayerLookField* lookField = GroundLayerLookFields::Find(field.name);
        if (lookField == nullptr)
        {
            return false;
        }
        if (lookField->kind == GroundLayerLookField::Kind::Number)
        {
            if (!std::isfinite(field.number))
            {
                return false;
            }
            look.*(lookField->number) = field.number;
            return true;
        }
        if (lookField->kind == GroundLayerLookField::Kind::Toggle)
        {
            look.*(lookField->toggle) = field.toggle;
            return true;
        }
        glm::vec3& color = look.*(lookField->color);
        if (field.text == GroundLayerColorText(color))
        {
            return true;
        }
        if (field.text.empty())
        {
            color = GroundLayerLook().*(lookField->color);
            return true;
        }
        return GroundLayerLookFields::ParseHex(field.text, color);
    }

    // A motion's rows (sands-engine.md E116): every field of it, in the group
    // the Inspector folds it in.
    void AppendParticleMotionFields(const ParticleMotion& motion, std::vector<ComponentField>& outFields)
    {
        for (const ParticleMotionField& motionField : ParticleMotionFields::All())
        {
            ComponentField field;
            if (motionField.number != nullptr)
            {
                field = NumberField(motionField.name, motion.*(motionField.number));
            }
            else if (motionField.toggle != nullptr)
            {
                field = ToggleField(motionField.name, motion.*(motionField.toggle));
            }
            else
            {
                field = ColorField(motionField.name, GroundLayerColorText(motion.*(motionField.color)));
            }
            field.group = motionField.group;
            field.least = motionField.least;
            field.most = motionField.most;
            outFields.push_back(field);
        }
    }

    // A veil's rows, as a motion's.
    void AppendVeilLookFields(const VeilLook& look, std::vector<ComponentField>& outFields)
    {
        for (const VeilLookField& lookField : VeilLookFields::All())
        {
            ComponentField field = (lookField.number != nullptr)
                                       ? NumberField(lookField.name, look.*(lookField.number))
                                       : ColorField(lookField.name, GroundLayerColorText(look.*(lookField.color)));
            field.group = lookField.group;
            field.least = lookField.least;
            field.most = lookField.most;
            outFields.push_back(field);
        }
    }

    bool TakeVeilLookField(const ComponentField& field, VeilLook& look)
    {
        const VeilLookField* lookField = VeilLookFields::Find(field.name);
        if (lookField == nullptr)
        {
            return false;
        }
        if (lookField->number != nullptr)
        {
            if (!std::isfinite(field.number))
            {
                return false;
            }
            look.*(lookField->number) = std::clamp(field.number, lookField->least, lookField->most);
            return true;
        }
        return GroundLayerLookFields::ParseHex(field.text, look.*(lookField->color));
    }

    // A row onto a motion; false for one that is not its own or holds no value.
    bool TakeParticleMotionField(const ComponentField& field, ParticleMotion& motion)
    {
        const ParticleMotionField* motionField = ParticleMotionFields::Find(field.name);
        if (motionField == nullptr)
        {
            return false;
        }
        if (motionField->number != nullptr)
        {
            if (!std::isfinite(field.number))
            {
                return false;
            }
            motion.*(motionField->number) = std::clamp(field.number, motionField->least, motionField->most);
            return true;
        }
        if (motionField->toggle != nullptr)
        {
            motion.*(motionField->toggle) = field.toggle;
            return true;
        }
        return GroundLayerLookFields::ParseHex(field.text, motion.*(motionField->color));
    }

    // A Behaviour field as an inspector row, by what its JSON holds: a number,
    // a switch or a line of text the user can change, and anything else (a
    // list, an object, null) shown and not edited. A read-only row carries the
    // whole JSON, so an undo that puts the component back puts it back whole.
    ComponentField BehaviourFieldRow(const BehaviourField& behaviourField)
    {
        ComponentField field;
        field.name = behaviourField.name;
        nlohmann::json value = nlohmann::json::parse(behaviourField.valueJson, nullptr, false);
        if (value.is_number())
        {
            field.kind = ComponentField::Kind::Number;
            field.number = value.get<float>();
        }
        else if (value.is_boolean())
        {
            field.kind = ComponentField::Kind::Toggle;
            field.toggle = value.get<bool>();
        }
        else if (value.is_string())
        {
            field.kind = ComponentField::Kind::Text;
            field.text = value.get<std::string>();
        }
        else
        {
            field.kind = ComponentField::Kind::ReadOnly;
            field.text = behaviourField.valueJson;
        }
        return field;
    }

    // The JSON an inspector row hands back for a Behaviour field, or empty for
    // one that is not a value (a number that is not finite, a read-only row
    // whose text is not JSON). A whole number is written as one, so a field the
    // file gave as `2` does not come back as `2.0`.
    std::string BehaviourFieldValue(const ComponentField& field)
    {
        switch (field.kind)
        {
            case ComponentField::Kind::Number:
            {
                if (!std::isfinite(field.number))
                {
                    return "";
                }
                std::ostringstream text;
                if (std::floor(field.number) == field.number && std::fabs(field.number) < 1.0e7f)
                {
                    text << static_cast<long long>(field.number);
                }
                else
                {
                    text << std::setprecision(7) << field.number;
                }
                return text.str();
            }
            case ComponentField::Kind::Toggle:
            {
                return field.toggle ? "true" : "false";
            }
            case ComponentField::Kind::Text:
            case ComponentField::Kind::Choice:
            case ComponentField::Kind::Color:
            {
                // As SerializeSpec writes it: half a character is U+FFFD, not
                // an exception out of the inspector.
                return nlohmann::json(field.text).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            }
            case ComponentField::Kind::ReadOnly:
            {
                nlohmann::json value = nlohmann::json::parse(field.text, nullptr, false);
                return value.is_discarded() ? "" : value.dump();
            }
        }
        return "";
    }

    // "#RRGGBB", the '#' optional: what the renderer can read, so a colour typed
    // into the inspector is one that draws. The same test a behaviour's colour
    // write is held to.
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

    // A number an inspector field may hand over: anything finite, held to
    // [minimum, maximum]. False, and the old value kept, for one that is not.
    bool TakeNumber(const ComponentField& field, float minimum, float maximum, float& target)
    {
        if (!std::isfinite(field.number))
        {
            return false;
        }
        target = std::min(std::max(field.number, minimum), maximum);
        return true;
    }

    // A whole number from a number field, rounded; one past what an int
    // holds keeps the old value.
    bool TakeWholeNumber(const ComponentField& field, int& target)
    {
        if (!std::isfinite(field.number) || std::abs(field.number) > 1.0e9f)
        {
            return false;
        }
        target = static_cast<int>(std::lround(field.number));
        return true;
    }

    // The two layers a sprite or a text is drawn in (game-ui.md D3).
    ComponentField LayerField(const std::string& layer)
    {
        ComponentField field;
        field.name = "layer";
        field.kind = ComponentField::Kind::Choice;
        field.text = layer;
        field.choices = {"world", "ui"};
        return field;
    }

    // A sprite's fields beside its sprite, colour and opacity, those its
    // shape uses only, so a square's card does not list an arc's sweep.
    void AppendSpriteShapeFields(const SpriteRendererSpec& spriteRenderer, std::vector<ComponentField>& outFields)
    {
        bool isArc = spriteRenderer.sprite == "arc";
        bool isCircle = spriteRenderer.sprite == "circle";
        if (!isArc && !isCircle)
        {
            float shapeCorner = (spriteRenderer.sprite == "rounded") ? 0.5f : 0.0f;
            float corner = (spriteRenderer.cornerRadius >= 0.0f) ? spriteRenderer.cornerRadius : shapeCorner;
            outFields.push_back(NumberField("cornerRadius", corner));
        }
        if (isArc)
        {
            outFields.push_back(NumberField("startDegrees", spriteRenderer.startDegrees));
            outFields.push_back(NumberField("endDegrees", spriteRenderer.endDegrees));
            outFields.push_back(NumberField("thickness", spriteRenderer.thickness));
        }
        outFields.push_back(NumberField("outlineWidth", spriteRenderer.outlineWidth));
        outFields.push_back(ColorField("outlineColor", spriteRenderer.outlineColorHex));
        outFields.push_back(ToggleField("fill", spriteRenderer.fill));
        outFields.push_back(NumberField("softness", spriteRenderer.softness));
        outFields.push_back(NumberField("backdropBlur", spriteRenderer.backdropBlur));
        outFields.push_back(LayerField(spriteRenderer.layer));
        outFields.push_back(NumberField("order", static_cast<float>(spriteRenderer.order)));
    }

    // The box an entity occupies, turned as it is. Scale is a HALF-EXTENT along
    // the entity's own axes, the same reading the floor test in ScenePicking
    // uses, so the box is the one the renderer draws rather than one twice its
    // size.
    void EntityBox(const TransformComponent& transform, ObjectBounds& outBounds)
    {
        outBounds.center = glm::vec3(transform.x, transform.y, transform.z);
        outBounds.halfExtents = glm::vec3(std::abs(transform.scaleX), std::abs(transform.scaleY),
                                          std::abs(transform.scaleZ));
        outBounds.rotation = RotationMath::ToQuat(transform.rotation);
    }

    // The entity with this name, or entt::null, by SceneService's index
    // (sands-engine.md E5): an object's name is looked up for every object
    // /objects lists, so a search through every entity made it quadratic.
    entt::entity FindEntityByName(const SceneService& scene, const std::string& name)
    {
        return scene.FindEntity(name);
    }

    TransformComponent TransformComponentOf(const ObjectTransform& transform)
    {
        TransformComponent component;
        component.x = transform.position.x;
        component.y = transform.position.y;
        component.z = transform.position.z;
        component.rotation = RotationMath::Normalized(RotationMath::FromQuat(transform.rotation));
        component.scaleX = transform.scale.x;
        component.scaleY = transform.scale.y;
        component.scaleZ = transform.scale.z;
        return component;
    }

    ObjectTransform ObjectTransformOf(const TransformComponent& transform)
    {
        ObjectTransform object;
        object.position = glm::vec3(transform.x, transform.y, transform.z);
        object.rotation = RotationMath::ToQuat(transform.rotation);
        object.scale = glm::vec3(transform.scaleX, transform.scaleY, transform.scaleZ);
        return object;
    }

    // A MeshRenderer's rows, in its card or a mesh ParticleSystem's, whose
    // particles are opaque: its card has no row the particles do not read.
    void AppendMeshRendererFields(const MeshRendererSpec& meshRenderer, bool isParticles,
                                  std::vector<ComponentField>& outFields)
    {
        outFields.push_back(TextField("mesh", meshRenderer.mesh));
        outFields.push_back(ColorField("color", meshRenderer.colorHex));
        outFields.push_back(TextField("texture", meshRenderer.texture));
        outFields.push_back(NumberField("tilingX", meshRenderer.tilingX));
        outFields.push_back(NumberField("tilingY", meshRenderer.tilingY));
        outFields.push_back(ToggleField("stochastic", meshRenderer.stochastic));
        outFields.push_back(NumberField("uvOffsetX", meshRenderer.uvOffsetX));
        outFields.push_back(NumberField("uvOffsetY", meshRenderer.uvOffsetY));
        outFields.push_back(NumberField("roughness", meshRenderer.roughness));
        outFields.push_back(ColorField("emissive", meshRenderer.emissive));
        outFields.push_back(NumberField("emissiveIntensity", meshRenderer.emissiveIntensity));
        if (!isParticles)
        {
            outFields.push_back(NumberField("opacity", meshRenderer.opacity));
        }
        outFields.push_back(NumberField("metallic", meshRenderer.metallic));
        outFields.push_back(TextField("normalMap", meshRenderer.normalMap));
        outFields.push_back(NumberField("normalScale", meshRenderer.normalScale));
        outFields.push_back(TextField("metallicRoughnessMap", meshRenderer.metallicRoughnessMap));
        if (!isParticles)
        {
            outFields.push_back(NumberField("transmission", meshRenderer.transmission));
            outFields.push_back(NumberField("ior", meshRenderer.ior));
        }
        outFields.push_back(NumberField("coat", meshRenderer.coat));
        outFields.push_back(NumberField("coatRoughness", meshRenderer.coatRoughness));
        outFields.push_back(NumberField("sheen", meshRenderer.sheen));
        outFields.push_back(NumberField("sheenRoughness", meshRenderer.sheenRoughness));
        outFields.push_back(TextField("detail", meshRenderer.detail));
        outFields.push_back(NumberField("detailMillimetres", meshRenderer.detailMillimetres));
        outFields.push_back(NumberField("detailStrength", meshRenderer.detailStrength));
        // The lods as the scene file has them, shown and not edited, and
        // handed back whole, so an undo puts them back too.
        nlohmann::json lods = nlohmann::json::array();
        for (const MeshLod& lod : meshRenderer.lods)
        {
            lods.push_back({{"mesh", lod.mesh}, {"fromDistance", lod.fromDistance}});
        }
        ComponentField lodsField;
        lodsField.name = "lods";
        lodsField.kind = ComponentField::Kind::ReadOnly;
        lodsField.text = lods.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        outFields.push_back(lodsField);
        outFields.push_back(NumberField("drawDistance", meshRenderer.drawDistance));
        outFields.push_back(ToggleField("castsShadows", meshRenderer.castsShadows));
        outFields.push_back(ToggleField("showsInFeeds", meshRenderer.showsInFeeds));
        outFields.push_back(TextField("shadowMesh", meshRenderer.shadowMesh));
    }

    // One row of a MeshRenderer's handed back onto it: a value that is not
    // one the engine can use keeps the old one, as a behaviour's write does;
    // a row that is not a MeshRenderer's changes nothing.
    void TakeMeshRendererField(const ComponentField& field, MeshRendererSpec& meshRenderer)
    {
        if (field.name == "mesh" && !field.text.empty())
        {
            meshRenderer.mesh = field.text;
        }
        else if (field.name == "color" && IsReadableColor(field.text))
        {
            meshRenderer.colorHex = field.text;
        }
        else if (field.name == "texture")
        {
            meshRenderer.texture = field.text;
        }
        else if (field.name == "tilingX")
        {
            TakeNumber(field, kMinimumTiling, kMaximumTiling, meshRenderer.tilingX);
        }
        else if (field.name == "tilingY")
        {
            TakeNumber(field, kMinimumTiling, kMaximumTiling, meshRenderer.tilingY);
        }
        else if (field.name == "uvOffsetX")
        {
            TakeNumber(field, -kMaximumTiling, kMaximumTiling, meshRenderer.uvOffsetX);
        }
        else if (field.name == "uvOffsetY")
        {
            TakeNumber(field, -kMaximumTiling, kMaximumTiling, meshRenderer.uvOffsetY);
        }
        else if (field.name == "stochastic")
        {
            meshRenderer.stochastic = field.toggle;
        }
        else if (field.name == "roughness")
        {
            TakeNumber(field, 0.0f, 1.0f, meshRenderer.roughness);
        }
        else if (field.name == "emissive" && (field.text.empty() || IsReadableColor(field.text)))
        {
            meshRenderer.emissive = field.text;
        }
        else if (field.name == "emissiveIntensity")
        {
            // No ceiling, as a scene file has none: an edit of another
            // field writes the whole component back, and must not cut a
            // lamp down to a cap only the inspector knew.
            TakeNumber(field, 0.0f, std::numeric_limits<float>::max(), meshRenderer.emissiveIntensity);
        }
        else if (field.name == "opacity")
        {
            TakeNumber(field, 0.0f, 1.0f, meshRenderer.opacity);
        }
        else if (field.name == "metallic")
        {
            TakeNumber(field, 0.0f, 1.0f, meshRenderer.metallic);
        }
        else if (field.name == "normalMap")
        {
            meshRenderer.normalMap = field.text;
        }
        else if (field.name == "normalScale")
        {
            // No bound, as glTF's has none: a negative one turns the bumps
            // into dents.
            TakeNumber(field, std::numeric_limits<float>::lowest(), std::numeric_limits<float>::max(),
                       meshRenderer.normalScale);
        }
        else if (field.name == "metallicRoughnessMap")
        {
            meshRenderer.metallicRoughnessMap = field.text;
        }
        else if (field.name == "transmission")
        {
            TakeNumber(field, 0.0f, 1.0f, meshRenderer.transmission);
        }
        else if (field.name == "ior")
        {
            // Below 1 is no material; past 3 none is known that is clear.
            TakeNumber(field, 1.0f, 3.0f, meshRenderer.ior);
        }
        else if (field.name == "coat")
        {
            // -1 the scene's coat.
            TakeNumber(field, -1.0f, 1.0f, meshRenderer.coat);
        }
        else if (field.name == "coatRoughness")
        {
            TakeNumber(field, 0.0f, 1.0f, meshRenderer.coatRoughness);
        }
        else if (field.name == "sheen")
        {
            TakeNumber(field, 0.0f, 1.0f, meshRenderer.sheen);
        }
        else if (field.name == "sheenRoughness")
        {
            TakeNumber(field, 0.0f, 1.0f, meshRenderer.sheenRoughness);
        }
        else if (field.name == "detail")
        {
            meshRenderer.detail = field.text;
        }
        else if (field.name == "detailMillimetres")
        {
            TakeNumber(field, 0.05f, 100.0f, meshRenderer.detailMillimetres);
        }
        else if (field.name == "detailStrength")
        {
            TakeNumber(field, 0.0f, 1.0f, meshRenderer.detailStrength);
        }
        else if (field.name == "lods")
        {
            // Read as the scene file reads them; text that is no list
            // leaves them as they were.
            nlohmann::json lodsJson = nlohmann::json::parse(field.text, nullptr, false);
            if (lodsJson.is_array())
            {
                std::vector<MeshLod> lods;
                for (const nlohmann::json& entry : lodsJson)
                {
                    if (!entry.is_object() || !entry.contains("mesh") || !entry["mesh"].is_string() ||
                        entry["mesh"].get<std::string>().empty())
                    {
                        continue;
                    }
                    MeshLod lod;
                    lod.mesh = entry["mesh"].get<std::string>();
                    if (entry.contains("fromDistance") && entry["fromDistance"].is_number())
                    {
                        lod.fromDistance = entry["fromDistance"].get<float>();
                    }
                    lods.push_back(lod);
                }
                meshRenderer.lods = lods;
            }
        }
        else if (field.name == "drawDistance")
        {
            TakeNumber(field, 0.0f, std::numeric_limits<float>::max(), meshRenderer.drawDistance);
        }
        else if (field.name == "castsShadows")
        {
            meshRenderer.castsShadows = field.toggle;
        }
        else if (field.name == "showsInFeeds")
        {
            meshRenderer.showsInFeeds = field.toggle;
        }
        else if (field.name == "shadowMesh")
        {
            meshRenderer.shadowMesh = field.text;
        }
    }
}

void SceneGame::Load(const std::string& projectDirectory)
{
    // Read straight from the project's own directory, which is the file the
    // AI's tools write and Save writes an editor edit back into.
    std::string sceneJson;
    if (!projectDirectory.empty())
    {
        std::ifstream sceneIn(std::filesystem::path(projectDirectory) / "scene.json");
        if (sceneIn.is_open())
        {
            std::stringstream buffer;
            buffer << sceneIn.rdbuf();
            sceneJson = buffer.str();
        }
    }

    // Applied rather than queued: this is the main thread inside the frame, and
    // a player starts playing the moment it has loaded — a queued scene would
    // wait for a Step that never applies one, because Step holds scene
    // application while Play is on.
    SceneSpec restoredScene;
    std::vector<std::string> problems;
    if (sceneJson.empty() || !SceneParser::TryParseJson(sceneJson, restoredScene, &problems))
    {
        // No scene, or one that will not parse — clear the 3D view instead of
        // leaving the previous project's entities on screen.
        restoredScene = SceneSpec{};
    }

    for (const std::string& problem : problems)
    {
        LogService::Log("[SceneParser] " + problem);
    }

    scene->ApplyScene(restoredScene);
    OnAuthoredSceneChanged();
}

SceneFraming SceneGame::Framing() const
{
    // The box around everything drawn, by each object's outline: a mesh, a
    // sprite or a text.
    entt::registry& registry = scene->GetRegistry();
    auto named = registry.view<NameComponent>();
    bool hasBox = false;
    glm::vec3 minimum(0.0f);
    glm::vec3 maximum(0.0f);
    for (entt::entity entity : named)
    {
        if (!registry.any_of<MeshRendererComponent, SpriteRendererComponent, TextRendererComponent, DecalComponent>(entity))
        {
            continue;
        }
        ObjectBounds bounds;
        if (!ReadBounds(named.get<NameComponent>(entity).name, bounds))
        {
            continue;
        }
        // The turned box's corners, so a turned plank counts as far as it reaches.
        for (int corner = 0; corner < 8; ++corner)
        {
            glm::vec3 sign((corner & 1) ? 1.0f : -1.0f, (corner & 2) ? 1.0f : -1.0f, (corner & 4) ? 1.0f : -1.0f);
            glm::vec3 point = bounds.center + bounds.rotation * (bounds.halfExtents * sign);
            minimum = hasBox ? glm::min(minimum, point) : point;
            maximum = hasBox ? glm::max(maximum, point) : point;
            hasBox = true;
        }
    }

    SceneFraming framing;
    if (!hasBox)
    {
        return framing;
    }

    // Inside the default stage, the default stage: every scene small enough
    // opens where every scene always opened.
    glm::vec3 center = (minimum + maximum) * 0.5f;
    float radius = glm::length(maximum - minimum) * 0.5f;
    if (glm::length(center - framing.focusPoint) + radius <= framing.radius)
    {
        return framing;
    }
    framing.focusPoint = center;
    framing.radius = radius;
    return framing;
}

const SceneViewMatrices& SceneGame::LastSceneView() const
{
    return renderer->LastView();
}

SceneGame::SceneGame()
    : scene(std::make_unique<SceneService>()), renderer(std::make_unique<SceneRenderer>(*scene))
{
}

// Defined here, where both are complete; the renderer goes first, since it
// draws the scene.
SceneGame::~SceneGame() = default;

void SceneGame::UseBehaviours(const ghost::ModuleBehaviours& behaviours)
{
    scene->UseBehaviours(behaviours);
}

// The box of the line a text draws, measured, its own size and aligned about
// the origin, in its object's own space: what it is outlined and picked by.
// As thin as a sprite is authored, so its outline is the line's rectangle and
// not a box. False for a text that draws nothing.
static bool TextLineBox(SceneRenderer& renderer, const TextRendererComponent& text, glm::vec3& outMinimum,
                        glm::vec3& outMaximum)
{
    float size = std::max(text.size, 0.0f);
    float width = renderer.MeasureText(text) * size;
    float centerX = 0.0f;
    GhostText::TextAlign align = GhostText::TextLayout::AlignNamed(text.align);
    if (align == GhostText::TextAlign::Left)
    {
        centerX = width * 0.5f;
    }
    else if (align == GhostText::TextAlign::Right)
    {
        centerX = -width * 0.5f;
    }
    glm::vec3 center(centerX, 0.0f, 0.0f);
    glm::vec3 halfExtents(width * 0.5f, size * 0.5f, size * 0.01f);
    outMinimum = center - halfExtents;
    outMaximum = center + halfExtents;
    return width > 0.0f;
}

bool SceneGame::Pick(const SceneRay& ray, std::string& outName) const
{
    // What is drawn where the ray lands, or an object that draws nothing in
    // front of it, which the editor has still to be able to select
    // (ScenePicking::Raycast).
    entt::registry& registry = scene->GetRegistry();
    ScenePicking::RayHit hit;
    SceneRenderer* drawer = renderer.get();
    ScenePicking::DrawnShapes shapes;
    shapes.meshBox = [drawer](const std::string& meshName, glm::vec3& outMinimum, glm::vec3& outMaximum)
    {
        return drawer->MeshBox(meshName, outMinimum, outMaximum);
    };
    shapes.meshVertices = [](const std::string& meshName)
    {
        unsigned long long generation = 0;
        return Contexts::Get<AssetService>()->MeshVerticesForName(meshName, generation);
    };
    shapes.textBox = [drawer](const TextRendererComponent& text, glm::vec3& outMinimum, glm::vec3& outMaximum)
    {
        return TextLineBox(*drawer, text, outMinimum, outMaximum);
    };
    if (!ScenePicking::Raycast(registry, ray.origin, ray.direction, std::numeric_limits<float>::infinity(),
                               entt::null, shapes, hit))
    {
        return false;
    }

    outName = registry.get<NameComponent>(hit.entity).name;
    return true;
}

bool SceneGame::PlayClip(const std::string& name, const std::string& clip, float fadeSeconds, float speed, bool loop,
                         std::string& outProblem)
{
    SceneObjectHandle handle = scene->FindObject(name);
    AnimatorReading reading;
    if (handle.IsNull() || !scene->ReadAnimator(handle, reading))
    {
        outProblem = handle.IsNull() ? "There is no object \"" + name + "\"."
                                     : "\"" + name + "\" has no Animator.";
        return false;
    }
    ClipPlay play;
    play.fadeSeconds = fadeSeconds;
    play.speed = speed;
    play.loop = loop;
    if (!scene->PlayClip(handle, clip, play))
    {
        if (reading.clips.empty())
        {
            outProblem = "The mesh of \"" + name + "\" carries no clips.";
            return false;
        }
        std::string names;
        for (const std::string& clipName : reading.clips)
        {
            names += (names.empty() ? "" : ", ") + clipName;
        }
        outProblem = "The mesh of \"" + name + "\" has no clip \"" + clip + "\"; it has " + names + ".";
        return false;
    }
    return true;
}

bool SceneGame::ReadAnimator(const std::string& name, ObjectAnimator& outAnimator) const
{
    AnimatorReading reading;
    if (!scene->ReadAnimator(scene->FindObject(name), reading))
    {
        return false;
    }
    outAnimator.clip = reading.clip;
    outAnimator.hasClip = reading.hasClip;
    outAnimator.seconds = reading.seconds;
    outAnimator.clipSeconds = reading.clipSeconds;
    outAnimator.speed = reading.speed;
    outAnimator.loop = reading.loop;
    outAnimator.isFinished = reading.isFinished;
    outAnimator.isFading = reading.isFading;
    outAnimator.clips = reading.clips;
    outAnimator.joints = reading.joints;
    for (const HeldJointReach& held : reading.reaches)
    {
        ObjectJointReach reach;
        reach.joint = held.joint;
        reach.target = held.reach.target;
        reach.hasRotation = held.reach.hasRotation;
        reach.rotation = held.reach.rotation;
        reach.hasPole = held.reach.hasPole;
        reach.pole = held.reach.pole;
        reach.weight = held.reach.weight;
        reach.middleJoint = held.reach.middleJoint;
        reach.rootJoint = held.reach.rootJoint;
        outAnimator.reaches.push_back(reach);
    }
    for (const HeldJointWrite& held : reading.writes)
    {
        ObjectJointWrite write;
        write.joint = held.joint;
        write.hasRotation = held.write.hasRotation;
        write.rotation = held.write.rotation;
        write.isAdded = held.write.isAdded;
        write.hasScale = held.write.hasScale;
        write.scale = held.write.scale;
        write.hasTint = held.write.hasTint;
        write.tint = held.write.tint;
        write.weight = held.write.weight;
        outAnimator.writes.push_back(write);
    }
    for (const HeldJointSpring& held : reading.springs)
    {
        ObjectJointSpring spring;
        spring.joint = held.joint;
        spring.swingsPerSecond = held.spring.swingsPerSecond;
        spring.damping = held.spring.damping;
        spring.share = held.spring.share;
        spring.reach = held.spring.reach;
        spring.tip = held.spring.tip;
        spring.offset = held.offset;
        outAnimator.springs.push_back(spring);
    }
    return true;
}

bool SceneGame::ReadJoint(const std::string& name, const std::string& joint, ObjectTransform& outTransform) const
{
    TransformComponent world;
    if (!scene->ReadJoint(scene->FindObject(name), joint, world))
    {
        return false;
    }
    outTransform.position = glm::vec3(world.x, world.y, world.z);
    outTransform.rotation = RotationMath::ToQuat(world.rotation);
    outTransform.scale = glm::vec3(world.scaleX, world.scaleY, world.scaleZ);
    return true;
}

bool SceneGame::ReachJoint(const std::string& name, const ObjectJointReach& reach, std::string& outProblem)
{
    SceneObjectHandle handle = scene->FindObject(name);
    if (handle.IsNull())
    {
        outProblem = "There is no object \"" + name + "\".";
        return false;
    }
    JointReach held;
    held.target = reach.target;
    held.hasRotation = reach.hasRotation;
    held.rotation = reach.rotation;
    held.hasPole = reach.hasPole;
    held.pole = reach.pole;
    held.weight = reach.weight;
    held.middleJoint = reach.middleJoint;
    held.rootJoint = reach.rootJoint;
    std::string problem;
    if (!scene->ReachJoint(handle, reach.joint, held, &problem))
    {
        outProblem = "\"" + name + "\" cannot hold \"" + reach.joint + "\": " + problem + ".";
        return false;
    }
    return true;
}

bool SceneGame::WriteJoint(const std::string& name, const ObjectJointWrite& write, std::string& outProblem)
{
    SceneObjectHandle handle = scene->FindObject(name);
    if (handle.IsNull())
    {
        outProblem = "There is no object \"" + name + "\".";
        return false;
    }
    JointWrite held;
    held.hasRotation = write.hasRotation;
    held.rotation = write.rotation;
    held.isAdded = write.isAdded;
    held.hasScale = write.hasScale;
    held.scale = write.scale;
    held.hasTint = write.hasTint;
    held.tint = write.tint;
    held.weight = write.weight;
    std::string problem;
    if (!scene->WriteJoint(handle, write.joint, held, &problem))
    {
        outProblem = "\"" + name + "\" cannot write \"" + write.joint + "\": " + problem + ".";
        return false;
    }
    return true;
}

bool SceneGame::ClearJoints(const std::string& name, const std::vector<std::string>& joints, std::string& outProblem)
{
    SceneObjectHandle handle = scene->FindObject(name);
    if (handle.IsNull())
    {
        outProblem = "There is no object \"" + name + "\".";
        return false;
    }
    if (!scene->ClearJoints(handle, joints))
    {
        outProblem = "\"" + name + "\" has no Animator.";
        return false;
    }
    return true;
}

bool SceneGame::SpringJoint(const std::string& name, const ObjectJointSpring& spring, std::string& outProblem)
{
    SceneObjectHandle handle = scene->FindObject(name);
    if (handle.IsNull())
    {
        outProblem = "There is no object \"" + name + "\".";
        return false;
    }
    JointSpring hung;
    hung.swingsPerSecond = spring.swingsPerSecond;
    hung.damping = spring.damping;
    hung.share = spring.share;
    hung.reach = spring.reach;
    hung.tip = spring.tip;
    std::string problem;
    if (!scene->SpringJoint(handle, spring.joint, hung, &problem))
    {
        outProblem = "\"" + name + "\" cannot hang \"" + spring.joint + "\" on a spring: " + problem + ".";
        return false;
    }
    return true;
}

bool SceneGame::ClearSprings(const std::string& name, const std::string& joint, std::string& outProblem)
{
    SceneObjectHandle handle = scene->FindObject(name);
    if (handle.IsNull())
    {
        outProblem = "There is no object \"" + name + "\".";
        return false;
    }
    if (!scene->ClearSprings(handle, joint))
    {
        outProblem = "\"" + name + "\" has no Animator.";
        return false;
    }
    return true;
}

bool SceneGame::ReadBounds(const std::string& name, ObjectBounds& outBounds) const
{
    entt::registry& registry = scene->GetRegistry();
    entt::entity entity = FindEntityByName(*scene, name);
    if (entity == entt::null || !registry.all_of<TransformComponent>(entity))
    {
        return false;
    }

    const TransformComponent& transform = registry.get<TransformComponent>(entity);
    EntityBox(transform, outBounds);

    // What is drawn is outlined: a mesh the game made, by the box around it as
    // the Transform places it, rather than by the scale, which is no box here;
    // a heightfield by the box its samples may fill, which is the world's.
    const MeshRendererComponent* render = registry.try_get<MeshRendererComponent>(entity);
    const GeneratedMeshComponent* generated = registry.try_get<GeneratedMeshComponent>(entity);
    const HeightfieldComponent* heightfield = registry.try_get<HeightfieldComponent>(entity);
    const ParticleSystemComponent* particleSystem = registry.try_get<ParticleSystemComponent>(entity);
    glm::vec3 meshMinimum(0.0f);
    glm::vec3 meshMaximum(0.0f);
    if (render != nullptr && heightfield != nullptr && heightfield->heightfield != nullptr)
    {
        const HeightfieldSpec& spec = heightfield->heightfield->Spec();
        glm::vec3 minimum(spec.originX, heightfield->heightfield->Lowest(), spec.originZ);
        glm::vec3 maximum(spec.originX + static_cast<float>(spec.samplesX - 1) * spec.sampleMetres,
                          heightfield->heightfield->Highest(),
                          spec.originZ + static_cast<float>(spec.samplesZ - 1) * spec.sampleMetres);
        outBounds.center = 0.5f * (minimum + maximum);
        outBounds.halfExtents = 0.5f * (maximum - minimum);
        outBounds.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    else if (render != nullptr && generated != nullptr && IsMadeMeshName(render->meshName))
    {
        glm::vec3 scale(transform.scaleX, transform.scaleY, transform.scaleZ);
        glm::vec3 localCenter = (generated->boundsMinimum + generated->boundsMaximum) * 0.5f;
        glm::vec3 localHalfExtents = (generated->boundsMaximum - generated->boundsMinimum) * 0.5f;
        outBounds.center += outBounds.rotation * (localCenter * scale);
        outBounds.halfExtents = glm::abs(localHalfExtents * scale);
    }
    // A system of particles drawn with no mesh, by the box round them, and
    // by the Transform's own with none.
    else if (render == nullptr && particleSystem != nullptr)
    {
        ScenePicking::ParticleBounds(transform, *particleSystem, outBounds.center, outBounds.halfExtents,
                                     outBounds.rotation);
    }
    // A mesh file by the box it is drawn within, as the Transform places
    // it: a model is built at its own size (the library's cube and sphere
    // span -1 to 1, so theirs is the scale's box, as it always was); a posed
    // one by the box its pose fills (skeletal-animation.md D9).
    else if (render != nullptr && !IsMadeMeshName(render->meshName) &&
             (ScenePicking::PoseBoxOf(registry, entity, meshMinimum, meshMaximum) ||
              renderer->MeshBox(render->meshName, meshMinimum, meshMaximum)))
    {
        glm::vec3 scale(transform.scaleX, transform.scaleY, transform.scaleZ);
        outBounds.center += outBounds.rotation * (0.5f * (meshMinimum + meshMaximum) * scale);
        outBounds.halfExtents = glm::abs(0.5f * (meshMaximum - meshMinimum) * scale);
    }

    // A text drawn on nothing else is outlined by the line it draws — measured,
    // its own size, aligned about the origin and turned with it — since its
    // scale is no part of what is drawn (ui-objects.md D3). On a sprite or a
    // mesh it keeps theirs: the button is what is outlined.
    const TextRendererComponent* text = registry.try_get<TextRendererComponent>(entity);
    if (text != nullptr && render == nullptr && !registry.all_of<SpriteRendererComponent>(entity))
    {
        glm::vec3 lineMinimum(0.0f);
        glm::vec3 lineMaximum(0.0f);
        TextLineBox(*renderer, *text, lineMinimum, lineMaximum);
        outBounds.center += outBounds.rotation * (0.5f * (lineMinimum + lineMaximum));
        outBounds.halfExtents = 0.5f * (lineMaximum - lineMinimum);
    }
    return true;
}

bool SceneGame::ReadColliderBounds(const std::string& name, ObjectBounds& outBounds) const
{
    entt::registry& registry = scene->GetRegistry();
    entt::entity entity = FindEntityByName(*scene, name);
    if (entity == entt::null || !registry.all_of<TransformComponent, ColliderComponent>(entity))
    {
        return false;
    }

    // The shape the physics world holds for it (SceneBodies' Describe): the
    // unit shape times the Collider's size times the scale, about its centre.
    const TransformComponent& transform = registry.get<TransformComponent>(entity);
    const ColliderComponent& collider = registry.get<ColliderComponent>(entity);
    outBounds.rotation = RotationMath::ToQuat(transform.rotation);
    outBounds.halfExtents = glm::abs(glm::vec3(transform.scaleX * collider.sizeX, transform.scaleY * collider.sizeY,
                                               transform.scaleZ * collider.sizeZ));
    outBounds.center = glm::vec3(transform.x, transform.y, transform.z) +
                       outBounds.rotation * glm::vec3(transform.scaleX * collider.centerX,
                                                      transform.scaleY * collider.centerY,
                                                      transform.scaleZ * collider.centerZ);
    outBounds.shape = ObjectBounds::Shape::Box;
    if (collider.shape == "sphere")
    {
        outBounds.shape = ObjectBounds::Shape::Sphere;
    }
    else if (collider.shape == "capsule")
    {
        outBounds.shape = ObjectBounds::Shape::Capsule;
    }
    else if (collider.shape == "cylinder")
    {
        outBounds.shape = ObjectBounds::Shape::Cylinder;
    }
    return true;
}

bool SceneGame::ReadTransform(const std::string& name, ObjectTransform& outTransform) const
{
    entt::registry& registry = scene->GetRegistry();
    entt::entity entity = FindEntityByName(*scene, name);
    if (entity == entt::null || !registry.all_of<TransformComponent>(entity))
    {
        return false;
    }

    outTransform = ObjectTransformOf(registry.get<TransformComponent>(entity));
    return true;
}

void SceneGame::WriteTransform(const std::string& name, const ObjectTransform& transform)
{
    // Through the service rather than into the registry directly: the entity is
    // what gets drawn, but the scene it was built from is what gets saved, and
    // SceneService is where both live. The place is the world's; what is kept
    // is the object's own Transform that puts it there.
    TransformComponent local;
    if (!scene->WorldToLocal(name, TransformComponentOf(transform), local))
    {
        return;
    }
    scene->WriteAuthoredTransform(name, local);
    MarkEdited();
    OnAuthoredSceneChanged();
}

bool SceneGame::ReadLocalTransform(const std::string& name, ObjectTransform& outTransform) const
{
    TransformComponent local;
    if (!scene->ReadLocalTransform(name, local))
    {
        return false;
    }
    outTransform = ObjectTransformOf(local);
    return true;
}

void SceneGame::WriteLocalTransform(const std::string& name, const ObjectTransform& transform)
{
    if (FindEntityByName(*scene, name) == entt::null)
    {
        return;
    }
    scene->WriteAuthoredTransform(name, TransformComponentOf(transform));
    MarkEdited();
    OnAuthoredSceneChanged();
}

bool SceneGame::ReadParent(const std::string& name, std::string& outParent) const
{
    return scene->ReadParent(name, outParent);
}

bool SceneGame::IsRunObject(const std::string& name) const
{
    return scene->IsSpawned(name);
}

unsigned long long SceneGame::ObjectsVersion() const
{
    return scene->ObjectsVersion();
}

bool SceneGame::SetParent(const std::string& name, const std::string& parent, std::string& outProblem)
{
    if (!scene->SetAuthoredParent(name, parent, outProblem))
    {
        return false;
    }
    MarkEdited();
    OnAuthoredSceneChanged();
    return true;
}

bool SceneGame::CanRename(const std::string& name) const
{
    return FindEntityByName(*scene, name) != entt::null;
}

bool SceneGame::RenameObject(const std::string& name, const std::string& newName)
{
    // A name is the object's identity here — the scene file's and the
    // selection's — so two objects may not share one.
    entt::registry& registry = scene->GetRegistry();
    if (newName.empty() || newName == name || FindEntityByName(*scene, name) == entt::null ||
        FindEntityByName(*scene, newName) != entt::null)
    {
        return false;
    }

    scene->RenameAuthoredEntity(name, newName);
    MarkEdited();
    OnAuthoredSceneChanged();
    return true;
}

namespace
{
    // Where the object by this name stands in the authored scene's order, or
    // the scene's size when it is not there.
    size_t AuthoredIndexOf(const SceneSpec& authoredScene, const std::string& name)
    {
        for (size_t index = 0; index < authoredScene.entities.size(); ++index)
        {
            if (authoredScene.entities[index].name == name)
            {
                return index;
            }
        }
        return authoredScene.entities.size();
    }
}

bool SceneGame::CanDeleteObject(const std::string& name) const
{
    const SceneSpec& authoredScene = scene->AuthoredScene();
    return FindEntityByName(*scene, name) != entt::null &&
           AuthoredIndexOf(authoredScene, name) < authoredScene.entities.size();
}

bool SceneGame::DeleteObject(const std::string& name, std::string& outRestore)
{
    if (!CanDeleteObject(name))
    {
        return false;
    }

    // The object and everything below it, which go with it, each as the file
    // would hold it, in a scene of its own, so that putting it back is the
    // same reading a load is, and each with its place in the scene's order,
    // the first first: put back in that order, each lands where it was.
    const SceneSpec& authoredScene = scene->AuthoredScene();
    nlohmann::json objects = nlohmann::json::array();
    for (const std::string& going : scene->AuthoredSubtreeOf(name))
    {
        size_t index = AuthoredIndexOf(authoredScene, going);
        SceneSpec alone;
        alone.entities.push_back(authoredScene.entities[index]);
        nlohmann::json object;
        object["index"] = index;
        object["scene"] = nlohmann::json::parse(SceneParser::SerializeSpec(alone));
        objects.push_back(std::move(object));
    }
    nlohmann::json restore;
    restore["objects"] = std::move(objects);

    if (!scene->RemoveAuthoredEntity(name))
    {
        return false;
    }
    outRestore = restore.dump();
    MarkEdited();
    OnAuthoredSceneChanged();
    return true;
}

bool SceneGame::RestoreObject(const std::string& restore)
{
    nlohmann::json parsed = nlohmann::json::parse(restore, nullptr, false);
    if (parsed.is_discarded() || !parsed.contains("objects") || !parsed["objects"].is_array() ||
        parsed["objects"].empty())
    {
        return false;
    }

    // Every object read before any is put back, so a restore that does not
    // read changes nothing.
    std::vector<std::pair<size_t, EntitySpec>> objects;
    for (const nlohmann::json& object : parsed["objects"])
    {
        SceneSpec alone;
        if (!object.is_object() || !object.contains("index") || !object["index"].is_number_unsigned() ||
            !object.contains("scene") || !SceneParser::TryParseObjects(object["scene"].dump(), alone) ||
            alone.entities.size() != 1)
        {
            return false;
        }
        objects.emplace_back(object["index"].get<size_t>(), alone.entities.front());
    }

    bool restoredAny = false;
    for (const std::pair<size_t, EntitySpec>& object : objects)
    {
        restoredAny |= scene->InsertAuthoredEntity(object.second, object.first);
    }
    if (!restoredAny)
    {
        return false;
    }
    MarkEdited();
    OnAuthoredSceneChanged();
    return true;
}

namespace
{
    // `wanted` when no object has it, otherwise its stem with the first free
    // " (n)": a copy of "Box (1)" is "Box (2)", not "Box (1) (1)". A name in
    // `alsoTaken` counts as taken too: one given to a copy not made yet.
    std::string FreeName(const SceneService& scene, const std::string& wanted,
                         const std::set<std::string>& alsoTaken = {})
    {
        if (FindEntityByName(scene, wanted) == entt::null && alsoTaken.count(wanted) == 0)
        {
            return wanted;
        }

        std::string stem = wanted;
        size_t open = wanted.rfind(" (");
        if (open != std::string::npos && wanted.back() == ')' && open + 3 < wanted.size())
        {
            std::string number = wanted.substr(open + 2, wanted.size() - open - 3);
            if (std::all_of(number.begin(), number.end(), [](char character)
                            {
                                return std::isdigit(static_cast<unsigned char>(character)) != 0;
                            }))
            {
                stem = wanted.substr(0, open);
            }
        }
        for (int count = 1; ; ++count)
        {
            std::string candidate = stem + " (" + std::to_string(count) + ")";
            if (FindEntityByName(scene, candidate) == entt::null && alsoTaken.count(candidate) == 0)
            {
                return candidate;
            }
        }
    }
}

namespace
{
    // One object in the scene file's own shape, read as a scene of one, as the
    // file is read, so whatever a scene may say an object may say here, and
    // nothing else; its parent, when it names one, must be an object, and its
    // name is made free. False, with why, when it will not read.
    bool ReadObject(const SceneService& scene, const std::string& objectJson, EntitySpec& outEntity,
                    std::string& outProblem)
    {
        nlohmann::json object = nlohmann::json::parse(objectJson, nullptr, false);
        if (object.is_discarded() || !object.is_object())
        {
            outProblem = "The object is not a JSON object.";
            return false;
        }
        if (!object.contains("name") || !object["name"].is_string() || object["name"].get<std::string>().empty())
        {
            outProblem = "The object needs a name.";
            return false;
        }

        nlohmann::json alone = {{"version", 3}, {"entities", nlohmann::json::array({object})}};
        SceneSpec parsed;
        std::vector<std::string> problems;
        if (!SceneParser::TryParseObjects(alone.dump(), parsed, &problems) || parsed.entities.size() != 1)
        {
            outProblem = "The object could not be read as a scene's object.";
            return false;
        }
        if (!problems.empty())
        {
            outProblem = problems.front();
            return false;
        }

        outEntity = parsed.entities.front();
        if (!outEntity.transform.parent.empty() && FindEntityByName(scene, outEntity.transform.parent) == entt::null)
        {
            outProblem = "No object is named \"" + outEntity.transform.parent + "\", the parent it names.";
            return false;
        }
        outEntity.name = FreeName(scene, outEntity.name);
        return true;
    }
}

bool SceneGame::ShowObject(const std::string& objectJson, std::string& outName, std::string& outProblem)
{
    EntitySpec entity;
    if (!ReadObject(*scene, objectJson, entity, outProblem))
    {
        return false;
    }
    if (!scene->SpawnEntity(entity))
    {
        outProblem = "The game did not take it.";
        return false;
    }
    outName = entity.name;
    return true;
}

bool SceneGame::HideObject(const std::string& name)
{
    return scene->IsSpawned(name) && scene->DespawnEntity(name);
}

bool SceneGame::CreateObject(const std::string& objectJson, std::string& outName, std::string& outProblem)
{
    EntitySpec entity;
    if (!ReadObject(*scene, objectJson, entity, outProblem))
    {
        return false;
    }
    if (!scene->AddAuthoredEntity(entity))
    {
        outProblem = "The game did not take it.";
        return false;
    }
    outName = entity.name;
    MarkEdited();
    OnAuthoredSceneChanged();
    return true;
}

bool SceneGame::DuplicateObject(const std::string& name, std::string& outName, std::string& outProblem)
{
    // Only what the scene authors: one the run spawned is the run's.
    const SceneSpec& authoredScene = scene->AuthoredScene();
    size_t index = AuthoredIndexOf(authoredScene, name);
    if (index >= authoredScene.entities.size())
    {
        outProblem = "No object of the scene is named \"" + name + "\".";
        return false;
    }

    // The object and everything below it, copied as Unity copies a
    // GameObject: each copy under the copy of its parent, the object's own
    // under the object's parent, all put right after the last of the
    // originals, in their order.
    std::vector<std::string> originals = scene->AuthoredSubtreeOf(name);
    size_t place = 0;
    for (const std::string& original : originals)
    {
        place = std::max(place, AuthoredIndexOf(authoredScene, original) + 1);
    }

    std::map<std::string, std::string> copyNames;
    std::vector<EntitySpec> copies;
    for (const std::string& original : originals)
    {
        EntitySpec copy = authoredScene.entities[AuthoredIndexOf(authoredScene, original)];
        // The authored transform is the saved one; during a run the copy
        // stands where the original is now, as everything copied during a run
        // does, its own Transform in the same parent's space.
        TransformComponent local;
        if (scene->ReadLocalTransform(original, local))
        {
            copy.transform.x = local.x;
            copy.transform.y = local.y;
            copy.transform.z = local.z;
            copy.transform.rotation = local.rotation;
            copy.transform.scaleX = local.scaleX;
            copy.transform.scaleY = local.scaleY;
            copy.transform.scaleZ = local.scaleZ;
        }
        copies.push_back(copy);
    }

    // Every name first, the ones given already counting as taken, then each
    // copy's parent: a scene may list a child before its parent.
    std::set<std::string> given;
    for (size_t index = 0; index < copies.size(); ++index)
    {
        copies[index].name = FreeName(*scene, originals[index], given);
        given.insert(copies[index].name);
        copyNames[originals[index]] = copies[index].name;
    }
    for (EntitySpec& copy : copies)
    {
        std::map<std::string, std::string>::const_iterator copiedParent = copyNames.find(copy.transform.parent);
        if (copiedParent != copyNames.end())
        {
            copy.transform.parent = copiedParent->second;
        }
    }

    for (size_t index = 0; index < copies.size(); ++index)
    {
        if (!scene->InsertAuthoredEntity(copies[index], place + index))
        {
            outProblem = "The game did not take the copy of " + originals[index] + ".";
            return false;
        }
    }
    outName = copyNames[name];
    MarkEdited();
    OnAuthoredSceneChanged();
    return true;
}

void SceneGame::Save(const std::string& projectDirectory)
{
    if (!hasUnsavedEdits || projectDirectory.empty())
    {
        return;
    }

    // Written after every edit, so written whole or not at all: a crash, a
    // kill or a full disk in the middle of it leaves the scene that was there
    // (SaveFiles). An edit that could not be written stays unsaved, and the
    // next save writes it.
    std::string sceneText;
    try
    {
        sceneText = SceneParser::SerializeSpec(scene->AuthoredScene());
    }
    catch (const std::exception& exception)
    {
        LogService::Error(std::string("[SceneGame] Could not write the scene, so scene.json was left as it was: ") +
                          exception.what());
        return;
    }

    std::string scenePath = (std::filesystem::path(projectDirectory) / "scene.json").u8string();
    std::string failure;
    if (!SaveFiles::WriteAtomically(scenePath, sceneText, 0, failure))
    {
        LogService::Error("[SceneGame] Could not write scene.json into " + projectDirectory +
                          ", so it was left as it was: " + failure);
        return;
    }
    hasUnsavedEdits = false;
}

void SceneGame::MarkEdited()
{
    if (!isRunUndoable)
    {
        hasUnsavedEdits = true;
    }
}

bool SceneGame::ReadCamera(const std::string& name, ObjectCamera& outCamera) const
{
    SceneService* sceneService = scene.get();
    entt::registry& registry = sceneService->GetRegistry();
    entt::entity entity = FindEntityByName(*scene, name);
    if (entity == entt::null || !registry.all_of<TransformComponent, CameraComponent>(entity))
    {
        return false;
    }

    const TransformComponent& transform = registry.get<TransformComponent>(entity);
    outCamera.position = glm::vec3(transform.x, transform.y, transform.z);
    outCamera.rotation = RotationMath::ToQuat(transform.rotation);
    outCamera.verticalFovDegrees = registry.get<CameraComponent>(entity).fieldOfView;
    outCamera.isRendering = sceneService->GameCamera() == entity;
    return true;
}

void SceneGame::ListObjects(std::vector<std::string>& outNames) const
{
    // The newest first, as the registry iterates: what the run spawned, then
    // the scene's own objects from its last to its first. Read from the
    // authored order rather than the registry's, so an object put back where
    // it stood (an undone delete) is listed there too, not first.
    entt::registry& registry = scene->GetRegistry();
    const SceneSpec& authoredScene = scene->AuthoredScene();
    std::unordered_set<std::string> authoredNames;
    for (const EntitySpec& authored : authoredScene.entities)
    {
        authoredNames.insert(authored.name);
    }
    std::unordered_set<std::string> livingNames;
    auto namedEntities = registry.view<NameComponent>();
    for (entt::entity entity : namedEntities)
    {
        const std::string& name = namedEntities.get<NameComponent>(entity).name;
        livingNames.insert(name);
        if (authoredNames.count(name) == 0)
        {
            outNames.push_back(name);
        }
    }
    for (auto authored = authoredScene.entities.rbegin(); authored != authoredScene.entities.rend(); ++authored)
    {
        if (livingNames.count(authored->name) != 0)
        {
            outNames.push_back(authored->name);
        }
    }
}

bool SceneGame::ReadComponents(const std::string& name, std::vector<ObjectComponent>& outComponents) const
{
    EntitySpec entity;
    if (!scene->ReadEntityComponents(name, entity))
    {
        return false;
    }

    outComponents.clear();
    if (entity.meshRenderer.has_value())
    {
        const MeshRendererSpec& meshRenderer = entity.meshRenderer.value();
        ObjectComponent component;
        component.type = kMeshRendererType;
        AppendMeshRendererFields(meshRenderer, false, component.fields);
        outComponents.push_back(component);
    }

    // The look of the layer on its ground, under what it lies on.
    if (entity.groundLayer.has_value())
    {
        ObjectComponent component;
        component.type = kGroundLayerType;
        AppendGroundLayerFields(entity.groundLayer.value(), component.fields);
        outComponents.push_back(component);
    }

    if (entity.spriteRenderer.has_value())
    {
        const SpriteRendererSpec& spriteRenderer = entity.spriteRenderer.value();
        ObjectComponent component;
        component.type = kSpriteRendererType;
        // Text rather than a choice: an image of the project's is a name too.
        component.fields.push_back(TextField("sprite", spriteRenderer.sprite));
        component.fields.push_back(ColorField("color", spriteRenderer.colorHex));
        component.fields.push_back(NumberField("opacity", spriteRenderer.opacity));
        AppendSpriteShapeFields(spriteRenderer, component.fields);
        outComponents.push_back(component);
    }

    if (entity.textRenderer.has_value())
    {
        const TextRendererSpec& textRenderer = entity.textRenderer.value();
        ObjectComponent component;
        component.type = kTextRendererType;
        component.fields.push_back(TextField("text", textRenderer.text));
        component.fields.push_back(ColorField("color", textRenderer.colorHex));
        component.fields.push_back(NumberField("size", textRenderer.size));
        ComponentField align;
        align.name = "align";
        align.kind = ComponentField::Kind::Choice;
        align.text = textRenderer.align;
        align.choices = {"left", "center", "right"};
        component.fields.push_back(align);
        // A font of the project's by its name under assets/, empty for the
        // runtime's own.
        component.fields.push_back(TextField("font", textRenderer.font));
        component.fields.push_back(NumberField("opacity", textRenderer.opacity));
        component.fields.push_back(LayerField(textRenderer.layer));
        component.fields.push_back(NumberField("order", static_cast<float>(textRenderer.order)));
        // Its spacing (game-ui.md M6): the room between letters in ems, and
        // figures of one width.
        component.fields.push_back(NumberField("letterSpacing", textRenderer.letterSpacing));
        component.fields.push_back(ToggleField("tabularFigures", textRenderer.tabularFigures));
        // Its letters' soft edge, as a share of the line (game-ui.md M7).
        component.fields.push_back(NumberField("softness", textRenderer.softness));
        outComponents.push_back(component);
    }

    // How its particles are drawn, and how many there are now, shown and not
    // edited: the particles are the game's, never the inspector's.
    if (entity.particleSystem.has_value())
    {
        const ParticleSystemSpec& particleSystem = entity.particleSystem.value();
        ObjectComponent component;
        component.type = kParticleSystemType;
        ComponentField mode;
        mode.name = "mode";
        mode.kind = ComponentField::Kind::Choice;
        mode.text = particleSystem.mode;
        mode.choices = {"mesh", "puff", "veil"};
        component.fields.push_back(mode);
        ComponentField space;
        space.name = "space";
        space.kind = ComponentField::Kind::Choice;
        space.text = particleSystem.space;
        space.choices = {"world", "local"};
        component.fields.push_back(space);
        ComponentField count;
        count.name = "particles";
        count.kind = ComponentField::Kind::ReadOnly;
        const ParticleSet* particles = scene->Particles(scene->FindObject(name));
        ParticleMode drawn = ParticleMode::Mesh;
        ParticleModeFromName(particleSystem.mode, drawn);
        count.text = std::to_string((particles != nullptr) ? ParticleCount(*particles, drawn) : 0);
        component.fields.push_back(count);
        if (particleSystem.mode == "veil")
        {
            component.fields.push_back(NumberField("drawDistance", particleSystem.meshRenderer.drawDistance));
            component.fields.push_back(NumberField("sunGlow", particleSystem.sunGlow));
            component.fields.push_back(NumberField("nearMetres", particleSystem.nearMetres));
            component.fields.push_back(ToggleField("ofGround", particleSystem.ofGround));
            AppendVeilLookFields(particleSystem.veil, component.fields);
        }
        else if (particleSystem.mode == "puff")
        {
            component.fields.push_back(NumberField("drawDistance", particleSystem.meshRenderer.drawDistance));
            component.fields.push_back(NumberField("softMetres", particleSystem.softMetres));
            component.fields.push_back(NumberField("sunGlow", particleSystem.sunGlow));
            component.fields.push_back(ToggleField("crisp", particleSystem.crisp));
            component.fields.push_back(NumberField("glow", particleSystem.glow));
            component.fields.push_back(NumberField("brightness", particleSystem.brightness));
            component.fields.push_back(ToggleField("flat", particleSystem.flat));
            component.fields.push_back(ToggleField("solid", particleSystem.solid));
            component.fields.push_back(NumberField("seenThroughMetres", particleSystem.seenThroughMetres));
            component.fields.push_back(NumberField("dustShade", particleSystem.dustShade));
            component.fields.push_back(NumberField("nearMetres", particleSystem.nearMetres));
            component.fields.push_back(TextField("image", particleSystem.image));
            component.fields.push_back(NumberField("imageColumns", static_cast<float>(particleSystem.imageColumns)));
            component.fields.push_back(NumberField("imageRows", static_cast<float>(particleSystem.imageRows)));
            component.fields.push_back(ToggleField("litAcross", particleSystem.litAcross));
            component.fields.push_back(ToggleField("litSixWays", particleSystem.litSixWays));
            component.fields.push_back(ToggleField("ofGround", particleSystem.ofGround));
            // Whether the engine moves its puffs (E116), and how.
            component.fields.push_back(ToggleField("motion", particleSystem.motion.has_value()));
            if (particleSystem.motion.has_value())
            {
                AppendParticleMotionFields(particleSystem.motion.value(), component.fields);
            }
        }
        else
        {
            AppendMeshRendererFields(particleSystem.meshRenderer, true, component.fields);
        }
        outComponents.push_back(component);
    }

    // Which clip it plays, chosen from those its mesh has; its speed and
    // looping; and where the clip is, shown and not edited
    // (skeletal-animation.md D2).
    if (entity.animator.has_value())
    {
        const AnimatorSpec& animator = entity.animator.value();
        ObjectComponent component;
        component.type = kAnimatorType;
        AnimatorReading reading;
        bool isRead = scene->ReadAnimator(scene->FindObject(name), reading);
        ComponentField clip;
        clip.name = "clip";
        clip.text = animator.clip;
        if (isRead && !reading.clips.empty())
        {
            clip.kind = ComponentField::Kind::Choice;
            clip.choices = reading.clips;
            if (std::find(clip.choices.begin(), clip.choices.end(), animator.clip) == clip.choices.end())
            {
                clip.choices.insert(clip.choices.begin(), animator.clip);
            }
        }
        else
        {
            clip.kind = ComponentField::Kind::Text;
        }
        component.fields.push_back(clip);
        component.fields.push_back(NumberField("speed", animator.speed));
        component.fields.push_back(ToggleField("loop", animator.loop));
        ComponentField time;
        time.name = "time";
        time.kind = ComponentField::Kind::ReadOnly;
        char seconds[64];
        std::snprintf(seconds, sizeof(seconds), "%.2f / %.2f s", isRead ? reading.seconds : 0.0f,
                      isRead ? reading.clipSeconds : 0.0f);
        time.text = (isRead && !reading.hasClip) ? std::string("rest pose") : std::string(seconds);
        component.fields.push_back(time);
        outComponents.push_back(component);
    }

    if (entity.collider.has_value())
    {
        ObjectComponent component;
        component.type = kColliderType;
        ComponentField shape;
        shape.name = "shape";
        shape.kind = ComponentField::Kind::Choice;
        shape.text = entity.collider->shape;
        shape.choices = {"box", "sphere", "capsule", "cylinder", "convexHull", "mesh", "heightfield"};
        component.fields.push_back(shape);
        component.fields.push_back(TextField("mesh", entity.collider->mesh));
        component.fields.push_back(ToggleField("isTrigger", entity.collider->isTrigger));
        component.fields.push_back(NumberField("sizeX", entity.collider->sizeX));
        component.fields.push_back(NumberField("sizeY", entity.collider->sizeY));
        component.fields.push_back(NumberField("sizeZ", entity.collider->sizeZ));
        component.fields.push_back(NumberField("centerX", entity.collider->centerX));
        component.fields.push_back(NumberField("centerY", entity.collider->centerY));
        component.fields.push_back(NumberField("centerZ", entity.collider->centerZ));
        component.fields.push_back(NumberField("friction", entity.collider->friction));
        component.fields.push_back(NumberField("restitution", entity.collider->restitution));
        // One of the scene's "physics" layers; "Default" is what none names.
        ComponentField layer;
        layer.name = "layer";
        layer.kind = ComponentField::Kind::Choice;
        layer.text = entity.collider->layer.empty() ? std::string("Default") : entity.collider->layer;
        layer.choices = {"Default"};
        for (const std::string& name : scene->AuthoredScene().physics.layers)
        {
            if (name != "Default")
            {
                layer.choices.push_back(name);
            }
        }
        component.fields.push_back(layer);
        outComponents.push_back(component);
    }

    if (entity.rigidbody.has_value())
    {
        const RigidbodySpec& rigidbody = entity.rigidbody.value();
        ObjectComponent component;
        component.type = kRigidbodyType;
        component.fields.push_back(NumberField("mass", rigidbody.mass));
        ComponentField detection;
        detection.name = "collisionDetection";
        detection.kind = ComponentField::Kind::Choice;
        detection.text = rigidbody.collisionDetection;
        detection.choices = {"discrete", "continuous"};
        component.fields.push_back(detection);
        component.fields.push_back(NumberField("velocityX", rigidbody.velocityX));
        component.fields.push_back(NumberField("velocityY", rigidbody.velocityY));
        component.fields.push_back(NumberField("velocityZ", rigidbody.velocityZ));
        component.fields.push_back(NumberField("angularVelocityX", rigidbody.angularVelocityX));
        component.fields.push_back(NumberField("angularVelocityY", rigidbody.angularVelocityY));
        component.fields.push_back(NumberField("angularVelocityZ", rigidbody.angularVelocityZ));
        component.fields.push_back(ToggleField("isKinematic", rigidbody.isKinematic));
        component.fields.push_back(ToggleField("useGravity", rigidbody.useGravity));
        component.fields.push_back(NumberField("linearDamping", rigidbody.linearDamping));
        component.fields.push_back(NumberField("angularDamping", rigidbody.angularDamping));
        component.fields.push_back(ToggleField("freezePositionX", rigidbody.freezePositionX));
        component.fields.push_back(ToggleField("freezePositionY", rigidbody.freezePositionY));
        component.fields.push_back(ToggleField("freezePositionZ", rigidbody.freezePositionZ));
        component.fields.push_back(ToggleField("freezeRotationX", rigidbody.freezeRotationX));
        component.fields.push_back(ToggleField("freezeRotationY", rigidbody.freezeRotationY));
        component.fields.push_back(ToggleField("freezeRotationZ", rigidbody.freezeRotationZ));
        component.fields.push_back(ToggleField("interpolate", rigidbody.interpolate));
        outComponents.push_back(component);
    }

    if (entity.vehicle.has_value())
    {
        const VehicleSpec& vehicle = entity.vehicle.value();
        ObjectComponent component;
        component.type = kVehicleType;
        for (const SpecNumber<VehicleSpec>& number : VehicleSpec::Numbers())
        {
            component.fields.push_back(NumberField(number.name, vehicle.*number.field));
        }
        outComponents.push_back(component);
    }

    if (entity.wheel.has_value())
    {
        const WheelSpec& wheel = entity.wheel.value();
        ObjectComponent component;
        component.type = kWheelType;
        for (const SpecNumber<WheelSpec>& number : WheelSpec::Numbers())
        {
            component.fields.push_back(NumberField(number.name, wheel.*number.field));
        }
        component.fields.push_back(ToggleField("steers", wheel.steers));
        component.fields.push_back(ToggleField("drives", wheel.drives));
        outComponents.push_back(component);
    }

    if (entity.characterController.has_value())
    {
        const CharacterControllerSpec& character = entity.characterController.value();
        ObjectComponent component;
        component.type = kCharacterControllerType;
        component.fields.push_back(NumberField("slopeLimit", character.slopeLimit));
        component.fields.push_back(NumberField("stepHeight", character.stepHeight));
        component.fields.push_back(NumberField("mass", character.mass));
        component.fields.push_back(NumberField("pushForce", character.pushForce));
        component.fields.push_back(ToggleField("useGravity", character.useGravity));
        component.fields.push_back(TextField("layer", character.layer));
        component.fields.push_back(TextField("bodyLayer", character.bodyLayer));
        outComponents.push_back(component);
    }

    if (entity.joint.has_value())
    {
        const JointSpec& joint = entity.joint.value();
        ObjectComponent component;
        component.type = kJointType;
        ComponentField kind;
        kind.name = "kind";
        kind.kind = ComponentField::Kind::Choice;
        kind.text = joint.kind;
        kind.choices = {"fixed", "hinge", "slider", "distance", "ball"};
        component.fields.push_back(kind);
        component.fields.push_back(TextField("connectedTo", joint.connectedTo));
        component.fields.push_back(NumberField("anchorX", joint.anchorX));
        component.fields.push_back(NumberField("anchorY", joint.anchorY));
        component.fields.push_back(NumberField("anchorZ", joint.anchorZ));
        component.fields.push_back(NumberField("axisX", joint.axisX));
        component.fields.push_back(NumberField("axisY", joint.axisY));
        component.fields.push_back(NumberField("axisZ", joint.axisZ));
        component.fields.push_back(NumberField("connectedAnchorX", joint.connectedAnchorX));
        component.fields.push_back(NumberField("connectedAnchorY", joint.connectedAnchorY));
        component.fields.push_back(NumberField("connectedAnchorZ", joint.connectedAnchorZ));
        component.fields.push_back(NumberField("minimum", joint.minimum));
        component.fields.push_back(NumberField("maximum", joint.maximum));
        component.fields.push_back(NumberField("swingAside", joint.swingAside));
        component.fields.push_back(NumberField("swingUp", joint.swingUp));
        component.fields.push_back(NumberField("motorSpeed", joint.motorSpeed));
        component.fields.push_back(NumberField("motorForce", joint.motorForce));
        component.fields.push_back(NumberField("spring", joint.spring));
        component.fields.push_back(NumberField("damping", joint.damping));
        component.fields.push_back(ToggleField("hasLimits", joint.hasLimits));
        outComponents.push_back(component);
    }

    if (entity.camera.has_value())
    {
        const CameraSpec& camera = entity.camera.value();
        ObjectComponent component;
        component.type = kCameraType;
        component.fields.push_back(NumberField("fieldOfView", camera.fieldOfView));
        component.fields.push_back(NumberField("near", camera.nearPlane));
        component.fields.push_back(NumberField("far", camera.farPlane));
        component.fields.push_back(NumberField("feedWidth", static_cast<float>(camera.feedWidth)));
        component.fields.push_back(NumberField("feedHeight", static_cast<float>(camera.feedHeight)));
        component.fields.push_back(TextField("feedLook", camera.feedLook));
        // Which camera draws is the scene's order, not a field (D4): the first
        // one in it. The inspector says which, rather than leaving the user to
        // wonder why changing another changes nothing.
        SceneService* sceneService = scene.get();
        entt::entity gameCamera = sceneService->GameCamera();
        bool isDrawing = gameCamera != entt::null &&
                         sceneService->GetRegistry().get<NameComponent>(gameCamera).name == name;
        ComponentField status;
        status.name = "status";
        status.kind = ComponentField::Kind::ReadOnly;
        status.text = isDrawing ? "Rendering" : "Not rendering";
        component.fields.push_back(status);
        outComponents.push_back(component);
    }

    if (entity.light.has_value())
    {
        const LightSpec& light = entity.light.value();
        ObjectComponent component;
        component.type = kLightType;
        ComponentField kind;
        kind.name = "kind";
        kind.kind = ComponentField::Kind::Choice;
        kind.text = light.kind;
        kind.choices = {"point", "spot"};
        component.fields.push_back(kind);
        component.fields.push_back(ColorField("color", light.colorHex));
        component.fields.push_back(NumberField("intensity", light.intensity));
        component.fields.push_back(NumberField("range", light.range));
        component.fields.push_back(NumberField("spotAngle", light.spotAngle));
        component.fields.push_back(NumberField("innerSpotAngle", light.innerSpotAngle));
        component.fields.push_back(ToggleField("castsShadows", light.castsShadows));
        outComponents.push_back(component);
    }

    if (entity.decal.has_value())
    {
        const DecalSpec& decal = entity.decal.value();
        ObjectComponent component;
        component.type = kDecalType;
        component.fields.push_back(TextField("image", decal.image));
        component.fields.push_back(ColorField("color", decal.colorHex));
        component.fields.push_back(NumberField("opacity", decal.opacity));
        component.fields.push_back(NumberField("roughness", decal.roughness));
        component.fields.push_back(NumberField("wear", decal.wear));
        component.fields.push_back(NumberField("reach", decal.reach));
        component.fields.push_back(TextField("surface", decal.surface));
        component.fields.push_back(NumberField("order", static_cast<float>(decal.order)));
        outComponents.push_back(component);
    }

    // The name its code is registered under in the project, shown and not
    // edited: the code is a file of the project's, and the name is what finds
    // it. Then its fields, which are the scene's data and edited like any
    // other.
    if (!entity.behaviourName.empty())
    {
        ObjectComponent component;
        component.type = kBehaviourType;
        ComponentField field;
        field.kind = ComponentField::Kind::ReadOnly;
        field.name = "name";
        field.text = entity.behaviourName;
        component.fields.push_back(field);
        for (const BehaviourField& behaviourField : entity.behaviourFields)
        {
            component.fields.push_back(BehaviourFieldRow(behaviourField));
        }
        outComponents.push_back(component);
    }
    return true;
}

std::vector<std::string> SceneGame::AddableComponents(const std::string& name) const
{
    std::vector<std::string> addable;
    EntitySpec entity;
    if (!scene->ReadEntityComponents(name, entity))
    {
        return addable;
    }

    if (!entity.meshRenderer.has_value())
    {
        addable.push_back(kMeshRendererType);
    }
    if (!entity.spriteRenderer.has_value())
    {
        addable.push_back(kSpriteRendererType);
    }
    if (!entity.textRenderer.has_value())
    {
        addable.push_back(kTextRendererType);
    }
    if (!entity.particleSystem.has_value())
    {
        addable.push_back(kParticleSystemType);
    }
    if (!entity.animator.has_value())
    {
        addable.push_back(kAnimatorType);
    }
    if (!entity.groundLayer.has_value())
    {
        addable.push_back(kGroundLayerType);
    }
    if (!entity.collider.has_value())
    {
        addable.push_back(kColliderType);
    }
    if (!entity.rigidbody.has_value())
    {
        addable.push_back(kRigidbodyType);
    }
    if (!entity.joint.has_value())
    {
        addable.push_back(kJointType);
    }
    if (!entity.characterController.has_value())
    {
        addable.push_back(kCharacterControllerType);
    }
    if (!entity.vehicle.has_value())
    {
        addable.push_back(kVehicleType);
    }
    if (!entity.wheel.has_value())
    {
        addable.push_back(kWheelType);
    }
    if (!entity.camera.has_value())
    {
        addable.push_back(kCameraType);
    }
    if (!entity.light.has_value())
    {
        addable.push_back(kLightType);
    }
    if (!entity.decal.has_value())
    {
        addable.push_back(kDecalType);
    }
    return addable;
}

bool SceneGame::WriteComponent(const std::string& name, const ObjectComponent& component)
{
    SceneService* sceneService = scene.get();
    EntitySpec entity;
    if (!sceneService->ReadEntityComponents(name, entity))
    {
        return false;
    }

    // Field by field, onto the component the entity has: a value that is not
    // one the engine can use keeps the old one, as a behaviour's write does.
    if (component.type == kMeshRendererType && entity.meshRenderer.has_value())
    {
        MeshRendererSpec& meshRenderer = entity.meshRenderer.value();
        for (const ComponentField& field : component.fields)
        {
            TakeMeshRendererField(field, meshRenderer);
        }
    }
    // Field by field too, and then the whole look as the layer would take
    // it: one its Problem refuses is not written, and the rows keep what
    // they had (ground-layer-component.md D5).
    else if (component.type == kGroundLayerType && entity.groundLayer.has_value())
    {
        GroundLayerLook look = entity.groundLayer.value();
        for (const ComponentField& field : component.fields)
        {
            GroundLayerLook taken = look;
            if (TakeGroundLayerField(field, taken))
            {
                look = taken;
            }
        }
        std::string problem = sceneService->GroundLayerLookProblem(name, look);
        if (!problem.empty())
        {
            std::string& refused = groundLayerRefusals[name];
            if (refused != problem)
            {
                LogService::Log("[Scene] The GroundLayer of \"" + name + "\" keeps its look: " + problem);
                refused = problem;
            }
            return false;
        }
        groundLayerRefusals.erase(name);
        entity.groundLayer = look;
    }
    else if (component.type == kParticleSystemType && entity.particleSystem.has_value())
    {
        ParticleSystemSpec& particleSystem = entity.particleSystem.value();
        for (const ComponentField& field : component.fields)
        {
            ParticleMode mode = ParticleMode::Mesh;
            ParticleSpace space = ParticleSpace::World;
            if (field.name == "mode" && ParticleModeFromName(field.text, mode))
            {
                particleSystem.mode = field.text;
            }
            else if (particleSystem.mode == "veil" && VeilLookFields::Find(field.name) != nullptr)
            {
                TakeVeilLookField(field, particleSystem.veil);
            }
            else if (field.name == "space" && ParticleSpaceFromName(field.text, space))
            {
                particleSystem.space = field.text;
            }
            else if (field.name == "softMetres")
            {
                TakeNumber(field, 0.0f, std::numeric_limits<float>::max(), particleSystem.softMetres);
            }
            else if (field.name == "sunGlow")
            {
                TakeNumber(field, 0.0f, std::numeric_limits<float>::max(), particleSystem.sunGlow);
            }
            else if (field.name == "crisp")
            {
                particleSystem.crisp = field.toggle;
            }
            else if (field.name == "glow")
            {
                TakeNumber(field, 0.0f, 1.0f, particleSystem.glow);
            }
            else if (field.name == "brightness")
            {
                TakeNumber(field, 0.0f, std::numeric_limits<float>::max(), particleSystem.brightness);
            }
            else if (field.name == "flat")
            {
                particleSystem.flat = field.toggle;
            }
            else if (field.name == "solid")
            {
                particleSystem.solid = field.toggle;
            }
            else if (field.name == "seenThroughMetres")
            {
                TakeNumber(field, 0.0f, std::numeric_limits<float>::max(), particleSystem.seenThroughMetres);
            }
            else if (field.name == "dustShade")
            {
                TakeNumber(field, 0.0f, 0.98f, particleSystem.dustShade);
            }
            else if (field.name == "nearMetres")
            {
                TakeNumber(field, 0.0f, std::numeric_limits<float>::max(), particleSystem.nearMetres);
            }
            else if (field.name == "image")
            {
                particleSystem.image = field.text;
            }
            else if (field.name == "imageColumns")
            {
                if (TakeWholeNumber(field, particleSystem.imageColumns))
                {
                    particleSystem.imageColumns = std::clamp(particleSystem.imageColumns, 1, 64);
                }
            }
            else if (field.name == "imageRows")
            {
                if (TakeWholeNumber(field, particleSystem.imageRows))
                {
                    particleSystem.imageRows = std::clamp(particleSystem.imageRows, 1, 64);
                }
            }
            else if (field.name == "litAcross")
            {
                particleSystem.litAcross = field.toggle;
            }
            else if (field.name == "litSixWays")
            {
                particleSystem.litSixWays = field.toggle;
            }
            else if (field.name == "ofGround")
            {
                particleSystem.ofGround = field.toggle;
            }
            else if (field.name == "motion")
            {
                if (!field.toggle)
                {
                    particleSystem.motion.reset();
                }
                else if (!particleSystem.motion.has_value())
                {
                    particleSystem.motion = ParticleMotion();
                }
            }
            else if (particleSystem.mode == "puff" && particleSystem.motion.has_value() &&
                     ParticleMotionFields::Find(field.name) != nullptr)
            {
                TakeParticleMotionField(field, particleSystem.motion.value());
            }
            else
            {
                TakeMeshRendererField(field, particleSystem.meshRenderer);
            }
        }
    }
    else if (component.type == kAnimatorType && entity.animator.has_value())
    {
        AnimatorSpec& animator = entity.animator.value();
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "clip")
            {
                animator.clip = field.text;
            }
            else if (field.name == "speed")
            {
                TakeNumber(field, -kMostClipSpeed, kMostClipSpeed, animator.speed);
            }
            else if (field.name == "loop")
            {
                animator.loop = field.toggle;
            }
        }
    }
    else if (component.type == kSpriteRendererType && entity.spriteRenderer.has_value())
    {
        SpriteRendererSpec& spriteRenderer = entity.spriteRenderer.value();
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "sprite" && !field.text.empty())
            {
                spriteRenderer.sprite = field.text;
            }
            else if (field.name == "color" && IsReadableColor(field.text))
            {
                spriteRenderer.colorHex = field.text;
            }
            else if (field.name == "opacity")
            {
                TakeNumber(field, 0.0f, 1.0f, spriteRenderer.opacity);
            }
            else if (field.name == "cornerRadius")
            {
                TakeNumber(field, 0.0f, 1.0f, spriteRenderer.cornerRadius);
            }
            else if (field.name == "startDegrees")
            {
                TakeNumber(field, -100000.0f, 100000.0f, spriteRenderer.startDegrees);
            }
            else if (field.name == "endDegrees")
            {
                TakeNumber(field, -100000.0f, 100000.0f, spriteRenderer.endDegrees);
            }
            else if (field.name == "thickness")
            {
                TakeNumber(field, 0.001f, 1.0f, spriteRenderer.thickness);
            }
            else if (field.name == "outlineWidth")
            {
                TakeNumber(field, 0.0f, 1.0f, spriteRenderer.outlineWidth);
            }
            else if (field.name == "outlineColor" && IsReadableColor(field.text))
            {
                spriteRenderer.outlineColorHex = field.text;
            }
            else if (field.name == "fill")
            {
                spriteRenderer.fill = field.toggle;
            }
            else if (field.name == "softness")
            {
                TakeNumber(field, 0.0f, 1.0f, spriteRenderer.softness);
            }
            else if (field.name == "backdropBlur")
            {
                TakeNumber(field, 0.0f, 10.0f, spriteRenderer.backdropBlur);
            }
            else if (field.name == "layer" && (field.text == "world" || field.text == "ui"))
            {
                spriteRenderer.layer = field.text;
            }
            else if (field.name == "order")
            {
                TakeWholeNumber(field, spriteRenderer.order);
            }
        }
    }
    else if (component.type == kTextRendererType && entity.textRenderer.has_value())
    {
        TextRendererSpec& textRenderer = entity.textRenderer.value();
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "text")
            {
                textRenderer.text = field.text;
            }
            else if (field.name == "color" && IsReadableColor(field.text))
            {
                textRenderer.colorHex = field.text;
            }
            else if (field.name == "size" && std::isfinite(field.number) && field.number > 0.0f)
            {
                textRenderer.size = field.number;
            }
            else if (field.name == "align" && (field.text == "left" || field.text == "center" || field.text == "right"))
            {
                textRenderer.align = field.text;
            }
            else if (field.name == "font")
            {
                textRenderer.font = field.text;
            }
            else if (field.name == "opacity")
            {
                TakeNumber(field, 0.0f, 1.0f, textRenderer.opacity);
            }
            else if (field.name == "layer" && (field.text == "world" || field.text == "ui"))
            {
                textRenderer.layer = field.text;
            }
            else if (field.name == "order")
            {
                TakeWholeNumber(field, textRenderer.order);
            }
            else if (field.name == "letterSpacing")
            {
                TakeNumber(field, -1.0f, 4.0f, textRenderer.letterSpacing);
            }
            else if (field.name == "tabularFigures")
            {
                textRenderer.tabularFigures = field.toggle;
            }
            else if (field.name == "softness")
            {
                TakeNumber(field, 0.0f, 0.125f, textRenderer.softness);
            }
        }
    }
    else if (component.type == kColliderType && entity.collider.has_value())
    {
        const float largest = std::numeric_limits<float>::max();
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "shape")
            {
                if (field.text == "box" || field.text == "sphere" || field.text == "capsule" || field.text == "cylinder" ||
                    field.text == "convexHull" || field.text == "mesh" || field.text == "heightfield")
                {
                    entity.collider->shape = field.text;
                }
            }
            else if (field.name == "sizeX")
            {
                TakeNumber(field, 0.001f, largest, entity.collider->sizeX);
            }
            else if (field.name == "sizeY")
            {
                TakeNumber(field, 0.001f, largest, entity.collider->sizeY);
            }
            else if (field.name == "sizeZ")
            {
                TakeNumber(field, 0.001f, largest, entity.collider->sizeZ);
            }
            else if (field.name == "centerX")
            {
                TakeNumber(field, -largest, largest, entity.collider->centerX);
            }
            else if (field.name == "centerY")
            {
                TakeNumber(field, -largest, largest, entity.collider->centerY);
            }
            else if (field.name == "centerZ")
            {
                TakeNumber(field, -largest, largest, entity.collider->centerZ);
            }
            else if (field.name == "friction")
            {
                TakeNumber(field, 0.0f, largest, entity.collider->friction);
            }
            else if (field.name == "restitution")
            {
                TakeNumber(field, 0.0f, 1.0f, entity.collider->restitution);
            }
            else if (field.name == "mesh")
            {
                entity.collider->mesh = field.text;
            }
            else if (field.name == "isTrigger")
            {
                entity.collider->isTrigger = field.toggle;
            }
            else if (field.name == "layer")
            {
                entity.collider->layer = (field.text == "Default") ? std::string() : field.text;
            }
        }
    }
    else if (component.type == kRigidbodyType && entity.rigidbody.has_value())
    {
        const float largest = std::numeric_limits<float>::max();
        RigidbodySpec& rigidbody = entity.rigidbody.value();
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "mass" && std::isfinite(field.number) && field.number > 0.0f)
            {
                rigidbody.mass = field.number;
            }
            else if (field.name == "velocityX")
            {
                TakeNumber(field, -largest, largest, rigidbody.velocityX);
            }
            else if (field.name == "velocityY")
            {
                TakeNumber(field, -largest, largest, rigidbody.velocityY);
            }
            else if (field.name == "velocityZ")
            {
                TakeNumber(field, -largest, largest, rigidbody.velocityZ);
            }
            else if (field.name == "angularVelocityX")
            {
                TakeNumber(field, -largest, largest, rigidbody.angularVelocityX);
            }
            else if (field.name == "angularVelocityY")
            {
                TakeNumber(field, -largest, largest, rigidbody.angularVelocityY);
            }
            else if (field.name == "angularVelocityZ")
            {
                TakeNumber(field, -largest, largest, rigidbody.angularVelocityZ);
            }
            else if (field.name == "collisionDetection")
            {
                if (field.text == "discrete" || field.text == "continuous")
                {
                    rigidbody.collisionDetection = field.text;
                }
            }
            else if (field.name == "linearDamping")
            {
                TakeNumber(field, 0.0f, largest, rigidbody.linearDamping);
            }
            else if (field.name == "angularDamping")
            {
                TakeNumber(field, 0.0f, largest, rigidbody.angularDamping);
            }
            else if (field.name == "isKinematic")
            {
                rigidbody.isKinematic = field.toggle;
            }
            else if (field.name == "useGravity")
            {
                rigidbody.useGravity = field.toggle;
            }
            else if (field.name == "freezePositionX")
            {
                rigidbody.freezePositionX = field.toggle;
            }
            else if (field.name == "freezePositionY")
            {
                rigidbody.freezePositionY = field.toggle;
            }
            else if (field.name == "freezePositionZ")
            {
                rigidbody.freezePositionZ = field.toggle;
            }
            else if (field.name == "freezeRotationX")
            {
                rigidbody.freezeRotationX = field.toggle;
            }
            else if (field.name == "freezeRotationY")
            {
                rigidbody.freezeRotationY = field.toggle;
            }
            else if (field.name == "freezeRotationZ")
            {
                rigidbody.freezeRotationZ = field.toggle;
            }
            else if (field.name == "interpolate")
            {
                rigidbody.interpolate = field.toggle;
            }
        }
    }
    else if (component.type == kVehicleType && entity.vehicle.has_value())
    {
        const float largest = std::numeric_limits<float>::max();
        VehicleSpec& vehicle = entity.vehicle.value();
        for (const ComponentField& field : component.fields)
        {
            for (const SpecNumber<VehicleSpec>& number : VehicleSpec::Numbers())
            {
                if (field.name == number.name)
                {
                    // A centre of mass may be either side of the shape's.
                    bool isAnOffset = std::string(number.name).rfind("centerOfMass", 0) == 0;
                    TakeNumber(field, isAnOffset ? -largest : 0.0f, largest, vehicle.*number.field);
                }
            }
        }
    }
    else if (component.type == kWheelType && entity.wheel.has_value())
    {
        const float largest = std::numeric_limits<float>::max();
        WheelSpec& wheel = entity.wheel.value();
        for (const ComponentField& field : component.fields)
        {
            for (const SpecNumber<WheelSpec>& number : WheelSpec::Numbers())
            {
                if (field.name == number.name)
                {
                    // Below 0 a hand brake is the one a wheel always had.
                    bool mayBeBelowNone = std::string(number.name) == "handBrake";
                    TakeNumber(field, mayBeBelowNone ? -1.0f : 0.0f, largest, wheel.*number.field);
                }
            }
            if (field.name == "steers")
            {
                wheel.steers = field.toggle;
            }
            else if (field.name == "drives")
            {
                wheel.drives = field.toggle;
            }
        }
    }
    else if (component.type == kCharacterControllerType && entity.characterController.has_value())
    {
        const float largest = std::numeric_limits<float>::max();
        CharacterControllerSpec& character = entity.characterController.value();
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "slopeLimit")
            {
                TakeNumber(field, 0.0f, 89.0f, character.slopeLimit);
            }
            else if (field.name == "stepHeight")
            {
                TakeNumber(field, 0.0f, largest, character.stepHeight);
            }
            else if (field.name == "mass")
            {
                TakeNumber(field, 0.001f, largest, character.mass);
            }
            else if (field.name == "pushForce")
            {
                TakeNumber(field, 0.0f, largest, character.pushForce);
            }
            else if (field.name == "useGravity")
            {
                character.useGravity = field.toggle;
            }
            else if (field.name == "layer")
            {
                character.layer = field.text;
            }
            else if (field.name == "bodyLayer")
            {
                character.bodyLayer = field.text;
            }
        }
    }
    else if (component.type == kJointType && entity.joint.has_value())
    {
        const float largest = std::numeric_limits<float>::max();
        JointSpec& joint = entity.joint.value();
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "kind")
            {
                if (field.text == "fixed" || field.text == "hinge" || field.text == "slider" ||
                    field.text == "distance" || field.text == "ball")
                {
                    joint.kind = field.text;
                }
            }
            else if (field.name == "connectedTo")
            {
                joint.connectedTo = field.text;
            }
            else if (field.name == "hasLimits")
            {
                joint.hasLimits = field.toggle;
            }
            else if (field.name == "anchorX")
            {
                TakeNumber(field, -largest, largest, joint.anchorX);
            }
            else if (field.name == "anchorY")
            {
                TakeNumber(field, -largest, largest, joint.anchorY);
            }
            else if (field.name == "anchorZ")
            {
                TakeNumber(field, -largest, largest, joint.anchorZ);
            }
            else if (field.name == "axisX")
            {
                TakeNumber(field, -largest, largest, joint.axisX);
            }
            else if (field.name == "axisY")
            {
                TakeNumber(field, -largest, largest, joint.axisY);
            }
            else if (field.name == "axisZ")
            {
                TakeNumber(field, -largest, largest, joint.axisZ);
            }
            else if (field.name == "connectedAnchorX")
            {
                TakeNumber(field, -largest, largest, joint.connectedAnchorX);
            }
            else if (field.name == "connectedAnchorY")
            {
                TakeNumber(field, -largest, largest, joint.connectedAnchorY);
            }
            else if (field.name == "connectedAnchorZ")
            {
                TakeNumber(field, -largest, largest, joint.connectedAnchorZ);
            }
            else if (field.name == "minimum")
            {
                TakeNumber(field, -largest, largest, joint.minimum);
            }
            else if (field.name == "maximum")
            {
                TakeNumber(field, -largest, largest, joint.maximum);
            }
            else if (field.name == "swingAside")
            {
                TakeNumber(field, 0.0f, 180.0f, joint.swingAside);
            }
            else if (field.name == "swingUp")
            {
                TakeNumber(field, 0.0f, 180.0f, joint.swingUp);
            }
            else if (field.name == "motorSpeed")
            {
                TakeNumber(field, -largest, largest, joint.motorSpeed);
            }
            else if (field.name == "motorForce")
            {
                TakeNumber(field, -largest, largest, joint.motorForce);
            }
            else if (field.name == "spring")
            {
                TakeNumber(field, -largest, largest, joint.spring);
            }
            else if (field.name == "damping")
            {
                TakeNumber(field, -largest, largest, joint.damping);
            }
        }
    }
    else if (component.type == kCameraType && entity.camera.has_value())
    {
        // The near plane in front of the camera and short of the far one, and
        // the far one beyond it: either way round there is nothing to draw.
        CameraSpec& camera = entity.camera.value();
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "fieldOfView")
            {
                TakeNumber(field, kMinimumFieldOfView, kMaximumFieldOfView, camera.fieldOfView);
            }
            else if (field.name == "near" && std::isfinite(field.number) && field.number > 0.0f &&
                     field.number < camera.farPlane)
            {
                camera.nearPlane = field.number;
            }
            else if (field.name == "far" && std::isfinite(field.number) && field.number > camera.nearPlane)
            {
                camera.farPlane = field.number;
            }
            else if ((field.name == "feedWidth" || field.name == "feedHeight") && std::isfinite(field.number))
            {
                // Whole pixels, none to the most a feed is drawn at.
                int side = static_cast<int>(std::lround(
                    std::clamp(field.number, 0.0f, static_cast<float>(World::MaximumCameraFeedSide))));
                (field.name == "feedWidth" ? camera.feedWidth : camera.feedHeight) = side;
            }
            else if (field.name == "feedLook" && (field.text.empty() || field.text == "cctv"))
            {
                camera.feedLook = field.text;
            }
        }
    }
    else if (component.type == kLightType && entity.light.has_value())
    {
        // A cone of no more than a half turn, and its full-strength part
        // within it.
        LightSpec& light = entity.light.value();
        const float largest = std::numeric_limits<float>::max();
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "kind" && (field.text == "point" || field.text == "spot"))
            {
                light.kind = field.text;
            }
            else if (field.name == "color" && IsReadableColor(field.text) && !field.text.empty())
            {
                light.colorHex = field.text;
            }
            else if (field.name == "intensity")
            {
                TakeNumber(field, 0.0f, largest, light.intensity);
            }
            else if (field.name == "range" && std::isfinite(field.number) && field.number > 0.0f)
            {
                light.range = field.number;
            }
            else if (field.name == "spotAngle")
            {
                TakeNumber(field, 1.0f, 179.0f, light.spotAngle);
                light.innerSpotAngle = std::min(light.innerSpotAngle, light.spotAngle);
            }
            else if (field.name == "innerSpotAngle")
            {
                TakeNumber(field, 0.0f, light.spotAngle, light.innerSpotAngle);
            }
            else if (field.name == "castsShadows")
            {
                light.castsShadows = field.toggle;
            }
        }
    }
    else if (component.type == kDecalType && entity.decal.has_value())
    {
        DecalSpec& decal = entity.decal.value();
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "image")
            {
                decal.image = field.text;
            }
            else if (field.name == "color" && IsReadableColor(field.text) && !field.text.empty())
            {
                decal.colorHex = field.text;
            }
            else if (field.name == "opacity")
            {
                TakeNumber(field, 0.0f, 1.0f, decal.opacity);
            }
            else if (field.name == "roughness")
            {
                TakeNumber(field, 0.0f, 1.0f, decal.roughness);
            }
            else if (field.name == "wear")
            {
                TakeNumber(field, 0.0f, 1.0f, decal.wear);
            }
            else if (field.name == "reach")
            {
                TakeNumber(field, 0.001f, 100.0f, decal.reach);
            }
            else if (field.name == "surface")
            {
                decal.surface = field.text;
            }
            else if (field.name == "order")
            {
                TakeWholeNumber(field, decal.order);
            }
        }
    }
    else if (component.type == kBehaviourType)
    {
        // Its name only to put a removed behaviour back: the code is the
        // project's. Its fields by name; one the entity does not have
        // yet is added after the rest, which is how an undo of removing the
        // component brings them back in their order.
        for (const ComponentField& field : component.fields)
        {
            if (field.name == "name")
            {
                entity.behaviourName = field.text;
                continue;
            }

            std::string valueJson = BehaviourFieldValue(field);
            if (valueJson.empty())
            {
                continue;
            }
            auto existing = std::find_if(entity.behaviourFields.begin(), entity.behaviourFields.end(),
                                         [&field](const BehaviourField& behaviourField)
                                         {
                                             return behaviourField.name == field.name;
                                         });
            if (existing != entity.behaviourFields.end())
            {
                // The inspector hands back every row with each change; one it
                // shows as it was keeps the JSON it came from, so a number a
                // float cannot hold exactly is not rewritten by an edit of
                // another field.
                ComponentField shown = BehaviourFieldRow(*existing);
                bool isUnchanged = shown.kind == field.kind && shown.number == field.number &&
                                   shown.toggle == field.toggle && shown.text == field.text;
                if (!isUnchanged)
                {
                    existing->valueJson = valueJson;
                }
            }
            else
            {
                entity.behaviourFields.push_back(BehaviourField{field.name, valueJson});
            }
        }
        if (entity.behaviourName.empty())
        {
            entity.behaviourFields.clear();
        }
    }
    else
    {
        return false;
    }

    sceneService->WriteAuthoredComponents(name, entity);
    MarkEdited();
    OnAuthoredSceneChanged();
    return true;
}

bool SceneGame::AddComponent(const std::string& name, const std::string& type)
{
    SceneService* sceneService = scene.get();
    EntitySpec entity;
    if (!sceneService->ReadEntityComponents(name, entity))
    {
        return false;
    }

    if (type == kMeshRendererType && !entity.meshRenderer.has_value())
    {
        entity.meshRenderer = MeshRendererSpec();
    }
    else if (type == kSpriteRendererType && !entity.spriteRenderer.has_value())
    {
        entity.spriteRenderer = SpriteRendererSpec();
    }
    else if (type == kTextRendererType && !entity.textRenderer.has_value())
    {
        entity.textRenderer = TextRendererSpec();
    }
    else if (type == kParticleSystemType && !entity.particleSystem.has_value())
    {
        entity.particleSystem = ParticleSystemSpec();
    }
    // A layer whole on its ground, in the look's defaults: white and matte,
    // which its rows then make sand or snow.
    else if (type == kGroundLayerType && !entity.groundLayer.has_value())
    {
        entity.groundLayer = GroundLayerLook();
    }
    // Playing the first clip its mesh has, or its rest pose with none.
    else if (type == kAnimatorType && !entity.animator.has_value())
    {
        entity.animator = AnimatorSpec();
        if (entity.meshRenderer.has_value())
        {
            std::shared_ptr<const MeshRig> rig = Contexts::Get<AssetService>()->RigForName(entity.meshRenderer->mesh);
            if (rig != nullptr && !rig->clips.empty())
            {
                entity.animator->clip = rig->clips.front().name;
            }
        }
    }
    else if (type == kColliderType && !entity.collider.has_value())
    {
        entity.collider = ColliderSpec();
    }
    else if (type == kRigidbodyType && !entity.rigidbody.has_value())
    {
        entity.rigidbody = RigidbodySpec();
    }
    else if (type == kJointType && !entity.joint.has_value())
    {
        entity.joint = JointSpec();
    }
    else if (type == kCharacterControllerType && !entity.characterController.has_value())
    {
        entity.characterController = CharacterControllerSpec();
    }
    else if (type == kVehicleType && !entity.vehicle.has_value())
    {
        entity.vehicle = VehicleSpec();
    }
    else if (type == kWheelType && !entity.wheel.has_value())
    {
        entity.wheel = WheelSpec();
    }
    else if (type == kCameraType && !entity.camera.has_value())
    {
        entity.camera = CameraSpec();
    }
    else if (type == kLightType && !entity.light.has_value())
    {
        entity.light = LightSpec();
    }
    else if (type == kDecalType && !entity.decal.has_value())
    {
        entity.decal = DecalSpec();
    }
    else if (type == kBehaviourType && entity.behaviourName.empty())
    {
        // A behaviour is nothing until it has a name, which a write gives it:
        // there is nothing to make yet.
        return true;
    }
    else
    {
        return false;
    }

    sceneService->WriteAuthoredComponents(name, entity);
    MarkEdited();
    OnAuthoredSceneChanged();
    return true;
}

bool SceneGame::RemoveComponent(const std::string& name, const std::string& type)
{
    SceneService* sceneService = scene.get();
    EntitySpec entity;
    if (!sceneService->ReadEntityComponents(name, entity))
    {
        return false;
    }

    bool hadIt = false;
    if (type == kMeshRendererType)
    {
        hadIt = entity.meshRenderer.has_value();
        entity.meshRenderer.reset();
    }
    else if (type == kSpriteRendererType)
    {
        hadIt = entity.spriteRenderer.has_value();
        entity.spriteRenderer.reset();
    }
    else if (type == kTextRendererType)
    {
        hadIt = entity.textRenderer.has_value();
        entity.textRenderer.reset();
    }
    else if (type == kParticleSystemType)
    {
        hadIt = entity.particleSystem.has_value();
        entity.particleSystem.reset();
    }
    else if (type == kAnimatorType)
    {
        hadIt = entity.animator.has_value();
        entity.animator.reset();
    }
    else if (type == kGroundLayerType)
    {
        hadIt = entity.groundLayer.has_value();
        entity.groundLayer.reset();
    }
    else if (type == kColliderType)
    {
        hadIt = entity.collider.has_value();
        entity.collider.reset();
    }
    else if (type == kRigidbodyType)
    {
        hadIt = entity.rigidbody.has_value();
        entity.rigidbody.reset();
    }
    else if (type == kJointType)
    {
        hadIt = entity.joint.has_value();
        entity.joint.reset();
    }
    else if (type == kCharacterControllerType)
    {
        hadIt = entity.characterController.has_value();
        entity.characterController.reset();
    }
    else if (type == kVehicleType)
    {
        hadIt = entity.vehicle.has_value();
        entity.vehicle.reset();
    }
    else if (type == kWheelType)
    {
        hadIt = entity.wheel.has_value();
        entity.wheel.reset();
    }
    else if (type == kCameraType)
    {
        hadIt = entity.camera.has_value();
        entity.camera.reset();
    }
    else if (type == kLightType)
    {
        hadIt = entity.light.has_value();
        entity.light.reset();
    }
    else if (type == kDecalType)
    {
        hadIt = entity.decal.has_value();
        entity.decal.reset();
    }
    else if (type == kBehaviourType)
    {
        hadIt = !entity.behaviourName.empty();
        entity.behaviourName.clear();
        entity.behaviourFields.clear();
    }

    if (!hadIt)
    {
        return false;
    }

    sceneService->WriteAuthoredComponents(name, entity);
    MarkEdited();
    OnAuthoredSceneChanged();
    return true;
}

bool SceneGame::ReadInterpolatedCamera(glm::mat4& outView, glm::mat4& outProjection) const
{
    // The scene's camera asks (photoreal.md M7b), and the Game view drew the
    // last frame through it.
    if (!scene->AuthoredScene().environment.cameraFrameInterpolation || renderer == nullptr ||
        !renderer->LastView().isValid)
    {
        return false;
    }
    outView = renderer->LastView().view;
    outProjection = renderer->LastView().projection;
    return true;
}

bool SceneGame::ReadDrawnCamera(glm::mat4& outView, glm::mat4& outProjection) const
{
    if (renderer == nullptr || !renderer->LastView().isValid)
    {
        return false;
    }
    outView = renderer->LastView().view;
    outProjection = renderer->LastView().projection;
    return true;
}

bool SceneGame::ReadEnvironment(std::vector<ComponentField>& outFields) const
{
    const EnvironmentSpec& environment = scene->AuthoredScene().environment;
    outFields.clear();
    outFields.push_back(ColorField("skyColor", environment.skyColorHex));

    // Whether the scene asks to be path traced (path-tracing.md D3).
    ComponentField lighting;
    lighting.name = "lighting";
    lighting.kind = ComponentField::Kind::Choice;
    lighting.text = SceneLightingName(environment.lighting);
    lighting.choices = {SceneLightingName(SceneLighting::Raster), SceneLightingName(SceneLighting::PathTraced)};
    outFields.push_back(lighting);

    // Which sky, a colour or an atmosphere's (photoreal.md M2a), and the
    // camera's exposure value that a physical one is seen at.
    ComponentField sky;
    sky.name = "sky";
    sky.kind = ComponentField::Kind::Choice;
    sky.text = environment.hasPhysicalSky ? "physical" : "color";
    sky.choices = {"color", "physical"};
    outFields.push_back(sky);
    outFields.push_back(NumberField("ev100", environment.cameraEv100));
    // The air's distance scale (photoreal.md M6a).
    outFields.push_back(NumberField("distanceScale", environment.skyDistanceScale));
    // A stylised horizon (Sands E33): whether the sky has one, and its
    // colour, amount and height, which it keeps while it has none.
    outFields.push_back(ToggleField("skyHorizon", environment.hasSkyHorizon));
    outFields.push_back(ColorField("skyHorizonColor", environment.skyHorizonColorHex));
    outFields.push_back(NumberField("skyHorizonAmount", environment.skyHorizonAmount));
    outFields.push_back(NumberField("skyHorizonDegrees", environment.skyHorizonDegrees));
    // A painted sky (Sands E44): whether the sky has one, and its colours and
    // numbers, which it keeps while it has none.
    outFields.push_back(ToggleField("skyPaint", environment.hasSkyPaint));
    outFields.push_back(ColorField("skyPaintZenith", environment.skyPaintZenithHex));
    outFields.push_back(ColorField("skyPaintMiddle", environment.skyPaintMiddleHex));
    outFields.push_back(NumberField("skyPaintMiddleDegrees", environment.skyPaintMiddleDegrees));
    outFields.push_back(ColorField("skyPaintHorizon", environment.skyPaintHorizonHex));
    outFields.push_back(NumberField("skyPaintAmount", environment.skyPaintAmount));
    outFields.push_back(NumberField("skyPaintGlow", environment.skyPaintGlow));
    outFields.push_back(NumberField("skyPaintGlowDegrees", environment.skyPaintGlowDegrees));
    outFields.push_back(NumberField("skyPaintBrightness", environment.skyPaintBrightness));
    // Stars (Sands E46): whether the sky has them, and their amount and
    // density, which it keeps while it has none.
    outFields.push_back(ToggleField("skyStars", environment.hasSkyStars));
    outFields.push_back(NumberField("skyStarsAmount", environment.skyStarsAmount));
    outFields.push_back(NumberField("skyStarsDensity", environment.skyStarsDensity));
    outFields.push_back(NumberField("skyStarsSize", environment.skyStarsSize));
    // A Milky Way and a moon, each with what it keeps while the sky has none.
    outFields.push_back(ToggleField("skyMilkyWay", environment.hasSkyMilkyWay));
    outFields.push_back(NumberField("skyMilkyWayAmount", environment.skyMilkyWayAmount));
    outFields.push_back(ColorField("skyMilkyWayColor", environment.skyMilkyWayColorHex));
    outFields.push_back(ColorField("skyMilkyWayHeart", environment.skyMilkyWayHeartHex));
    outFields.push_back(NumberField("skyMilkyWayDegrees", environment.skyMilkyWayDegrees));
    outFields.push_back(NumberField("skyMilkyWayHeight", environment.skyMilkyWayHeight));
    outFields.push_back(NumberField("skyMilkyWayToward", environment.skyMilkyWayToward));
    outFields.push_back(ToggleField("skyMoon", environment.hasSkyMoon));
    outFields.push_back(NumberField("skyMoonAmount", environment.skyMoonAmount));
    outFields.push_back(NumberField("skyMoonHour", environment.skyMoonHour));
    outFields.push_back(NumberField("skyMoonDayOfYear", environment.skyMoonDayOfYear));
    outFields.push_back(NumberField("skyMoonDegrees", environment.skyMoonDegrees));
    outFields.push_back(ColorField("skyMoonColor", environment.skyMoonColorHex));
    outFields.push_back(ColorField("skyMoonShade", environment.skyMoonShadeHex));
    outFields.push_back(NumberField("skyMoonBrightness", environment.skyMoonBrightness));
    outFields.push_back(NumberField("skyMoonGlow", environment.skyMoonGlow));
    outFields.push_back(NumberField("skyMoonGlowDegrees", environment.skyMoonGlowDegrees));
    // A grain in the sky (Sands E66e).
    outFields.push_back(NumberField("skyGrain", environment.skyGrain));
    outFields.push_back(NumberField("skyGrainPixels", environment.skyGrainPixels));
    // The sun by the hour (M6a): whether the scene names one, and its four
    // numbers, which it keeps while it names none.
    outFields.push_back(ToggleField("sunTime", environment.hasSunTime));
    outFields.push_back(NumberField("hour", environment.sunHour));
    outFields.push_back(NumberField("latitude", environment.sunLatitude));
    outFields.push_back(NumberField("dayOfYear", environment.sunDayOfYear));
    outFields.push_back(NumberField("north", environment.sunNorth));

    // The camera (photoreal.md M2b).
    outFields.push_back(ToggleField("autoExposure", environment.cameraAutoExposure));
    outFields.push_back(NumberField("exposureCompensation", environment.cameraExposureCompensation));
    outFields.push_back(NumberField("ev100Min", environment.cameraEv100Min));
    ComponentField toneMapping;
    toneMapping.name = "toneMapping";
    toneMapping.kind = ComponentField::Kind::Choice;
    toneMapping.text = environment.cameraToneMapping.empty() ? "rollOff" : environment.cameraToneMapping;
    toneMapping.choices = {"rollOff", "agx"};
    outFields.push_back(toneMapping);
    // AgX's brightness in the light's own colour (Sands E31).
    outFields.push_back(NumberField("keepColor", environment.cameraKeepColor));
    outFields.push_back(NumberField("bloom", environment.cameraBloom));
    outFields.push_back(NumberField("lampBloom", environment.cameraLampBloom));
    // A fine grain over the picture (Sands E66a).
    outFields.push_back(NumberField("grain", environment.cameraGrain));
    outFields.push_back(NumberField("grainSize", environment.cameraGrainSize));
    // An ink line round what stands (Sands E66c).
    outFields.push_back(NumberField("ink", environment.cameraInk));
    outFields.push_back(NumberField("inkPixels", environment.cameraInkPixels));
    outFields.push_back(NumberField("inkReach", environment.cameraInkReach));
    outFields.push_back(NumberField("inkCrease", environment.cameraInkCrease));
    outFields.push_back(ToggleField("frameInterpolation", environment.cameraFrameInterpolation));

    // The camera's look and the light's colours (Sands E27). An empty colour
    // is none, as the sky's is.
    outFields.push_back(NumberField("lookContrast", environment.cameraLookContrast));
    outFields.push_back(NumberField("lookSaturation", environment.cameraLookSaturation));
    outFields.push_back(ColorField("lookShadows", environment.cameraLookShadowsHex));
    outFields.push_back(NumberField("lookShadowsAmount", environment.cameraLookShadowsAmount));
    outFields.push_back(ColorField("lookHighlights", environment.cameraLookHighlightsHex));
    outFields.push_back(NumberField("lookHighlightsAmount", environment.cameraLookHighlightsAmount));
    outFields.push_back(ColorField("bounceColor", environment.bounceColorHex));
    outFields.push_back(ColorField("shadeColor", environment.shadeColorHex));
    outFields.push_back(NumberField("shadeAmount", environment.shadeAmount));
    outFields.push_back(ColorField("sunEdgeColor", environment.sunEdgeColorHex));
    outFields.push_back(NumberField("sunEdgeWidth", environment.sunEdgeWidth));
    // A stylised light (Sands E28).
    outFields.push_back(ToggleField("cel", environment.hasCel));
    outFields.push_back(NumberField("celEdge", environment.celEdge));
    outFields.push_back(NumberField("celWidth", environment.celWidth));
    outFields.push_back(NumberField("celAmount", environment.celAmount));
    outFields.push_back(NumberField("celBands", environment.celBands));
    outFields.push_back(NumberField("celShine", environment.celShine));
    outFields.push_back(NumberField("celNear", environment.celNearMetres));
    // The light through a ramp of designed colours (Sands E61b).
    outFields.push_back(ToggleField("lightRamp", environment.hasLightRamp));
    outFields.push_back(ColorField("lightRampShade", environment.lightRampShadeHex));
    outFields.push_back(ColorField("lightRampTurn", environment.lightRampTurnHex));
    outFields.push_back(ColorField("lightRampLit", environment.lightRampLitHex));
    outFields.push_back(NumberField("lightRampEdge", environment.lightRampEdge));
    outFields.push_back(NumberField("lightRampSoftness", environment.lightRampSoftness));
    outFields.push_back(NumberField("lightRampAmount", environment.lightRampAmount));
    outFields.push_back(NumberField("lightRampHighlight", environment.lightRampHighlight));
    // A grain in the ramp's shade (Sands E66d).
    outFields.push_back(NumberField("lightRampGrain", environment.lightRampGrain));
    outFields.push_back(NumberField("lightRampGrainPixels", environment.lightRampGrainPixels));
    // What stands painted (Sands E61d).
    outFields.push_back(ToggleField("meshPaint", environment.hasMeshPaint));
    outFields.push_back(NumberField("meshPaintStrokes", environment.meshPaintStrokes));
    outFields.push_back(NumberField("meshPaintStrokeMetres", environment.meshPaintStrokeMetres));
    outFields.push_back(NumberField("meshPaintEdges", environment.meshPaintEdges));
    outFields.push_back(NumberField("meshPaintFlatten", environment.meshPaintFlatten));
    outFields.push_back(NumberField("meshPaintReach", environment.meshPaintReach));
    outFields.push_back(NumberField("fillStrength", environment.fillStrength));
    // What stands' own light (Sands E107).
    outFields.push_back(NumberField("standingFill", environment.standingFill));
    outFields.push_back(ColorField("standingShadeColor", environment.standingShadeColorHex));
    outFields.push_back(NumberField("standingShadeAmount", environment.standingShadeAmount));
    // The sunlit ground's light on what stands.
    outFields.push_back(NumberField("standingBounce", environment.standingBounce));
    outFields.push_back(ColorField("standingBounceColor", environment.standingBounceColorHex));
    outFields.push_back(NumberField("standingBounceSides", environment.standingBounceSides));
    outFields.push_back(NumberField("standingBounceRise", environment.standingBounceRise));
    outFields.push_back(ToggleField("rim", environment.hasRim));
    outFields.push_back(ColorField("rimColor", environment.rimColorHex));
    outFields.push_back(NumberField("rimStrength", environment.rimStrength));
    outFields.push_back(NumberField("rimPower", environment.rimPower));
    // Weathering (realistic-look.md M1).
    outFields.push_back(ToggleField("weathering", environment.hasWeathering));
    outFields.push_back(ColorField("weatheringColor", environment.weatheringColorHex));
    outFields.push_back(NumberField("weatheringAmount", environment.weatheringAmount));
    // A gloss coat (realistic-look.md M1b).
    outFields.push_back(ToggleField("coat", environment.hasCoat));
    outFields.push_back(NumberField("coatAmount", environment.coatAmount));
    outFields.push_back(NumberField("coatRoughness", environment.coatRoughness));
    // Ambient occlusion (Sands E29).
    outFields.push_back(ToggleField("ambientOcclusion", environment.hasAmbientOcclusion));
    outFields.push_back(NumberField("ambientOcclusionRadius", environment.ambientOcclusionRadius));
    outFields.push_back(NumberField("ambientOcclusionStrength", environment.ambientOcclusionStrength));
    outFields.push_back(NumberField("ambientOcclusionDistance", environment.ambientOcclusionDistance));
    // The shadows' own sun and the sky in what is painted (Sands E30): whether
    // the shadows have a disk of their own, and its diameter, which is kept
    // while they have none.
    outFields.push_back(ToggleField("shadowDisk", environment.hasShadowAngularDiameter));
    outFields.push_back(NumberField("shadowAngularDiameter", environment.shadowAngularDiameter));
    outFields.push_back(NumberField("skyReflection", environment.skyReflection));
    // A haze over distance and a layer of clouds (Sands E35): whether the
    // scene has each, and their numbers, which they keep while it has none.
    outFields.push_back(ToggleField("haze", environment.hasHaze));
    outFields.push_back(ColorField("hazeColor", environment.hazeColorHex));
    outFields.push_back(NumberField("hazeAmount", environment.hazeAmount));
    outFields.push_back(NumberField("hazeStart", environment.hazeStart));
    outFields.push_back(NumberField("hazeDistance", environment.hazeDistance));
    outFields.push_back(NumberField("hazeDegrees", environment.hazeDegrees));
    // A tint over distance (Sands E44).
    outFields.push_back(ToggleField("distanceTint", environment.hasDistanceTint));
    outFields.push_back(ColorField("distanceTintColor", environment.distanceTintColorHex));
    outFields.push_back(NumberField("distanceTintAmount", environment.distanceTintAmount));
    outFields.push_back(NumberField("distanceTintStart", environment.distanceTintStart));
    outFields.push_back(NumberField("distanceTintDistance", environment.distanceTintDistance));
    outFields.push_back(NumberField("distanceTintFlatten", environment.distanceTintFlatten));
    // One air (Sands E89), in place of the two above where named.
    outFields.push_back(ToggleField("air", environment.hasAir));
    outFields.push_back(NumberField("airDensity", environment.airDensity));
    outFields.push_back(NumberField("airHeightMetres", environment.airHeightMetres));
    outFields.push_back(NumberField("airStart", environment.airStart));
    outFields.push_back(NumberField("airAmount", environment.airAmount));
    outFields.push_back(ColorField("airColor", environment.airColorHex));
    outFields.push_back(NumberField("airSky", environment.airSky));
    // A thin mist lying low (Sands, 2027-01-02).
    outFields.push_back(ToggleField("mist", environment.hasMist));
    outFields.push_back(NumberField("mistDensity", environment.mistDensity));
    outFields.push_back(NumberField("mistHeightMetres", environment.mistHeightMetres));
    outFields.push_back(NumberField("mistStart", environment.mistStart));
    outFields.push_back(NumberField("mistEnd", environment.mistEnd));
    outFields.push_back(NumberField("mistAmount", environment.mistAmount));
    outFields.push_back(ColorField("mistColor", environment.mistColorHex));
    outFields.push_back(NumberField("mistWisps", environment.mistWisps));
    outFields.push_back(ToggleField("clouds", environment.hasClouds));
    outFields.push_back(NumberField("cloudCover", environment.cloudCover));
    outFields.push_back(NumberField("cloudHeight", environment.cloudHeight));
    outFields.push_back(NumberField("cloudSize", environment.cloudSize));
    outFields.push_back(NumberField("cloudSoftness", environment.cloudSoftness));
    outFields.push_back(NumberField("cloudShadow", environment.cloudShadow));
    outFields.push_back(NumberField("cloudOffsetX", environment.cloudOffsetX));
    outFields.push_back(NumberField("cloudOffsetZ", environment.cloudOffsetZ));
    // Clouds drawn as a picture's (Sands E44): an empty colour is none, the
    // white of before.
    outFields.push_back(NumberField("cloudDetail", environment.cloudDetail));
    outFields.push_back(ColorField("cloudLitColor", environment.cloudLitColorHex));
    outFields.push_back(ColorField("cloudShadeColor", environment.cloudShadeColorHex));
    // Clouds drawn long (Sands E50).
    outFields.push_back(NumberField("cloudStretch", environment.cloudStretch));
    outFields.push_back(NumberField("cloudStretchAlongX", environment.cloudStretchAlongX));
    outFields.push_back(NumberField("cloudStretchAlongZ", environment.cloudStretchAlongZ));
    outFields.push_back(NumberField("cloudBend", environment.cloudBend));
    outFields.push_back(NumberField("cloudThickness", environment.cloudThickness));
    outFields.push_back(NumberField("cloudWisps", environment.cloudWisps));
    // Clouds as a volume (Sands E51): whether they are one, and its numbers.
    outFields.push_back(ToggleField("cloudVolume", environment.hasCloudVolume));
    outFields.push_back(NumberField("cloudTop", environment.cloudTop));
    outFields.push_back(NumberField("cloudContrast", environment.cloudContrast));
    outFields.push_back(NumberField("cloudWeatherSize", environment.cloudWeatherSize));
    outFields.push_back(NumberField("cloudDetailSize", environment.cloudDetailSize));
    outFields.push_back(NumberField("cloudKind", environment.cloudKind));
    outFields.push_back(NumberField("cloudDensity", environment.cloudDensity));
    outFields.push_back(NumberField("cloudErosion", environment.cloudErosion));
    outFields.push_back(NumberField("cloudCells", environment.cloudCells));
    outFields.push_back(NumberField("cloudForward", environment.cloudForward));
    outFields.push_back(NumberField("cloudAmbient", environment.cloudAmbient));
    outFields.push_back(NumberField("cloudPaint", environment.cloudPaint));
    outFields.push_back(NumberField("cloudPaintEdge", environment.cloudPaintEdge));
    outFields.push_back(NumberField("cloudPaintSoftness", environment.cloudPaintSoftness));
    outFields.push_back(NumberField("cloudStrokeStretch", environment.cloudStrokeStretch));
    outFields.push_back(NumberField("cloudPaintCrisp", environment.cloudPaintCrisp));
    outFields.push_back(NumberField("cloudHeaps", environment.cloudHeaps));
    outFields.push_back(NumberField("cloudHeapCover", environment.cloudHeapCover));
    outFields.push_back(NumberField("cloudHeapSize", environment.cloudHeapSize));
    // The world bent into a dome (WorldBend.h).
    outFields.push_back(ToggleField("worldBend", environment.hasWorldBend));
    outFields.push_back(NumberField("worldBendDegrees", environment.worldBendDegrees));
    outFields.push_back(NumberField("worldBendMetres", environment.worldBendMetres));
    // The heat's shimmer (Sands E38).
    outFields.push_back(ToggleField("heatShimmer", environment.hasHeatShimmer));
    outFields.push_back(NumberField("heatShimmerAmount", environment.heatShimmerAmount));
    outFields.push_back(NumberField("heatShimmerStart", environment.heatShimmerStart));
    outFields.push_back(NumberField("heatShimmerDegrees", environment.heatShimmerDegrees));
    outFields.push_back(NumberField("heatShimmerPhase", environment.heatShimmerPhase));
    // The heat's mirage (Sands E43).
    outFields.push_back(ToggleField("mirage", environment.hasMirage));
    outFields.push_back(NumberField("mirageAmount", environment.mirageAmount));
    outFields.push_back(NumberField("mirageDegrees", environment.mirageDegrees));
    outFields.push_back(NumberField("mirageStart", environment.mirageStart));
    outFields.push_back(NumberField("miragePatchMetres", environment.miragePatchMetres));
    outFields.push_back(NumberField("miragePhase", environment.miragePhase));
    // The sun's shafts (Sands).
    outFields.push_back(ToggleField("sunShafts", environment.hasSunShafts));
    outFields.push_back(NumberField("sunShaftsAmount", environment.sunShaftsAmount));
    outFields.push_back(ColorField("sunShaftsColor", environment.sunShaftsColorHex));
    outFields.push_back(NumberField("sunShaftsStart", environment.sunShaftsStart));
    outFields.push_back(NumberField("sunShaftsDistance", environment.sunShaftsDistance));
    return true;
}

bool SceneGame::WriteEnvironment(const std::vector<ComponentField>& fields)
{
    // Empty is a sky of its own no longer: the editor's scene background again.
    EnvironmentSpec environment = scene->AuthoredScene().environment;
    bool changed = false;
    for (const ComponentField& field : fields)
    {
        if (field.name == "skyColor" && (field.text.empty() || IsReadableColor(field.text)) &&
            field.text != environment.skyColorHex)
        {
            environment.skyColorHex = field.text;
            changed = true;
        }

        SceneLighting lighting = environment.lighting;
        if (field.name == "lighting" && SceneLightingFromName(field.text, lighting) &&
            lighting != environment.lighting)
        {
            environment.lighting = lighting;
            changed = true;
        }

        if (field.name == "sky" && (field.text == "color" || field.text == "physical") &&
            (field.text == "physical") != environment.hasPhysicalSky)
        {
            environment.hasPhysicalSky = (field.text == "physical");
            changed = true;
        }

        if (field.name == "autoExposure" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.cameraAutoExposure)
        {
            environment.cameraAutoExposure = field.toggle;
            changed = true;
        }
        if (field.name == "exposureCompensation" && std::isfinite(field.number) && field.number >= -10.0f &&
            field.number <= 10.0f && field.number != environment.cameraExposureCompensation)
        {
            environment.cameraExposureCompensation = field.number;
            changed = true;
        }
        if (field.name == "ev100Min" && std::isfinite(field.number) && field.number >= -4.0f &&
            field.number <= 17.0f && field.number != environment.cameraEv100Min)
        {
            environment.cameraEv100Min = field.number;
            changed = true;
        }
        if (field.name == "toneMapping" && (field.text == "rollOff" || field.text == "agx"))
        {
            std::string curve = (field.text == "agx") ? "agx" : "";
            if (curve != environment.cameraToneMapping)
            {
                environment.cameraToneMapping = curve;
                changed = true;
            }
        }
        // AgX's brightness in the light's own colour (E31), a share.
        if (field.name == "keepColor" && std::isfinite(field.number) && field.number >= 0.0f &&
            field.number <= 1.0f && field.number != environment.cameraKeepColor)
        {
            environment.cameraKeepColor = field.number;
            changed = true;
        }
        if (field.name == "cel" && field.kind == ComponentField::Kind::Toggle && field.toggle != environment.hasCel)
        {
            environment.hasCel = field.toggle;
            changed = true;
        }
        if (field.name == "meshPaint" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasMeshPaint)
        {
            environment.hasMeshPaint = field.toggle;
            changed = true;
        }
        if (field.name == "lightRamp" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasLightRamp)
        {
            environment.hasLightRamp = field.toggle;
            changed = true;
        }
        if (field.name == "rim" && field.kind == ComponentField::Kind::Toggle && field.toggle != environment.hasRim)
        {
            environment.hasRim = field.toggle;
            changed = true;
        }
        if (field.name == "weathering" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasWeathering)
        {
            environment.hasWeathering = field.toggle;
            changed = true;
        }
        if (field.name == "coat" && field.kind == ComponentField::Kind::Toggle && field.toggle != environment.hasCoat)
        {
            environment.hasCoat = field.toggle;
            changed = true;
        }
        if (field.name == "ambientOcclusion" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasAmbientOcclusion)
        {
            environment.hasAmbientOcclusion = field.toggle;
            changed = true;
        }
        // The shadows' own sun (E30): a diameter written gives them a disk of
        // their own, from a pinpoint's to a hand's breadth at arm's length,
        // and the toggle off gives them back to the sun's.
        if (field.name == "shadowDisk" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasShadowAngularDiameter)
        {
            environment.hasShadowAngularDiameter = field.toggle;
            changed = true;
        }
        if (field.name == "shadowAngularDiameter" && std::isfinite(field.number) && field.number >= 0.01f &&
            field.number <= 20.0f &&
            (field.number != environment.shadowAngularDiameter || !environment.hasShadowAngularDiameter))
        {
            environment.shadowAngularDiameter = field.number;
            environment.hasShadowAngularDiameter = true;
            changed = true;
        }
        if (field.name == "skyReflection" && std::isfinite(field.number) && field.number >= 0.0f &&
            field.number <= 4.0f && field.number != environment.skyReflection)
        {
            environment.skyReflection = field.number;
            changed = true;
        }
        if (field.name == "frameInterpolation" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.cameraFrameInterpolation)
        {
            environment.cameraFrameInterpolation = field.toggle;
            changed = true;
        }
        if (field.name == "bloom" && std::isfinite(field.number) && field.number >= 0.0f && field.number <= 1.0f &&
            field.number != environment.cameraBloom)
        {
            environment.cameraBloom = field.number;
            changed = true;
        }
        if (field.name == "lampBloom" && std::isfinite(field.number) && field.number >= 0.0f &&
            field.number <= 1.0f && field.number != environment.cameraLampBloom)
        {
            environment.cameraLampBloom = field.number;
            changed = true;
        }
        if (field.name == "grain" && std::isfinite(field.number) && field.number >= 0.0f && field.number <= 0.2f &&
            field.number != environment.cameraGrain)
        {
            environment.cameraGrain = field.number;
            changed = true;
        }
        if (field.name == "grainSize" && std::isfinite(field.number) && field.number >= 0.5f &&
            field.number <= 8.0f && field.number != environment.cameraGrainSize)
        {
            environment.cameraGrainSize = field.number;
            changed = true;
        }
        if (field.name == "ink" && std::isfinite(field.number) && field.number >= 0.0f && field.number <= 1.0f &&
            field.number != environment.cameraInk)
        {
            environment.cameraInk = field.number;
            changed = true;
        }
        if (field.name == "inkPixels" && std::isfinite(field.number) && field.number >= 0.5f &&
            field.number <= 4.0f && field.number != environment.cameraInkPixels)
        {
            environment.cameraInkPixels = field.number;
            changed = true;
        }
        if (field.name == "inkReach" && std::isfinite(field.number) && field.number >= 1.0f &&
            field.number <= 5000.0f && field.number != environment.cameraInkReach)
        {
            environment.cameraInkReach = field.number;
            changed = true;
        }
        if (field.name == "inkCrease" && std::isfinite(field.number) && field.number >= 0.0f &&
            field.number <= 1.0f && field.number != environment.cameraInkCrease)
        {
            environment.cameraInkCrease = field.number;
            changed = true;
        }

        if (field.name == "distanceScale" && std::isfinite(field.number) && field.number >= 0.0f &&
            field.number <= 1000.0f && field.number != environment.skyDistanceScale)
        {
            environment.skyDistanceScale = field.number;
            changed = true;
        }
        // A stylised horizon (E33): its toggle, or any of its three written,
        // which names it.
        if (field.name == "skyHorizon" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasSkyHorizon)
        {
            environment.hasSkyHorizon = field.toggle;
            changed = true;
        }
        if (field.name == "skyHorizonColor" && IsReadableColor(field.text) &&
            (field.text != environment.skyHorizonColorHex || !environment.hasSkyHorizon))
        {
            environment.skyHorizonColorHex = field.text;
            environment.hasSkyHorizon = true;
            changed = true;
        }
        if (field.name == "skyHorizonAmount" && std::isfinite(field.number) && field.number >= 0.0f &&
            field.number <= 1.0f && (field.number != environment.skyHorizonAmount || !environment.hasSkyHorizon))
        {
            environment.skyHorizonAmount = field.number;
            environment.hasSkyHorizon = true;
            changed = true;
        }
        if (field.name == "skyHorizonDegrees" && std::isfinite(field.number) && field.number >= 0.5f &&
            field.number <= 90.0f && (field.number != environment.skyHorizonDegrees || !environment.hasSkyHorizon))
        {
            environment.skyHorizonDegrees = field.number;
            environment.hasSkyHorizon = true;
            changed = true;
        }
        // A painted sky (E44): its toggle, or any of its own written, which
        // names it; each colour readable, each number in its own range.
        if (field.name == "skyPaint" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasSkyPaint)
        {
            environment.hasSkyPaint = field.toggle;
            changed = true;
        }
        // Stars (E46): their toggle, or either number written, which names
        // them.
        if (field.name == "skyStars" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasSkyStars)
        {
            environment.hasSkyStars = field.toggle;
            changed = true;
        }
        // A Milky Way and a moon: their toggles, or any of their own written,
        // which names them.
        if (field.name == "skyMilkyWay" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasSkyMilkyWay)
        {
            environment.hasSkyMilkyWay = field.toggle;
            changed = true;
        }
        if (field.name == "skyMoon" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasSkyMoon)
        {
            environment.hasSkyMoon = field.toggle;
            changed = true;
        }
        struct NightSkyColor
        {
            const char* name;
            std::string* value;
            bool* names;
        };
        for (const NightSkyColor& color :
             {NightSkyColor{"skyMilkyWayColor", &environment.skyMilkyWayColorHex, &environment.hasSkyMilkyWay},
              NightSkyColor{"skyMilkyWayHeart", &environment.skyMilkyWayHeartHex, &environment.hasSkyMilkyWay},
              NightSkyColor{"skyMoonColor", &environment.skyMoonColorHex, &environment.hasSkyMoon},
              NightSkyColor{"skyMoonShade", &environment.skyMoonShadeHex, &environment.hasSkyMoon}})
        {
            if (field.name == color.name && IsReadableColor(field.text) &&
                (field.text != *color.value || !*color.names))
            {
                *color.value = field.text;
                *color.names = true;
                changed = true;
            }
        }
        struct PaintColor
        {
            const char* name;
            std::string* value;
        };
        for (const PaintColor& color : {PaintColor{"skyPaintZenith", &environment.skyPaintZenithHex},
                                        PaintColor{"skyPaintMiddle", &environment.skyPaintMiddleHex},
                                        PaintColor{"skyPaintHorizon", &environment.skyPaintHorizonHex}})
        {
            if (field.name == color.name && IsReadableColor(field.text) &&
                (field.text != *color.value || !environment.hasSkyPaint))
            {
                *color.value = field.text;
                environment.hasSkyPaint = true;
                changed = true;
            }
        }
        // A haze over distance and a layer of clouds (E35): each one's toggle,
        // or any of its own written, which names it; each number in its own
        // range.
        if (field.name == "haze" && field.kind == ComponentField::Kind::Toggle && field.toggle != environment.hasHaze)
        {
            environment.hasHaze = field.toggle;
            changed = true;
        }
        if (field.name == "hazeColor" && IsReadableColor(field.text) &&
            (field.text != environment.hazeColorHex || !environment.hasHaze))
        {
            environment.hazeColorHex = field.text;
            environment.hasHaze = true;
            changed = true;
        }
        // One air (E89), named as the haze is.
        if (field.name == "air" && field.kind == ComponentField::Kind::Toggle && field.toggle != environment.hasAir)
        {
            environment.hasAir = field.toggle;
            changed = true;
        }
        if (field.name == "airColor" && IsReadableColor(field.text) &&
            (field.text != environment.airColorHex || !environment.hasAir))
        {
            environment.airColorHex = field.text;
            environment.hasAir = true;
            changed = true;
        }
        // The low mist, named as the air is.
        if (field.name == "mist" && field.kind == ComponentField::Kind::Toggle && field.toggle != environment.hasMist)
        {
            environment.hasMist = field.toggle;
            changed = true;
        }
        if (field.name == "mistColor" && IsReadableColor(field.text) &&
            (field.text != environment.mistColorHex || !environment.hasMist))
        {
            environment.mistColorHex = field.text;
            environment.hasMist = true;
            changed = true;
        }
        if (field.name == "clouds" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasClouds)
        {
            environment.hasClouds = field.toggle;
            changed = true;
        }
        // Clouds as a volume (E51): its toggle names the clouds, as their
        // numbers do; off, they are a layer again.
        if (field.name == "cloudVolume" && field.kind == ComponentField::Kind::Toggle &&
            (field.toggle != environment.hasCloudVolume || (field.toggle && !environment.hasClouds)))
        {
            environment.hasCloudVolume = field.toggle;
            environment.hasClouds = environment.hasClouds || field.toggle;
            changed = true;
        }
        // A tint over distance (E44), as the haze is named; and the clouds'
        // colours (E44), an empty one none, either naming the clouds.
        if (field.name == "distanceTint" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasDistanceTint)
        {
            environment.hasDistanceTint = field.toggle;
            changed = true;
        }
        if (field.name == "distanceTintColor" && IsReadableColor(field.text) &&
            (field.text != environment.distanceTintColorHex || !environment.hasDistanceTint))
        {
            environment.distanceTintColorHex = field.text;
            environment.hasDistanceTint = true;
            changed = true;
        }
        struct CloudColor
        {
            const char* name;
            std::string* value;
        };
        for (const CloudColor& color : {CloudColor{"cloudLitColor", &environment.cloudLitColorHex},
                                        CloudColor{"cloudShadeColor", &environment.cloudShadeColorHex}})
        {
            if (field.name == color.name && (field.text.empty() || IsReadableColor(field.text)) &&
                (field.text != *color.value || !environment.hasClouds))
            {
                *color.value = field.text;
                environment.hasClouds = true;
                changed = true;
            }
        }
        if (field.name == "worldBend" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasWorldBend)
        {
            environment.hasWorldBend = field.toggle;
            changed = true;
        }
        if (field.name == "heatShimmer" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasHeatShimmer)
        {
            environment.hasHeatShimmer = field.toggle;
            changed = true;
        }
        if (field.name == "mirage" && field.kind == ComponentField::Kind::Toggle && field.toggle != environment.hasMirage)
        {
            environment.hasMirage = field.toggle;
            changed = true;
        }
        if (field.name == "sunShafts" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasSunShafts)
        {
            environment.hasSunShafts = field.toggle;
            changed = true;
        }
        if (field.name == "sunShaftsColor" && IsReadableColor(field.text) &&
            (field.text != environment.sunShaftsColorHex || !environment.hasSunShafts))
        {
            environment.sunShaftsColorHex = field.text;
            environment.hasSunShafts = true;
            changed = true;
        }
        struct NamingNumber
        {
            const char* name;
            float least;
            float most;
            float* value;
            bool* names;
        };
        for (const NamingNumber& number :
             {NamingNumber{"hazeAmount", 0.0f, 1.0f, &environment.hazeAmount, &environment.hasHaze},
              NamingNumber{"hazeStart", 0.0f, 100000.0f, &environment.hazeStart, &environment.hasHaze},
              NamingNumber{"hazeDistance", 1.0f, 100000.0f, &environment.hazeDistance, &environment.hasHaze},
              NamingNumber{"hazeDegrees", 0.5f, 90.0f, &environment.hazeDegrees, &environment.hasHaze},
              NamingNumber{"cloudCover", 0.0f, 1.0f, &environment.cloudCover, &environment.hasClouds},
              NamingNumber{"cloudHeight", 10.0f, 20000.0f, &environment.cloudHeight, &environment.hasClouds},
              NamingNumber{"cloudSize", 10.0f, 1000000.0f, &environment.cloudSize, &environment.hasClouds},
              NamingNumber{"cloudSoftness", 0.0f, 1.0f, &environment.cloudSoftness, &environment.hasClouds},
              NamingNumber{"cloudShadow", 0.0f, 1.0f, &environment.cloudShadow, &environment.hasClouds},
              NamingNumber{"cloudOffsetX", -1.0e7f, 1.0e7f, &environment.cloudOffsetX, &environment.hasClouds},
              NamingNumber{"cloudOffsetZ", -1.0e7f, 1.0e7f, &environment.cloudOffsetZ, &environment.hasClouds},
              NamingNumber{"cloudDetail", 1.0f, 5.0f, &environment.cloudDetail, &environment.hasClouds},
              NamingNumber{"cloudStretch", 1.0f, 50.0f, &environment.cloudStretch, &environment.hasClouds},
              NamingNumber{"cloudStretchAlongX", -1.0e6f, 1.0e6f, &environment.cloudStretchAlongX,
                           &environment.hasClouds},
              NamingNumber{"cloudStretchAlongZ", -1.0e6f, 1.0e6f, &environment.cloudStretchAlongZ,
                           &environment.hasClouds},
              NamingNumber{"cloudBend", 0.0f, 1.0f, &environment.cloudBend, &environment.hasClouds},
              NamingNumber{"cloudThickness", 0.0f, 20.0f, &environment.cloudThickness, &environment.hasClouds},
              NamingNumber{"cloudWisps", 0.0f, 1.0f, &environment.cloudWisps, &environment.hasClouds},
              NamingNumber{"cloudTop", 100.0f, 16000.0f, &environment.cloudTop, &environment.hasClouds},
              NamingNumber{"cloudContrast", 0.5f, 8.0f, &environment.cloudContrast, &environment.hasClouds},
              NamingNumber{"cloudWeatherSize", 100.0f, 1.0e7f, &environment.cloudWeatherSize,
                           &environment.hasClouds},
              NamingNumber{"cloudDetailSize", 10.0f, 100000.0f, &environment.cloudDetailSize,
                           &environment.hasClouds},
              NamingNumber{"cloudKind", 0.0f, 1.0f, &environment.cloudKind, &environment.hasClouds},
              NamingNumber{"cloudDensity", 0.001f, 1.0f, &environment.cloudDensity, &environment.hasClouds},
              NamingNumber{"cloudErosion", 0.0f, 1.0f, &environment.cloudErosion, &environment.hasClouds},
              NamingNumber{"cloudCells", 0.0f, 1.0f, &environment.cloudCells, &environment.hasClouds},
              NamingNumber{"cloudForward", 0.0f, 0.95f, &environment.cloudForward, &environment.hasClouds},
              NamingNumber{"cloudAmbient", 0.0f, 4.0f, &environment.cloudAmbient, &environment.hasClouds},
              NamingNumber{"cloudPaint", 0.0f, 1.0f, &environment.cloudPaint, &environment.hasClouds},
              NamingNumber{"cloudPaintEdge", 0.0f, 1.0f, &environment.cloudPaintEdge, &environment.hasClouds},
              NamingNumber{"cloudPaintSoftness", 0.01f, 1.0f, &environment.cloudPaintSoftness,
                           &environment.hasClouds},
              NamingNumber{"cloudStrokeStretch", 1.0f, 8.0f, &environment.cloudStrokeStretch,
                           &environment.hasClouds},
              NamingNumber{"cloudPaintCrisp", 0.0f, 1.0f, &environment.cloudPaintCrisp, &environment.hasClouds},
              NamingNumber{"cloudHeaps", 0.0f, 1.0f, &environment.cloudHeaps, &environment.hasClouds},
              NamingNumber{"cloudHeapCover", 0.0f, 1.0f, &environment.cloudHeapCover, &environment.hasClouds},
              NamingNumber{"cloudHeapSize", 1000.0f, 1.0e6f, &environment.cloudHeapSize, &environment.hasClouds},
              NamingNumber{"distanceTintAmount", 0.0f, 1.0f, &environment.distanceTintAmount,
                           &environment.hasDistanceTint},
              NamingNumber{"distanceTintStart", 0.0f, 100000.0f, &environment.distanceTintStart,
                           &environment.hasDistanceTint},
              NamingNumber{"distanceTintDistance", 1.0f, 100000.0f, &environment.distanceTintDistance,
                           &environment.hasDistanceTint},
              NamingNumber{"distanceTintFlatten", 0.0f, 1.0f, &environment.distanceTintFlatten,
                           &environment.hasDistanceTint},
              NamingNumber{"airDensity", 0.0f, 0.1f, &environment.airDensity, &environment.hasAir},
              NamingNumber{"airHeightMetres", 1.0f, 100000.0f, &environment.airHeightMetres, &environment.hasAir},
              NamingNumber{"airStart", 0.0f, 100000.0f, &environment.airStart, &environment.hasAir},
              NamingNumber{"airAmount", 0.0f, 1.0f, &environment.airAmount, &environment.hasAir},
              NamingNumber{"airSky", 0.0f, 1.0f, &environment.airSky, &environment.hasAir},
              NamingNumber{"mistDensity", 0.0f, 1.0f, &environment.mistDensity, &environment.hasMist},
              NamingNumber{"mistHeightMetres", 0.1f, 1000.0f, &environment.mistHeightMetres, &environment.hasMist},
              NamingNumber{"mistStart", 0.0f, 100000.0f, &environment.mistStart, &environment.hasMist},
              NamingNumber{"mistEnd", 1.0f, 100000.0f, &environment.mistEnd, &environment.hasMist},
              NamingNumber{"mistAmount", 0.0f, 1.0f, &environment.mistAmount, &environment.hasMist},
              NamingNumber{"mistWisps", 0.0f, 1.0f, &environment.mistWisps, &environment.hasMist},
              NamingNumber{"skyPaintMiddleDegrees", 0.5f, 89.5f, &environment.skyPaintMiddleDegrees,
                           &environment.hasSkyPaint},
              NamingNumber{"skyPaintAmount", 0.0f, 1.0f, &environment.skyPaintAmount, &environment.hasSkyPaint},
              NamingNumber{"skyPaintGlow", 0.0f, 4.0f, &environment.skyPaintGlow, &environment.hasSkyPaint},
              NamingNumber{"skyStarsAmount", 0.0f, 1.0f, &environment.skyStarsAmount, &environment.hasSkyStars},
              NamingNumber{"skyStarsDensity", 0.0f, 4.0f, &environment.skyStarsDensity, &environment.hasSkyStars},
              NamingNumber{"skyStarsSize", 0.5f, 4.0f, &environment.skyStarsSize, &environment.hasSkyStars},
              NamingNumber{"skyMilkyWayAmount", 0.0f, 1.0f, &environment.skyMilkyWayAmount,
                           &environment.hasSkyMilkyWay},
              NamingNumber{"skyMilkyWayDegrees", 2.0f, 45.0f, &environment.skyMilkyWayDegrees,
                           &environment.hasSkyMilkyWay},
              NamingNumber{"skyMilkyWayHeight", 0.0f, 90.0f, &environment.skyMilkyWayHeight,
                           &environment.hasSkyMilkyWay},
              NamingNumber{"skyMilkyWayToward", -360.0f, 360.0f, &environment.skyMilkyWayToward,
                           &environment.hasSkyMilkyWay},
              NamingNumber{"skyMoonAmount", 0.0f, 1.0f, &environment.skyMoonAmount, &environment.hasSkyMoon},
              NamingNumber{"skyMoonHour", 0.0f, 24.0f, &environment.skyMoonHour, &environment.hasSkyMoon},
              NamingNumber{"skyMoonDayOfYear", 1.0f, 366.0f, &environment.skyMoonDayOfYear, &environment.hasSkyMoon},
              NamingNumber{"skyMoonDegrees", 0.1f, 40.0f, &environment.skyMoonDegrees, &environment.hasSkyMoon},
              NamingNumber{"skyMoonBrightness", 0.0f, 32.0f, &environment.skyMoonBrightness, &environment.hasSkyMoon},
              NamingNumber{"skyMoonGlow", 0.0f, 1.0f, &environment.skyMoonGlow, &environment.hasSkyMoon},
              NamingNumber{"skyMoonGlowDegrees", 0.5f, 90.0f, &environment.skyMoonGlowDegrees,
                           &environment.hasSkyMoon},
              NamingNumber{"skyPaintGlowDegrees", 0.5f, 90.0f, &environment.skyPaintGlowDegrees,
                           &environment.hasSkyPaint},
              NamingNumber{"skyPaintBrightness", 0.0f, 8.0f, &environment.skyPaintBrightness,
                           &environment.hasSkyPaint},
              NamingNumber{"worldBendDegrees", 0.0f, 20.0f, &environment.worldBendDegrees,
                           &environment.hasWorldBend},
              NamingNumber{"worldBendMetres", 1.0f, 1000.0f, &environment.worldBendMetres,
                           &environment.hasWorldBend},
              NamingNumber{"heatShimmerAmount", 0.0f, 0.02f, &environment.heatShimmerAmount,
                           &environment.hasHeatShimmer},
              NamingNumber{"heatShimmerStart", 0.0f, 100000.0f, &environment.heatShimmerStart,
                           &environment.hasHeatShimmer},
              NamingNumber{"heatShimmerDegrees", 0.1f, 45.0f, &environment.heatShimmerDegrees,
                           &environment.hasHeatShimmer},
              NamingNumber{"heatShimmerPhase", -1.0e7f, 1.0e7f, &environment.heatShimmerPhase,
                           &environment.hasHeatShimmer},
              NamingNumber{"mirageAmount", 0.0f, 1.0f, &environment.mirageAmount, &environment.hasMirage},
              NamingNumber{"mirageDegrees", 0.05f, 5.0f, &environment.mirageDegrees, &environment.hasMirage},
              NamingNumber{"mirageStart", 0.0f, 100000.0f, &environment.mirageStart, &environment.hasMirage},
              NamingNumber{"miragePatchMetres", 0.0f, 100000.0f, &environment.miragePatchMetres,
                           &environment.hasMirage},
              NamingNumber{"miragePhase", -1.0e7f, 1.0e7f, &environment.miragePhase, &environment.hasMirage},
              NamingNumber{"sunShaftsAmount", 0.0f, 8.0f, &environment.sunShaftsAmount, &environment.hasSunShafts},
              NamingNumber{"sunShaftsStart", 0.0f, 1000.0f, &environment.sunShaftsStart, &environment.hasSunShafts},
              NamingNumber{"sunShaftsDistance", 15.0f, 1000.0f, &environment.sunShaftsDistance,
                           &environment.hasSunShafts}})
        {
            if (field.name == number.name && std::isfinite(field.number) && field.number >= number.least &&
                field.number <= number.most && (field.number != *number.value || !*number.names))
            {
                *number.value = field.number;
                *number.names = true;
                changed = true;
            }
        }
        if (field.name == "sunTime" && field.kind == ComponentField::Kind::Toggle &&
            field.toggle != environment.hasSunTime)
        {
            environment.hasSunTime = field.toggle;
            changed = true;
        }
        // Each in its own range: the day's hours, the latitudes, the year's
        // days, a turn either way.
        struct SunNumber
        {
            const char* name;
            float least;
            float most;
            float* value;
        };
        for (const SunNumber& number : {SunNumber{"hour", 0.0f, 24.0f, &environment.sunHour},
                                        SunNumber{"latitude", -90.0f, 90.0f, &environment.sunLatitude},
                                        SunNumber{"dayOfYear", 1.0f, 366.0f, &environment.sunDayOfYear},
                                        SunNumber{"north", -360.0f, 360.0f, &environment.sunNorth}})
        {
            if (field.name == number.name && std::isfinite(field.number) && field.number >= number.least &&
                field.number <= number.most && field.number != *number.value)
            {
                *number.value = field.number;
                changed = true;
            }
        }

        // From a moonless night to a snowfield in the sun, and a little past.
        if (field.name == "ev100" && std::isfinite(field.number) && field.number >= -10.0f && field.number <= 24.0f &&
            field.number != environment.cameraEv100)
        {
            environment.cameraEv100 = field.number;
            changed = true;
        }

        // The camera's look and the light's colours (Sands E27), each number
        // in its own range: a contrast and a saturation from none to strong
        // either way, the amounts and the edge's width shares.
        struct LookNumber
        {
            const char* name;
            float least;
            float most;
            float* value;
        };
        for (const LookNumber& number :
             {LookNumber{"lookContrast", 0.25f, 4.0f, &environment.cameraLookContrast},
              LookNumber{"lookSaturation", 0.0f, 3.0f, &environment.cameraLookSaturation},
              LookNumber{"lookShadowsAmount", 0.0f, 1.0f, &environment.cameraLookShadowsAmount},
              LookNumber{"lookHighlightsAmount", 0.0f, 1.0f, &environment.cameraLookHighlightsAmount},
              LookNumber{"shadeAmount", 0.0f, 1.0f, &environment.shadeAmount},
              LookNumber{"sunEdgeWidth", 0.0f, 1.0f, &environment.sunEdgeWidth},
              LookNumber{"celEdge", 0.0f, 1.0f, &environment.celEdge},
              LookNumber{"celWidth", 0.001f, 1.0f, &environment.celWidth},
              LookNumber{"celAmount", 0.0f, 1.0f, &environment.celAmount},
              LookNumber{"celBands", 0.0f, 4.0f, &environment.celBands},
              LookNumber{"celShine", 0.0f, 1.0f, &environment.celShine},
              LookNumber{"celNear", 0.0f, 20.0f, &environment.celNearMetres},
              LookNumber{"lightRampEdge", 0.0f, 1.0f, &environment.lightRampEdge},
              LookNumber{"lightRampSoftness", 0.001f, 1.0f, &environment.lightRampSoftness},
              LookNumber{"lightRampAmount", 0.0f, 1.0f, &environment.lightRampAmount},
              LookNumber{"lightRampHighlight", 0.0f, 1.0f, &environment.lightRampHighlight},
              LookNumber{"lightRampGrain", 0.0f, 1.0f, &environment.lightRampGrain},
              LookNumber{"lightRampGrainPixels", 1.0f, 8.0f, &environment.lightRampGrainPixels},
              LookNumber{"skyGrain", 0.0f, 0.2f, &environment.skyGrain},
              LookNumber{"skyGrainPixels", 1.0f, 8.0f, &environment.skyGrainPixels},
              LookNumber{"meshPaintStrokes", 0.0f, 1.0f, &environment.meshPaintStrokes},
              LookNumber{"meshPaintStrokeMetres", 0.005f, 10.0f, &environment.meshPaintStrokeMetres},
              LookNumber{"meshPaintEdges", 0.0f, 2.0f, &environment.meshPaintEdges},
              LookNumber{"weatheringAmount", 0.0f, 2.0f, &environment.weatheringAmount},
              LookNumber{"coatAmount", 0.0f, 1.0f, &environment.coatAmount},
              LookNumber{"coatRoughness", 0.02f, 1.0f, &environment.coatRoughness},
              LookNumber{"meshPaintFlatten", 0.0f, 1.0f, &environment.meshPaintFlatten},
              LookNumber{"meshPaintReach", 1.0f, 10000.0f, &environment.meshPaintReach},
              LookNumber{"fillStrength", 0.0f, 10.0f, &environment.fillStrength},
              LookNumber{"standingFill", 0.0f, 10.0f, &environment.standingFill},
              LookNumber{"standingShadeAmount", 0.0f, 1.0f, &environment.standingShadeAmount},
              LookNumber{"standingBounce", 0.0f, 10.0f, &environment.standingBounce},
              LookNumber{"standingBounceSides", 0.0f, 1.0f, &environment.standingBounceSides},
              LookNumber{"standingBounceRise", 0.0f, 100.0f, &environment.standingBounceRise},
              LookNumber{"rimStrength", 0.0f, 10.0f, &environment.rimStrength},
              LookNumber{"rimPower", 0.5f, 16.0f, &environment.rimPower},
              // Ambient occlusion's (E29): a radius from a hand's width to a
              // house's, a share, and from a room to past any horizon.
              LookNumber{"ambientOcclusionRadius", 0.05f, 10.0f, &environment.ambientOcclusionRadius},
              LookNumber{"ambientOcclusionStrength", 0.0f, 1.0f, &environment.ambientOcclusionStrength},
              LookNumber{"ambientOcclusionDistance", 1.0f, 50000.0f, &environment.ambientOcclusionDistance}})
        {
            if (field.name == number.name && std::isfinite(field.number) && field.number >= number.least &&
                field.number <= number.most && field.number != *number.value)
            {
                *number.value = field.number;
                changed = true;
            }
        }
        struct LookColor
        {
            const char* name;
            std::string* value;
        };
        for (const LookColor& color : {LookColor{"lookShadows", &environment.cameraLookShadowsHex},
                                       LookColor{"lookHighlights", &environment.cameraLookHighlightsHex},
                                       LookColor{"bounceColor", &environment.bounceColorHex},
                                       LookColor{"shadeColor", &environment.shadeColorHex},
                                       LookColor{"standingShadeColor", &environment.standingShadeColorHex},
                                       LookColor{"standingBounceColor", &environment.standingBounceColorHex},
                                       LookColor{"sunEdgeColor", &environment.sunEdgeColorHex},
                                       LookColor{"rimColor", &environment.rimColorHex},
                                       LookColor{"weatheringColor", &environment.weatheringColorHex},
                                       LookColor{"lightRampShade", &environment.lightRampShadeHex},
                                       LookColor{"lightRampTurn", &environment.lightRampTurnHex},
                                       LookColor{"lightRampLit", &environment.lightRampLitHex}})
        {
            if (field.name == color.name && (field.text.empty() || IsReadableColor(field.text)) &&
                field.text != *color.value)
            {
                *color.value = field.text;
                changed = true;
            }
        }
    }
    if (!changed)
    {
        return false;
    }

    // Not OnAuthoredSceneChanged: nothing a game derives from its objects
    // depends on the sky or on how the scene is lit, and a road network would
    // be rebuilt for a colour.
    scene->WriteAuthoredEnvironment(environment);
    MarkEdited();
    return true;
}

void SceneGame::Snapshot()
{
    scene->OnPlayStart();
    isRunUndoable = true;
}

void SceneGame::Restore()
{
    scene->OnPlayStop();
    isRunUndoable = false;
    OnAuthoredSceneChanged();
}

bool SceneGame::PreviewObject(const std::string& name, float deltaTime)
{
    return scene->PreviewParticles(name, deltaTime);
}

void SceneGame::Update(float deltaTime, const GameFrame& frame)
{
    scene->Step(deltaTime, frame.isPlaying);
}

void SceneGame::Render(const GameViewport& viewport, const GameFrame& frame)
{
    renderer->Render(viewport.framebufferWidth, viewport.framebufferHeight, frame.view, frame.sceneCamera,
                     frame.isUiLayerDeferred);

    // What the pointer is looked at through, for behaviours: the Game view's
    // camera only. The Scene view's is the editor's, and Input's gate shuts
    // there anyway.
    SceneViewMatrices pointerView = renderer->LastView();
    if (frame.view != GameView::Game)
    {
        pointerView.isValid = false;
    }
    scene->UsePointerView(pointerView, viewport.panelX, viewport.panelY, viewport.panelWidth, viewport.panelHeight);
}

void SceneGame::RenderUiLayer(const GameViewport& viewport)
{
    renderer->DrawDeferredUiLayer(viewport.framebufferX, viewport.framebufferY, viewport.framebufferWidth,
                                  viewport.framebufferHeight);
}

std::string SceneGame::GameViewNotice() const
{
    return (scene->GameCamera() == entt::null) ? std::string("No camera") : std::string();
}
