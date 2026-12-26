// MODELLING'S MAPS (combined-modelling.md D43, D45): the objects of a
// Modelling node, a set's parts, and an object's steps, each drawn as boxes
// across the window. A step's box has what it reads on its left and what it
// makes on its right, a wire for each, coloured by the kind it carries; an
// object's box shows its model (its look until it has one) and its steps as
// dots. The boxes stand by the wires: each to the right of what it reads, a
// column a depth, the columns ordered to cross few wires. The map is zoomed
// by the wheel, about the pointer, and by its - and + (graphZoom), and moved
// by a drag begun outside the boxes (graphAt); the size that fits is where
// it starts (G5). A box dragged stands where it is let go (move_graph_node),
// kept in steps-map.json or objects-map.json and told back with the reading;
// "tidy" gives every box back to the layout (G6).
#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"

#include "BendGUI.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Infrastructure/Input.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    std::string TextAt(const nlohmann::json& object, const char* key)
    {
        if (!object.is_object() || !object.contains(key) || !object[key].is_string())
        {
            return "";
        }
        return object[key].get<std::string>();
    }

    // What flows along a wire, told apart: a mesh, a picture, values.
    bool IsWireKind(const std::string& kind)
    {
        return kind == "mesh" || kind == "image" || kind == "values";
    }

    glm::vec4 KindColor(const std::string& kind)
    {
        if (kind == "mesh")
        {
            return Theme::AxisZ;
        }
        if (kind == "image")
        {
            return Theme::CameraOutline;
        }
        if (kind == "values")
        {
            return Theme::AxisY;
        }
        return Theme::TextGray;
    }

    // A box's word in the steps' colours.
    glm::vec4 StateColor(const std::string& state)
    {
        if (state == "passed" || state == "passed elsewhere")
        {
            return Theme::StatusConnected;
        }
        if (state == "stale" || state == "waits for you")
        {
            return Theme::StatusWaiting;
        }
        if (state == "failed" || state == "to mend")
        {
            return Theme::StatusDown;
        }
        if (state == "working")
        {
            // An object of the objects' map with a step running (D45).
            return Theme::AppSign;
        }
        return Theme::TextGray;
    }

    void DrawStateDot(float x, float y, float size, const std::string& state)
    {
        glm::vec4 color = StateColor(state);
        if (state == "pending" || state == "next, to make")
        {
            color.a *= 0.45f;
        }
        BendGUI::DrawPanel(x, y, size, size, color, size * 0.5f);
    }

    glm::vec4 WithAlphaOf(glm::vec4 color, float alpha)
    {
        color.a *= alpha;
        return color;
    }

    // The project map's dots (D46): the viewport's colour mixed a little
    // towards the text's, drawn on the viewport's colour.
    glm::vec4 ProjectMapDotColor()
    {
        glm::vec4 ground = Theme::SceneBackground;
        glm::vec4 textColor = Theme::TextGray;
        return ground + (textColor - ground) * 0.13f;
    }

    // The ground's dots, a spacing apart, one of them at `through`: the
    // graph's are its grid's, so a box's corner stands on one. They are the
    // text's colour at alpha, or, on the project map's ground (D46), its
    // dots' colour, alpha fading them.
    void DrawGraphGround(float x, float top, float width, float height, float spacing, glm::vec2 through, float alpha,
                         bool isProjectGround = false, float topEdge = 4.0f)
    {
        const float dot = 1.2f;
        const float edge = 4.0f;
        if (alpha <= 0.004f)
        {
            return;
        }
        glm::vec4 dotColor = Theme::TextGray;
        dotColor.a = alpha;
        if (isProjectGround)
        {
            dotColor = ProjectMapDotColor();
            dotColor.a *= std::min(alpha / 0.09f, 1.0f);
        }
        float firstX = through.x - std::floor((through.x - x - edge) / spacing) * spacing;
        float firstY = through.y - std::floor((through.y - top - topEdge) / spacing) * spacing;
        for (float y = firstY; y < top + height - edge; y += spacing)
        {
            glm::vec2 start(firstX - dot * 0.5f, y);
            glm::vec2 end(x + width - edge, y);
            BendGUI::DrawCurve(start, start, end, end, dot, dotColor, dot, spacing - dot);
        }
    }

    // A place taken to the nearest point of the map's grid.
    glm::vec2 OnGrid(glm::vec2 place, float grid)
    {
        return glm::vec2(std::round(place.x / grid) * grid, std::round(place.y / grid) * grid);
    }

    nlohmann::json RectJson(float x, float y, float width, float height)
    {
        return nlohmann::json::array({x, y, width, height});
    }

    bool IsInside(const nlohmann::json& rect, float pointX, float pointY)
    {
        return rect.is_array() && rect.size() == 4 && pointX >= rect[0].get<float>() &&
               pointX <= rect[0].get<float>() + rect[2].get<float>() && pointY >= rect[1].get<float>() &&
               pointY <= rect[1].get<float>() + rect[3].get<float>();
    }

    struct GraphPort
    {
        std::string name;
        std::string kind;
        bool isWired = false;
        glm::vec2 at = glm::vec2(0.0f);
    };

    // A box: an object, or one of an object's steps.
    struct GraphBox
    {
        std::string id;
        std::string type;
        std::string state;
        std::string why;
        // An object's steps' conditions, as its row of dots.
        std::vector<std::string> dots;
        // A set's assemble step's box: its double click opens the map of the
        // set's parts.
        bool opensParts = false;
        // A box of the objects' map (D45): an object or + New, the
        // name it shows when it is not its id, its state as the map says it
        // (waiting, working, failed, placed, next) and its word.
        bool isObject = false;
        std::string label;
        std::string objectState;
        std::string objectWord;
        float dotsHeight = 0.0f;
        // One of the object's steps (D43): its state is the step's condition,
        // whether the object waits on it now and whether its files are
        // written, and its click opens the step's own card.
        bool isStep = false;
        bool isTurn = false;
        bool isMade = false;
        std::vector<GraphPort> inputs;
        std::vector<GraphPort> outputs;
        std::vector<int> readsFrom;
        std::vector<int> readBy;
        int rank = 0;
        float place = 0.0f;
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
        // How many of the grid's cells it is across and down (G7, G12).
        int cellsWide = 0;
        int cellsHigh = 0;
        float headerHeight = 0.0f;
        float rowHeight = 0.0f;
        // Its picture, when the pipeline tells one: the file, the version that
        // changes when the file does, what it is of (a mesh rendered, an
        // image itself), and the square it is drawn in, under the two lines
        // of the header (titleHeight) and over the ports.
        std::string picturePath;
        std::string pictureVersion;
        std::string pictureOf;
        // Where the user put it, in the map's units (isPlaced), else it
        // stands where its column does; and, while it is dragged, where it
        // stood when it was taken hold of, which the map's extent is
        // reckoned from so the map does not slide under the drag.
        bool isPlaced = false;
        glm::vec2 placedAt = glm::vec2(0.0f);
        bool isHeld = false;
        glm::vec2 heldAt = glm::vec2(0.0f);
        // Where its corner stands, in the map's units: a point of the grid.
        glm::vec2 at = glm::vec2(0.0f);
        float pictureSide = 0.0f;
        float titleHeight = 0.0f;
        // Its widest input's and output's name with its dot's room.
        float widestIn = 0.0f;
        float widestOut = 0.0f;
    };

    struct GraphWire
    {
        int fromBox = -1;
        std::string output;
        int toBox = -1;
        std::string input;
        std::string kind;
    };

    // The ports a step's box draws, from its row: what it reads, then what it
    // makes.
    void PortsOf(const nlohmann::json& row, const std::vector<std::string>& wiredInputs, GraphBox& box)
    {
        const nlohmann::json kinds = row.value("inputs", nlohmann::json::object());
        const nlohmann::json ports = row.value("ports", nlohmann::json::object());
        std::vector<std::string> order;
        for (const nlohmann::json& name : ports.value("in", nlohmann::json::array()))
        {
            order.push_back(name.get<std::string>());
        }
        if (order.empty())
        {
            for (auto entry = kinds.begin(); entry != kinds.end(); ++entry)
            {
                order.push_back(entry.key());
            }
        }
        for (const std::string& name : order)
        {
            std::string kind = TextAt(kinds, name.c_str());
            bool isWired = std::find(wiredInputs.begin(), wiredInputs.end(), name) != wiredInputs.end();
            if (IsWireKind(kind) || isWired)
            {
                box.inputs.push_back({name, kind, isWired});
            }
        }
        const nlohmann::json outputs = row.value("outputs", nlohmann::json::object());
        std::vector<std::string> outputOrder;
        for (const nlohmann::json& name : ports.value("out", nlohmann::json::array()))
        {
            outputOrder.push_back(name.get<std::string>());
        }
        if (outputOrder.empty())
        {
            for (auto entry = outputs.begin(); entry != outputs.end(); ++entry)
            {
                outputOrder.push_back(entry.key());
            }
        }
        for (const std::string& name : outputOrder)
        {
            box.outputs.push_back({name, TextAt(outputs, name.c_str()), false});
        }
    }

    // The name a box shows: its label, or its node's id.
    std::string BoxLabel(const GraphBox& box)
    {
        if (!box.label.empty())
        {
            return box.label;
        }
        return box.id;
    }

    std::string BoxWord(const GraphBox& box)
    {
        if (box.isObject)
        {
            // An object's state, in the words the boxes are coloured by (D45).
            if (box.objectState == "waiting")
            {
                return "waits for you";
            }
            if (box.objectState == "failed" || box.objectState == "working")
            {
                return box.objectState;
            }
            if (box.objectState == "placed")
            {
                return "passed";
            }
            return "pending";
        }
        if (box.isStep)
        {
            // A step's words, as the step map says them (D41).
            if (box.state == "failed")
            {
                return "failed";
            }
            if (box.state == "rejected")
            {
                return "to mend";
            }
            if (box.state == "stale" || box.state == "passed")
            {
                return box.state;
            }
            if (box.state == "absent")
            {
                return "passed elsewhere";
            }
            if (box.isTurn)
            {
                return box.isMade ? "waits for you" : "next, to make";
            }
            return "pending";
        }
        return box.state;
    }

    // The second line of a box: its type and its state's word.
    std::string BoxSubtitle(const GraphBox& box)
    {
        if (box.isObject)
        {
            // An object's kind and its word, as the objects' map said them.
            return box.objectWord.empty() ? box.type : box.type + "  -  " + box.objectWord;
        }
        return box.type + "  -  " + BoxWord(box);
    }

    // The box's sizes at a scale; its width is its map's (ObjectBoxCells,
    // StepBoxCells).
    struct GraphMeasure
    {
        float scale = 1.0f;
        float labelScale = 0.0f;
        float smallScale = 0.0f;
        float padding = 0.0f;
        float columnGap = 0.0f;
        float rowGap = 0.0f;
        // The map's grid, in its units: a box is a whole number of its cells
        // tall.
        float grid = 0.0f;
    };

    // A box's picture is a square this wide, in points at the map's own
    // size: a mesh is told apart from its neighbours at it, and a column of
    // boxes is not much taller for it.
    const float PictureSide = 72.0f;

    // A part's steps are a row of dots this tall under its two lines, one
    // every so many points, at the map's own size.
    const float DotsRow = 12.0f;
    const float DotStep = 8.0f;

    // The cells of the grid a box of an objects' map is wide, whatever the
    // map holds, so every project map's objects are drawn alike
    // (combined-modelling.md D68): a longer title or word is shortened.
    const float ObjectBoxCells = 8.0f;

    // A step map's box's, the same way (D69): what a step reads and makes
    // are the same files in every object, and 10 cells hold their names.
    const float StepBoxCells = 10.0f;

    // A step's condition in the steps' colours, as the step map's nodes are.
    glm::vec4 StepColor(const std::string& condition)
    {
        if (condition == "passed")
        {
            return Theme::StatusConnected;
        }
        if (condition == "stale" || condition == "absent")
        {
            return Theme::StatusWaiting;
        }
        if (condition == "failed" || condition == "rejected")
        {
            return Theme::StatusDown;
        }
        glm::vec4 color = Theme::TextGray;
        color.a *= 0.45f;
        return color;
    }

    // The picture a row of the answer tells, into its box: the file from the
    // worktree's root, as the pipeline's other pictures are named.
    void PictureOf(const nlohmann::json& row, const std::string& root, GraphBox& box)
    {
        if (!row.contains("picture") || !row["picture"].is_object())
        {
            return;
        }
        const nlohmann::json& picture = row["picture"];
        std::string relative = TextAt(picture, "path");
        if (relative.empty() || root.empty())
        {
            return;
        }
        box.picturePath = root + "/" + relative;
        box.pictureVersion = picture.contains("version") ? picture["version"].dump() : "0";
        box.pictureOf = TextAt(picture, "of");
    }

    // The place a row of the answer tells, into its box.
    void PlaceOf(const nlohmann::json& row, float grid, GraphBox& box)
    {
        if (!row.contains("at") || !row["at"].is_array() || row["at"].size() != 2 || !row["at"][0].is_number() ||
            !row["at"][1].is_number())
        {
            return;
        }
        box.isPlaced = true;
        box.placedAt = OnGrid(glm::vec2(row["at"][0].get<float>(), row["at"][1].get<float>()), grid);
    }

    float ChipWidth(const std::string& text, float scale, float padding)
    {
        return std::round(BendGUI::GetTextWidth(text, scale) + padding * 2.0f);
    }

    void MeasureBox(GraphBox& box, const GraphMeasure& measure)
    {
        float scale = measure.scale;
        float padding = measure.padding;
        box.rowHeight = std::round(15.0f * scale);
        box.headerHeight = std::round(padding + 16.0f * scale + 14.0f * scale + 4.0f * scale);
        float widestIn = 0.0f;
        float widestOut = 0.0f;
        for (const GraphPort& port : box.inputs)
        {
            widestIn = std::max(widestIn, BendGUI::GetTextWidth(port.name, measure.smallScale) + 9.0f * scale);
        }
        for (const GraphPort& port : box.outputs)
        {
            widestOut = std::max(widestOut, BendGUI::GetTextWidth(port.name, measure.smallScale) + 9.0f * scale);
        }
        box.widestIn = widestIn;
        box.widestOut = widestOut;
        box.dotsHeight = box.dots.empty() ? 0.0f : std::round(DotsRow * scale);
        box.headerHeight += box.dotsHeight;
        box.titleHeight = box.headerHeight;
        box.pictureSide = box.picturePath.empty() ? 0.0f : std::round(PictureSide * scale);
        if (box.pictureSide > 0.0f)
        {
            box.headerHeight += box.pictureSide + std::round(5.0f * scale);
        }
        size_t rows = std::max(box.inputs.size(), box.outputs.size());
        box.height = std::round(box.headerHeight + box.rowHeight * (float)rows + padding);
        if (measure.grid > 0.0f)
        {
            // As tall as the grid's cells that hold it (G12), reckoned at the
            // boxes' own size, so it is the same number of cells at every
            // scale. Its head is whole cells and each port a cell of its own,
            // so a port's dot is half a cell between two rows of the grid's
            // points (combined-modelling.md D63): the head's room over its
            // lines, its dots and its picture is left above the ports.
            float ownHead = 7.0f + 16.0f + 14.0f + 4.0f + (box.dots.empty() ? 0.0f : DotsRow) +
                            (box.picturePath.empty() ? 0.0f : PictureSide + 5.0f);
            int headCells = (int)std::ceil(ownHead / measure.grid);
            float cell = measure.grid * scale;
            box.headerHeight = (float)headCells * cell;
            box.rowHeight = cell;
            box.cellsHigh = rows > 0 ? headCells + (int)rows : (int)std::ceil((ownHead + 7.0f) / measure.grid);
            box.height = std::round((float)box.cellsHigh * cell);
        }
    }
}

bool EditorUIProjectScene::IsModellingSet(const std::string& name) const
{
    for (const nlohmann::json& object : modelling.objects)
    {
        if (!name.empty() && TextAt(object, "parent") == name)
        {
            return true;
        }
    }
    return false;
}

nlohmann::json EditorUIProjectScene::ModellingStepsGraph() const
{
    // The step map told as boxes and wires (combined-modelling.md D43): each
    // step a node of type step, the ports and wires the pipeline tells
    // (steps_graph: what a step makes, and what it reads that another step
    // makes), its condition, turn and picture as the detail reads them.
    const nlohmann::json& detail = modelling.detail;
    nlohmann::json told = {{"object", modelling.chosenObject},
                           {"map", "steps"},
                           {"nodes", nlohmann::json::array()},
                           {"wires", nlohmann::json::array()}};
    if (!detail.is_object())
    {
        // Not read yet: no steps to tell.
        return told;
    }
    // The detail's own rows, by reference: they are pointed at below.
    const nlohmann::json noSteps = nlohmann::json::array();
    const nlohmann::json& steps = detail.contains("steps") && detail["steps"].is_array() ? detail["steps"] : noSteps;
    std::map<std::string, const nlohmann::json*> stepOf;
    for (const nlohmann::json& step : steps)
    {
        stepOf[TextAt(step, "step")] = &step;
    }
    std::string next = TextAt(detail, "next");
    for (const nlohmann::json& row : detail.value("steps_graph", nlohmann::json::array()))
    {
        std::string id = TextAt(row, "id");
        if (stepOf.count(id) == 0)
        {
            continue;
        }
        const nlohmann::json& step = *stepOf[id];
        std::string condition = TextAt(step, "condition");
        std::string why = TextAt(step, "why");
        bool isTurn = next == id;
        bool isMade = step.value("made", false);
        nlohmann::json inputs = nlohmann::json::object();
        nlohmann::json in = nlohmann::json::object();
        nlohmann::json inOrder = nlohmann::json::array();
        for (const nlohmann::json& read : row.value("reads", nlohmann::json::array()))
        {
            std::string port = TextAt(read, "port");
            std::string from = TextAt(read, "from");
            inputs[port] = TextAt(read, "kind");
            in[port] = from + "." + port;
            inOrder.push_back(port);
            told["wires"].push_back({{"from", from}, {"output", port}, {"port", port}, {"to", id}, {"input", port}});
        }
        nlohmann::json outputs = nlohmann::json::object();
        nlohmann::json outOrder = nlohmann::json::array();
        for (const nlohmann::json& made : row.value("makes", nlohmann::json::array()))
        {
            outputs[TextAt(made, "port")] = TextAt(made, "kind");
            outOrder.push_back(TextAt(made, "port"));
        }
        nlohmann::json node = {{"id", id},
                               {"type", "step"},
                               {"condition", condition},
                               {"condition_why", why},
                               {"step", {{"name", id}, {"turn", isTurn}, {"made", isMade}}},
                               {"inputs", inputs},
                               {"outputs", outputs},
                               {"ports", {{"in", inOrder}, {"out", outOrder}}},
                               {"in", in},
                               {"at", row.contains("at") ? row["at"] : nlohmann::json()}};
        nlohmann::json picture = ModellingStepPicture(step);
        if (picture.is_object())
        {
            node["picture"] = {{"path", TextAt(picture, "relative")},
                               {"version", TextAt(picture, "version")},
                               {"of", "image"}};
        }
        told["nodes"].push_back(node);
    }
    return told;
}

nlohmann::json EditorUIProjectScene::ModellingObjectsGraph()
{
    // The Modelling node's map of its objects told as boxes (combined-modelling.md
    // D45), or, once a set's parts are shown, the map of them: an object a
    // box, a set's parts folded into it on the objects' map, its model drawn (its look until it has one), its steps as dots and
    // its word; and + New, where an object is begun. No Assets, no ports and
    // no wires: Modelling only makes models, and they are put into the game
    // in a session with the AI (D65).
    const std::string set = modelling.isPartsShown ? modelling.chosenObject : std::string();
    nlohmann::json told = {{"object", set},
                           {"map", set.empty() ? "objects" : "parts"},
                           {"nodes", nlohmann::json::array()},
                           {"wires", nlohmann::json::array()}};
    const nlohmann::json& places = modelling.objectsPlaces;
    auto placeOf = [&places](const std::string& name)
    {
        return places.is_object() && places.contains(name) ? places[name] : nlohmann::json();
    };
    std::vector<std::string> changing = ModellingChangingNow();
    const nlohmann::json& objects = modelling.objects;
    std::set<std::string> names;
    for (const nlohmann::json& object : objects)
    {
        names.insert(TextAt(object, "name"));
    }
    for (const nlohmann::json& object : objects)
    {
        std::string parent = TextAt(object, "parent");
        if (set.empty() ? !parent.empty() && names.count(parent) > 0 : parent != set)
        {
            continue;
        }
        // Its state and word: a set's are its first part's under way while
        // the set itself is placed.
        std::string name = TextAt(object, "name");
        glm::vec4 color;
        std::string state;
        std::string word = ModellingObjectWord(object, changing, color, state);
        size_t parts = 0;
        for (const nlohmann::json& part : objects)
        {
            if (TextAt(part, "parent") != name)
            {
                continue;
            }
            parts++;
            glm::vec4 partColor;
            std::string partState;
            std::string partWord = ModellingObjectWord(part, changing, partColor, partState);
            if (state == "placed" && partState != "placed")
            {
                std::string partTitle = TextAt(part, "title");
                word = (partTitle.empty() ? TextAt(part, "name") : partTitle) + ": " + partWord;
                state = partState.empty() ? "next" : partState;
            }
        }
        nlohmann::json steps = nlohmann::json::array();
        if (object.contains("steps") && object["steps"].is_array())
        {
            for (const nlohmann::json& step : object["steps"])
            {
                steps.push_back(TextAt(step, "condition"));
            }
        }
        std::string title = TextAt(object, "title");
        if (!set.empty() && name.compare(0, set.size() + 1, set + "_") == 0)
        {
            // A part by its own name, not its set's before it.
            title = name.substr(set.size() + 1);
        }
        nlohmann::json said = {{"label", title.empty() ? name : title},
                               {"state", state},
                               {"word", word},
                               {"steps", steps},
                               {"parts", parts}};
        // Its model as it is now, drawn by the engine, else its look.
        std::string render = ModellingRenderFor(name);
        if (!render.empty())
        {
            const nlohmann::json model = object.value("model", nlohmann::json());
            said["picture"] = render;
            said["pictureVersion"] = model.is_object() && model.contains("version") ? model["version"].dump() : "0";
        }
        else if (object.contains("look") && object["look"].is_object() && object.contains("where") &&
                 object["where"].is_object())
        {
            const nlohmann::json& look = object["look"];
            said["picture"] = TextAt(object["where"], "root") + "/" + TextAt(look, "path");
            said["pictureVersion"] = look.contains("version") ? look["version"].dump() : "0";
        }
        told["nodes"].push_back({{"id", name},
                                 {"type", parts > 0 ? "set of " + std::to_string(parts) + " parts" : "object"},
                                 {"condition", state},
                                 {"object", said},
                                 {"ports", {{"in", nlohmann::json::array()}, {"out", nlohmann::json::array()}}},
                                 {"in", nlohmann::json::object()},
                                 {"at", placeOf(name)}});
    }
    if (!set.empty())
    {
        return told;
    }
    told["nodes"].push_back({{"id", "new"},
                             {"type", "a brief first"},
                             {"object", {{"label", "+ New object"}}},
                             {"ports", {{"in", nlohmann::json::array()}, {"out", nlohmann::json::array()}}},
                             {"in", nlohmann::json::object()},
                             {"at", placeOf("new")}});
    return told;
}

void EditorUIProjectScene::DrawModellingGraph(float x, float width, float top, float bottom, bool isObjects)
{
    // Every map of Modelling, the objects', a set's parts and an object's
    // steps, stands on the project map's ground, with no card,
    // under the bar too, and its cell is the dots' (D46 to D48, D52, D53,
    // D58).
    const float graphGrid = ModellingPanel::MapGrid;
    // Last frame's boxes: a press is on the one that was drawn under it.
    const nlohmann::json boxesBefore = std::move(modelling.graphBoxes);
    modelling.graphBoxes = nlohmann::json::array();
    modelling.graphWires = nlohmann::json::array();
    modelling.graphExtras = nlohmann::json::object();
    modelling.graphShortened = 0;
    modelling.graphOverlaps = 0;
    float labelScale = Theme::LabelScale;
    float smallScale = Theme::LabelScale * 0.85f;
    float inset = Theme::CardPadding() + 6.0f;
    float height = bottom - top;
    glm::vec4 dim = Theme::TextGray;
    dim.a *= 0.7f;
    auto text = [&](const std::string& said, float at, float centreY, float scale, const glm::vec4& color, float room)
    {
        if (room <= 0.0f)
        {
            modelling.graphShortened++;
            return;
        }
        std::string shown = said;
        if (BendGUI::GetTextWidth(said, scale) > room + 0.5f)
        {
            std::vector<std::string> cut = BendGUI::WrapText(said, room, scale, BendGUI::TextWrapMode::Ellipsis);
            shown = cut.empty() ? std::string() : cut.front();
            modelling.graphShortened++;
        }
        BendGUI::DrawText(shown, at, BendGUI::GetCenteredTextBaseline(centreY, scale), scale, color);
    };

    // The project map's ground (D46, D53, D58): no card, the viewport's
    // colour edge to edge from the window's top, under the bar too, on every
    // frame, the ones before the map is read included (D56).
    BendGUI::DrawPanel(x, 0.0f, width, top + height, Theme::SceneBackground);
    BendGUI::BeginRoundedClip(x, top, width, height, 0.0f);
    sidePanelCards.push_back({x, top, width, height});
    modelling.graphRect = glm::vec4(x, top, width, height);

    const nlohmann::json graph = isObjects ? ModellingObjectsGraph() : ModellingStepsGraph();
    bool isRead = isObjects ? modelling.hasList
                            : modelling.hasDetail && TextAt(modelling.detail, "name") == modelling.chosenObject &&
                                  modelling.detail.contains("steps_graph");
    if (!isRead)
    {
        // Its dots up to the window's top while it is read, as after, out
        // of the map's clip, which begins under the bar.
        BendGUI::EndRoundedClip();
        DrawGraphGround(x, 0.0f, width, top + height, graphGrid, glm::vec2(x + graphGrid * 0.5f, top + graphGrid),
                        0.09f, true, 0.0f);
        BendGUI::BeginRoundedClip(x, top, width, height, 0.0f);
        std::string said = isObjects ? std::string("Reading the objects...")
                                     : "Reading " + modelling.chosenObject + "'s steps...";
        glm::vec4 color = Theme::TextGray;
        if (isObjects && !modelling.listProblem.empty())
        {
            said = modelling.listProblem;
            color = Theme::StatusDown;
        }
        else if (!isObjects && !modelling.detailProblem.empty())
        {
            said = modelling.detailProblem;
            color = Theme::StatusDown;
        }
        float room = width - inset * 2.0f;
        std::vector<std::string> lines = BendGUI::WrapText(said, room, labelScale);
        for (size_t line = 0; line < lines.size(); ++line)
        {
            BendGUI::DrawText(lines[line], x + inset,
                              BendGUI::GetCenteredTextBaseline(top + inset + 10.0f + 18.0f * (float)line, labelScale),
                              labelScale, color);
        }
        EndSidePanelCard();
        modelling.graphExtras = {{"read", false}};
        return;
    }

    // THE BOXES.
    const nlohmann::json nodes = graph.value("nodes", nlohmann::json::array());
    std::vector<GraphBox> boxes;
    const std::string pictureRoot =
        modelling.detail.contains("where") ? TextAt(modelling.detail["where"], "root") : std::string();
    std::map<std::string, int> boxOf;
    for (const nlohmann::json& node : nodes)
    {
        std::string id = TextAt(node, "id");
        GraphBox box;
        box.id = id;
        box.type = TextAt(node, "type");
        box.state = TextAt(node, "condition");
        box.why = TextAt(node, "condition_why");
        if (node.contains("step") && node["step"].is_object())
        {
            box.isStep = true;
            box.opensParts = id == "assemble" && IsModellingSet(modelling.chosenObject);
            box.isTurn = node["step"].value("turn", false);
            box.isMade = node["step"].value("made", false);
        }
        std::vector<std::string> wired;
        const nlohmann::json in = node.value("in", nlohmann::json::object());
        for (auto entry = in.begin(); entry != in.end(); ++entry)
        {
            wired.push_back(entry.key());
        }
        PortsOf(node, wired, box);
        PictureOf(node, pictureRoot, box);
        PlaceOf(node, graphGrid, box);
        if (node.contains("object") && node["object"].is_object())
        {
            // A BOX OF THE OBJECTS' MAP (D45): its words, its steps as dots,
            // and its model drawn, else its look.
            const nlohmann::json& object = node["object"];
            box.isObject = true;
            box.label = TextAt(object, "label");
            box.objectState = TextAt(object, "state");
            box.objectWord = TextAt(object, "word");
            if (object.contains("steps") && object["steps"].is_array())
            {
                for (const nlohmann::json& step : object["steps"])
                {
                    box.dots.push_back(step.is_string() ? step.get<std::string>() : std::string());
                }
            }
            std::string picture = TextAt(object, "picture");
            if (!picture.empty())
            {
                box.picturePath = picture;
                box.pictureVersion = TextAt(object, "pictureVersion");
                box.pictureOf = "image";
            }
        }
        boxOf[id] = (int)boxes.size();
        boxes.push_back(box);
    }
    // THE WIRES.
    std::vector<GraphWire> wires;
    auto finishWire = [&](GraphWire wire)
    {
        if (wire.fromBox < 0 || wire.toBox < 0 || wire.fromBox == wire.toBox)
        {
            return;
        }
        GraphBox& from = boxes[wire.fromBox];
        GraphBox& to = boxes[wire.toBox];
        for (GraphPort& port : from.outputs)
        {
            if (port.name == wire.output)
            {
                port.isWired = true;
                wire.kind = port.kind;
            }
        }
        for (GraphPort& port : to.inputs)
        {
            if (port.name == wire.input)
            {
                port.isWired = true;
            }
        }
        if (std::find(to.readsFrom.begin(), to.readsFrom.end(), wire.fromBox) == to.readsFrom.end())
        {
            to.readsFrom.push_back(wire.fromBox);
            from.readBy.push_back(wire.toBox);
        }
        wires.push_back(wire);
    };
    for (const nlohmann::json& written : graph.value("wires", nlohmann::json::array()))
    {
        auto from = boxOf.find(TextAt(written, "from"));
        auto to = boxOf.find(TextAt(written, "to"));
        GraphWire wire;
        wire.fromBox = from == boxOf.end() ? -1 : from->second;
        wire.toBox = to == boxOf.end() ? -1 : to->second;
        wire.input = TextAt(written, "input");
        wire.output = TextAt(written, "port");
        finishWire(wire);
    }

    // THE COLUMNS. Each box is right of every box it reads (its depth), then
    // moved as far right as what reads it lets it be, so a source stands
    // beside the node that takes it; the boxes are made in an order where
    // each reads only those before it.
    auto columnsOf = [&]()
    {
        int lastRank = 0;
        for (GraphBox& box : boxes)
        {
            for (int from : box.readsFrom)
            {
                box.rank = std::max(box.rank, boxes[from].rank + 1);
            }
            lastRank = std::max(lastRank, box.rank);
        }
        for (int index = (int)boxes.size() - 1; index >= 0; --index)
        {
            GraphBox& box = boxes[index];
            if (box.readBy.empty())
            {
                continue;
            }
            int latest = lastRank + 1;
            for (int reader : box.readBy)
            {
                latest = std::min(latest, boxes[reader].rank - 1);
            }
            box.rank = std::max(box.rank, latest);
        }
        std::vector<std::vector<int>> columns((size_t)lastRank + 1);
        for (int index = 0; index < (int)boxes.size(); ++index)
        {
            columns[(size_t)boxes[index].rank].push_back(index);
        }
        // Each column ordered by where what it reads, and then what reads it,
        // stands in theirs: fewer wires cross.
        auto placeColumn = [&](std::vector<int>& column)
        {
            for (size_t at = 0; at < column.size(); ++at)
            {
                boxes[column[at]].place = ((float)at + 0.5f) / (float)column.size();
            }
        };
        for (std::vector<int>& column : columns)
        {
            placeColumn(column);
        }
        for (int sweep = 0; sweep < 4; ++sweep)
        {
            bool isForward = sweep % 2 == 0;
            for (size_t step = 0; step < columns.size(); ++step)
            {
                std::vector<int>& column = columns[isForward ? step : columns.size() - 1 - step];
                std::vector<std::pair<float, int>> keyed;
                for (size_t at = 0; at < column.size(); ++at)
                {
                    const GraphBox& box = boxes[column[at]];
                    const std::vector<int>& others = isForward ? box.readsFrom : box.readBy;
                    float key = box.place;
                    if (!others.empty())
                    {
                        float sum = 0.0f;
                        for (int other : others)
                        {
                            sum += boxes[other].place;
                        }
                        key = sum / (float)others.size();
                    }
                    keyed.push_back({key, column[at]});
                }
                std::stable_sort(keyed.begin(), keyed.end(),
                                 [](const std::pair<float, int>& left, const std::pair<float, int>& right)
                                 {
                                     return left.first < right.first;
                                 });
                for (size_t at = 0; at < keyed.size(); ++at)
                {
                    column[at] = keyed[at].second;
                }
                placeColumn(column);
            }
        }
        return columns;
    };
    std::vector<std::vector<int>> columns = columnsOf();

    float headingRoom = width - inset * 2.0f;
    const float legendHeight = 22.0f;
    float areaTop = top + inset;
    float areaBottom = bottom - inset - legendHeight;
    float areaWidth = width - inset * 2.0f;
    float areaHeight = std::max(areaBottom - areaTop, 40.0f);

    // THE PLACES (G6). A move made here that the reading does not hold yet is
    // laid over what it tells: let go once the reading agrees, or at once
    // when the pipeline refused it; the graph is read again as soon as one
    // is written.
    for (auto move = modelling.graphMoves.begin(); move != modelling.graphMoves.end();)
    {
        int outcome = move->second.outcome ? move->second.outcome->load() : 1;
        auto found = boxOf.find(move->first);
        bool isShown = found != boxOf.end();
        bool agrees = false;
        if (isShown)
        {
            const GraphBox& told = boxes[found->second];
            agrees = move->second.isAuto ? !told.isPlaced
                                         : told.isPlaced && glm::distance(told.placedAt, move->second.at) < 0.11f;
        }
        if (outcome == 2 || (outcome == 1 && (agrees || !isShown)))
        {
            move = modelling.graphMoves.erase(move);
            continue;
        }
        if (outcome == 1 && !move->second.isReadAgain)
        {
            // Read again at once: the list tells the objects' map's places,
            // the detail the step map's.
            move->second.isReadAgain = true;
            if (isObjects)
            {
                modelling.listStarted = std::chrono::steady_clock::time_point();
            }
            else
            {
                modelling.detailStarted = std::chrono::steady_clock::time_point();
            }
        }
        if (isShown)
        {
            boxes[found->second].isPlaced = !move->second.isAuto;
            boxes[found->second].placedAt = move->second.at;
        }
        ++move;
    }
    // THE CHOSEN (G11): nodes chosen together, by a rectangle drawn on the
    // map, a Shift click on a box or show_modelling_panel's graphSelected.
    // One no longer shown is none of them.
    auto isAmong = [](const std::vector<std::string>& ids, const std::string& id)
    {
        return std::find(ids.begin(), ids.end(), id) != ids.end();
    };
    if (!boxes.empty())
    {
        std::vector<std::string> shownOnes;
        for (const std::string& id : modelling.graphSelected)
        {
            if (boxOf.count(id) > 0)
            {
                shownOnes.push_back(id);
            }
        }
        modelling.graphSelected = shownOnes;
    }
    // GLFW's Shift keys. Input.h keeps GLFW out of the headers.
    const int leftShiftKey = 340;
    const int rightShiftKey = 344;
    bool isShiftDown = Input::Editor::IsKeyDown(leftShiftKey) || Input::Editor::IsKeyDown(rightShiftKey);
    // A box held: a press on a box takes hold of it, and once the pointer
    // has gone a few points it is dragged, standing where the pointer takes
    // it; let go, it is put there (move_graph_node), and a hold that never
    // became a drag is the box's click.
    float areaLeft = x + inset;
    glm::vec2 pointerNow((float)BendGUI::PointerX(), (float)BendGUI::PointerY());
    // A step's card over the map.
    bool isPointerOverCard = modelling.stepCardRect.z > 0.0f &&
                             IsInside(RectJson(modelling.stepCardRect.x, modelling.stepCardRect.y,
                                               modelling.stepCardRect.z, modelling.stepCardRect.w),
                                      pointerNow.x, pointerNow.y);
    // The map is the whole window (G9), under its legend: the pointer is the
    // map's wherever neither it nor a step's card stands.
    auto isPointerOn = [&](const glm::vec4& rect)
    {
        return rect.z > 0.0f && IsInside(RectJson(rect.x, rect.y, rect.z, rect.w), pointerNow.x, pointerNow.y);
    };
    bool isPointerOverArea = BendGUI::IsPointerOver(x, top, width, height) && !isPointerOverCard &&
                             !isPointerOn(modelling.graphLegendRect) &&
                             !isPointerOn(modelling.graphZoomRect);
    float scaleBefore = std::max(modelling.graphScale, 0.01f);
    if (modelling.graphHeldBox.empty() && isPointerOverArea && BendGUI::WasLeftMousePressed())
    {
        // The one drawn last is the one on top.
        for (const nlohmann::json& shown : boxesBefore)
        {
            if (IsInside(shown["rect"], pointerNow.x, pointerNow.y))
            {
                modelling.graphHeldBox = shown["id"].get<std::string>();
                modelling.graphHeldFrom = pointerNow;
                modelling.graphHeldAt = glm::vec2(shown["at"][0].get<float>(), shown["at"][1].get<float>());
                modelling.isGraphBoxDragged = false;
            }
        }
        // A chosen box takes every chosen one with it, each from where it
        // stands.
        modelling.graphHeldGroup.clear();
        if (!modelling.graphHeldBox.empty() && isAmong(modelling.graphSelected, modelling.graphHeldBox))
        {
            for (const nlohmann::json& shown : boxesBefore)
            {
                std::string id = shown["id"].get<std::string>();
                if (isAmong(modelling.graphSelected, id))
                {
                    modelling.graphHeldGroup[id] = glm::vec2(shown["at"][0].get<float>(), shown["at"][1].get<float>());
                }
            }
        }
    }
    std::string droppedBox;
    glm::vec2 droppedAt(0.0f);
    nlohmann::json droppedPlaces = nlohmann::json::object();
    bool isDragLetGo = false;
    if (!modelling.graphHeldBox.empty())
    {
        auto held = boxOf.find(modelling.graphHeldBox);
        const float dragStart = 4.0f;
        if (held == boxOf.end())
        {
            modelling.graphHeldBox.clear();
            modelling.isGraphBoxDragged = false;
            modelling.graphHeldGroup.clear();
        }
        else
        {
            bool isDown = BendGUI::IsLeftMouseDown();
            if (isDown && !modelling.isGraphBoxDragged &&
                glm::distance(pointerNow, modelling.graphHeldFrom) > dragStart)
            {
                modelling.isGraphBoxDragged = true;
            }
            if (modelling.isGraphBoxDragged)
            {
                glm::vec2 standsAt = modelling.graphHeldAt + (pointerNow - modelling.graphHeldFrom) / scaleBefore;
                standsAt = OnGrid(standsAt, graphGrid);
                isDragLetGo = !isDown;
                if (modelling.graphHeldGroup.size() > 1)
                {
                    // The chosen moved together: each as far as the held one,
                    // so they keep their places among themselves; let go
                    // where they stood, nothing is written.
                    glm::vec2 movedBy = standsAt - modelling.graphHeldAt;
                    for (const auto& member : modelling.graphHeldGroup)
                    {
                        auto found = boxOf.find(member.first);
                        if (found == boxOf.end())
                        {
                            continue;
                        }
                        GraphBox& box = boxes[found->second];
                        glm::vec2 memberAt = member.second + movedBy;
                        box.isPlaced = true;
                        box.placedAt = memberAt;
                        box.isHeld = isDown;
                        box.heldAt = member.second;
                        if (!isDown && (movedBy.x != 0.0f || movedBy.y != 0.0f))
                        {
                            droppedPlaces[box.id] = {memberAt.x, memberAt.y};
                        }
                    }
                }
                else
                {
                    GraphBox& box = boxes[held->second];
                    box.isPlaced = true;
                    box.placedAt = standsAt;
                    box.isHeld = isDown;
                    box.heldAt = modelling.graphHeldAt;
                    if (!isDown)
                    {
                        droppedBox = box.id;
                        droppedAt = box.placedAt;
                    }
                }
            }
            if (!isDown)
            {
                modelling.graphHeldBox.clear();
                modelling.isGraphBoxDragged = false;
                modelling.graphHeldGroup.clear();
            }
        }
    }

    // THE LAYOUT (G7), in the map's units: every box as wide as its
    // kind of map has them (ObjectBoxCells, StepBoxCells, GraphBoxCells; D68
    // to D70), a longer word cut, and as tall as the cells that hold it (G12); a
    // column a box's width and three cells on from the one before; down a
    // column each box on the grid's next line that leaves it half a cell
    // under the one above, which is a cell; the columns centred on the
    // tallest, to the grid. THE SCALE: the boxes as large as the map lets
    // all of them stand whole in it, up to a quarter over their own size.
    glm::vec2 layoutLeast(0.0f);
    auto layOut = [&](float scale, float& outWidth, float& outHeight)
    {
        GraphMeasure measure;
        measure.scale = scale;
        measure.labelScale = labelScale * scale;
        measure.smallScale = smallScale * scale;
        measure.padding = std::round(7.0f * scale);
        const float grid = graphGrid;
        const float columnGap = grid * 3.0f;
        const float leastRowGap = grid * 0.5f;
        measure.columnGap = std::round(columnGap * scale);
        measure.rowGap = std::round(leastRowGap * scale);
        measure.grid = grid;
        for (GraphBox& box : boxes)
        {
            MeasureBox(box, measure);
        }
        float cellsWide = isObjects ? ObjectBoxCells : StepBoxCells;
        float widthInUnits = cellsWide * grid;
        float boxWidth = std::round(widthInUnits * scale);
        for (GraphBox& box : boxes)
        {
            box.width = boxWidth;
            box.cellsWide = (int)std::lround(widthInUnits / grid);
        }
        // Each map's columns from its own corner.
        auto layColumns = [&](const std::vector<std::vector<int>>& laid)
        {
            float tallest = 0.0f;
            std::vector<float> columnHeights;
            for (size_t at = 0; at < laid.size(); ++at)
            {
                float down = 0.0f;
                float bottom = 0.0f;
                for (int index : laid[at])
                {
                    GraphBox& box = boxes[index];
                    box.at = glm::vec2((float)at * (widthInUnits + columnGap), down);
                    bottom = down + box.height / scale;
                    down = std::ceil((bottom + leastRowGap) / grid) * grid;
                }
                columnHeights.push_back(bottom);
                tallest = std::max(tallest, bottom);
            }
            for (size_t at = 0; at < laid.size(); ++at)
            {
                float lowered = std::floor((tallest - columnHeights[at]) * 0.5f / grid) * grid;
                for (int index : laid[at])
                {
                    boxes[index].at.y += lowered;
                }
            }
        };
        layColumns(columns);
        // A node the user put somewhere stands there, whatever its column;
        // the map is as large as all of them need, its least corner the
        // content's. A box held counts where it stood when it was taken
        // hold of, so the map stays still under the drag.
        glm::vec2 least(0.0f);
        glm::vec2 most(0.0f);
        bool isFirst = true;
        for (GraphBox& box : boxes)
        {
            if (box.isPlaced)
            {
                box.at = box.placedAt;
            }
        }
        for (GraphBox& box : boxes)
        {
            glm::vec2 corner = box.isHeld ? box.heldAt : box.at;
            glm::vec2 otherCorner = corner + glm::vec2(box.width, box.height) / scale;
            least = isFirst ? corner : glm::min(least, corner);
            most = isFirst ? otherCorner : glm::max(most, otherCorner);
            isFirst = false;
        }
        for (GraphBox& box : boxes)
        {
            box.x = std::round((box.at.x - least.x) * scale);
            box.y = std::round((box.at.y - least.y) * scale);
        }
        layoutLeast = least;
        outWidth = std::max(std::ceil((most.x - least.x) * scale), 0.0f);
        outHeight = std::max(std::ceil((most.y - least.y) * scale), 0.0f);
        return measure;
    };
    float naturalWidth = 0.0f;
    float naturalHeight = 0.0f;
    layOut(1.0f, naturalWidth, naturalHeight);
    // The ports' dots stand out of the boxes on either side: the columns
    // fit inside that much less than the area, so the last one's never
    // meets the frame.
    float fitWidth = areaWidth - 10.0f;
    float fitHeight = areaHeight - 10.0f;
    float fitsWidth = naturalWidth > 0.0f ? fitWidth / naturalWidth : 1.0f;
    float fitsHeight = naturalHeight > 0.0f ? fitHeight / naturalHeight : 1.0f;
    // The whole map, down and across: nothing of it is cut at zoom 1,
    // however small that makes the boxes, and the zoom brings them near.
    float scale = std::max(std::min({1.25f, fitsWidth, fitsHeight}), 0.05f);
    float contentWidth = 0.0f;
    float contentHeight = 0.0f;
    GraphMeasure measure = layOut(scale, contentWidth, contentHeight);
    // Text is not quite in proportion to its scale: once more if it spills.
    for (int again = 0; again < 4 && (contentWidth > fitWidth || contentHeight > fitHeight); ++again)
    {
        scale *= std::min((fitWidth - 1.0f) / contentWidth, (fitHeight - 1.0f) / contentHeight);
        measure = layOut(scale, contentWidth, contentHeight);
    }

    // THE ZOOM (G5): the wheel over the map takes the size a step up or down
    // a notch, about the point under the pointer; a drag of the right or the
    // middle button begun on the map moves it (G11: the left button's draws
    // the rectangle that chooses). The size that fits is 1.
    double wheelNotches = Contexts::Get<UIService>()->frameScrollDelta;
    if (isPointerOverArea && wheelNotches != 0.0 && modelling.graphContent.x > 0.0f && modelling.graphContent.y > 0.0f)
    {
        float zoomed = modelling.graphZoom * std::pow(ModellingPanel::GraphZoomStep, (float)wheelNotches);
        zoomed = std::clamp(zoomed, ModellingPanel::GraphZoomLeast, ModellingPanel::GraphZoomMost);
        if (std::abs(zoomed - 1.0f) < 0.04f)
        {
            // The size that fits is come back to, not passed by a hair.
            zoomed = 1.0f;
        }
        if (zoomed != modelling.graphZoom)
        {
            modelling.graphZoom = zoomed;
            modelling.hasGraphAnchor = true;
            modelling.isGraphAnchorAtMiddle = false;
            modelling.graphAnchorAt = pointerNow;
            modelling.graphAnchorOf = (pointerNow - modelling.graphOrigin) / modelling.graphContent;
        }
    }
    bool isPanDown =
        Input::Editor::IsMouseDown(MouseButton::Right) || Input::Editor::IsMouseDown(MouseButton::Middle);
    if (isPanDown && !modelling.wasGraphPanDown && isPointerOverArea)
    {
        modelling.isGraphDragged = true;
        modelling.graphDragFrom = pointerNow;
    }
    modelling.wasGraphPanDown = isPanDown;
    if (modelling.isGraphDragged)
    {
        if (isPanDown)
        {
            modelling.graphPan += pointerNow.x - modelling.graphDragFrom.x;
            modelling.graphScroll += pointerNow.y - modelling.graphDragFrom.y;
            modelling.graphDragFrom = pointerNow;
        }
        else
        {
            modelling.isGraphDragged = false;
        }
    }
    if (modelling.graphZoom != 1.0f)
    {
        scale *= modelling.graphZoom;
        measure = layOut(scale, contentWidth, contentHeight);
    }
    modelling.graphScale = scale;

    // Where the boxes stand in the window: centred in the area along each
    // way they fit in, and along a way they are larger than it moved, as far
    // as their edges let them. A zoom or a place asked for puts its point of
    // the boxes where it was asked to stand.
    bool isWider = contentWidth > areaWidth;
    bool isTaller = contentHeight > areaHeight;
    // Unmoved they stand in the map's middle; moved (G8), as far as leaves a
    // strip of them in the map, so the map is never lost.
    glm::vec2 centred(areaLeft + (areaWidth - contentWidth) * 0.5f, areaTop + (areaHeight - contentHeight) * 0.5f);
    if (modelling.hasGraphAnchor)
    {
        glm::vec2 standsAt = modelling.isGraphAnchorAtMiddle
                                 ? glm::vec2(areaLeft + areaWidth * 0.5f, areaTop + areaHeight * 0.5f)
                                 : modelling.graphAnchorAt;
        modelling.graphPan = standsAt.x - modelling.graphAnchorOf.x * contentWidth - centred.x;
        modelling.graphScroll = standsAt.y - modelling.graphAnchorOf.y * contentHeight - centred.y;
        modelling.hasGraphAnchor = false;
    }
    auto heldIn = [](float moved, float middle, float areaStart, float areaLength, float contentLength)
    {
        const float strip = 48.0f;
        float left = std::min(strip, contentLength);
        float least = areaStart + left - contentLength;
        float most = areaStart + areaLength - left;
        if (least > most)
        {
            return 0.0f;
        }
        return std::clamp(middle + moved, least, most) - middle;
    };
    modelling.graphPan = heldIn(modelling.graphPan, centred.x, areaLeft, areaWidth, contentWidth);
    modelling.graphScroll = heldIn(modelling.graphScroll, centred.y, areaTop, areaHeight, contentHeight);
    float originX = std::round(centred.x + modelling.graphPan);
    float originY = std::round(centred.y + modelling.graphScroll);
    modelling.graphOrigin = glm::vec2(originX, originY);
    modelling.graphContent = glm::vec2(contentWidth, contentHeight);
    modelling.graphArea = glm::vec4(areaLeft, areaTop, areaWidth, areaHeight);

    // The ground: the grid's points, as far apart as the scale makes a
    // cell, so they are zoomed and moved with the boxes. Nearer than twenty
    // points they fade, gone at ten, where every second one is all that is
    // drawn: the next grid up, whose points are among these.
    {
        const float ground = 0.09f;
        // The dots are the cells' corners: the objects' map's are the
        // project map's, 22 points apart at its own size (D46, D48).
        float spacing = graphGrid * scale;
        while (spacing < 10.0f)
        {
            spacing *= 2.0f;
        }
        float fine = std::clamp((spacing - 10.0f) / 10.0f, 0.0f, 1.0f);
        glm::vec2 through(originX - layoutLeast.x * scale, originY - layoutLeast.y * scale);
        DrawGraphGround(x, top, width, height, spacing, through, ground * fine, true);
        DrawGraphGround(x, top, width, height, spacing * 2.0f, through, ground * (1.0f - fine), true);
        if (top > 0.0f)
        {
            // Under the top bar too (D47): the ground goes on up to the
            // window's top, its dots in the same rows, and the bar draws only
            // its card over it. The strip reaches four points into the map,
            // where the map's own dots begin. The boxes and wires go on up
            // under it as well, cut at the window's top and not the bar's
            // bottom (D52), so they show around the bar's card as the dots do.
            BendGUI::EndRoundedClip();
            BendGUI::DrawPanel(x, 0.0f, width, top, Theme::SceneBackground);
            DrawGraphGround(x, 0.0f, width, top + 8.0f, spacing, through, ground * fine, true, 0.0f);
            DrawGraphGround(x, 0.0f, width, top + 8.0f, spacing * 2.0f, through, ground * (1.0f - fine), true, 0.0f);
            BendGUI::BeginRoundedClip(x, 0.0f, width, top + height, 0.0f);
        }
    }

    float pointerX = (float)BendGUI::PointerX();
    float pointerY = (float)BendGUI::PointerY();
    bool isPointerOverMap = BendGUI::IsPointerOver(x, top, width, height) &&
                            !(modelling.stepCardRect.z > 0.0f &&
                              IsInside(RectJson(modelling.stepCardRect.x, modelling.stepCardRect.y,
                                                modelling.stepCardRect.z, modelling.stepCardRect.w),
                                       pointerX, pointerY));

    // The boxes are cut by the card alone (G9), its own rounded clip: they
    // go under the heading and the legend, to its edges.
    bool isScrolling = isWider || isTaller;
    for (GraphBox& box : boxes)
    {
        box.x = std::round(originX + box.x);
        box.y = std::round(originY + box.y);
        for (size_t at = 0; at < box.inputs.size(); ++at)
        {
            box.inputs[at].at = glm::vec2(box.x, box.y + box.headerHeight + box.rowHeight * ((float)at + 0.5f));
        }
        for (size_t at = 0; at < box.outputs.size(); ++at)
        {
            box.outputs[at].at =
                glm::vec2(box.x + box.width, box.y + box.headerHeight + box.rowHeight * ((float)at + 0.5f));
        }
    }

    // The wires, under the boxes: from an output's dot to an input's, in the
    // kind's colour, dashed into a setting.
    std::vector<std::string> kindsShown;
    for (const GraphWire& wire : wires)
    {
        const GraphBox& from = boxes[wire.fromBox];
        const GraphBox& to = boxes[wire.toBox];
        glm::vec2 start(from.x + from.width, from.y + from.titleHeight * 0.5f);
        glm::vec2 end(to.x, to.y + to.titleHeight * 0.5f);
        for (const GraphPort& port : from.outputs)
        {
            if (port.name == wire.output)
            {
                start = port.at;
            }
        }
        for (const GraphPort& port : to.inputs)
        {
            if (port.name == wire.input)
            {
                end = port.at;
            }
        }
        float reach = std::max(std::abs(end.x - start.x) * 0.45f, 24.0f * scale);
        glm::vec4 color = KindColor(wire.kind);
        color.a *= 0.85f;
        BendGUI::DrawCurve(start, start + glm::vec2(reach, 0.0f), end - glm::vec2(reach, 0.0f), end, 1.5f, color);
        if (std::find(kindsShown.begin(), kindsShown.end(), wire.kind) == kindsShown.end())
        {
            kindsShown.push_back(wire.kind);
        }
        modelling.graphWires.push_back({{"from", from.id},
                                        {"output", wire.output},
                                        {"to", to.id},
                                        {"input", wire.input},
                                        {"kind", wire.kind},
                                        {"start", {start.x, start.y}},
                                        {"end", {end.x, end.y}}});
    }

    // THE RECTANGLE (G11): a press of the left button on the map outside the
    // boxes, dragged, draws one, and the boxes it touches are the chosen
    // (with Shift, added to those chosen before); let go without a drag it
    // is a click on the map, which chooses none.
    std::vector<std::string> bandSelected;
    glm::vec4 bandRect(0.0f);
    bool isBandShown = false;
    bool isBandLetGo = false;
    if (modelling.isGraphBandDrawn)
    {
        if (glm::distance(pointerNow, modelling.graphBandFrom) > 4.0f)
        {
            modelling.isGraphBandWide = true;
        }
        if (modelling.isGraphBandAdding)
        {
            bandSelected = modelling.graphBandBase;
        }
        if (modelling.isGraphBandWide)
        {
            glm::vec2 from = modelling.graphOrigin + modelling.graphBandFromOnMap * scale;
            glm::vec2 least = glm::min(from, pointerNow);
            glm::vec2 most = glm::max(from, pointerNow);
            bandRect = glm::vec4(least.x, least.y, most.x - least.x, most.y - least.y);
            isBandShown = true;
            for (const GraphBox& box : boxes)
            {
                bool isTouched = box.x < most.x && box.x + box.width > least.x && box.y < most.y &&
                                 box.y + box.height > least.y;
                if (isTouched && !isAmong(bandSelected, box.id))
                {
                    bandSelected.push_back(box.id);
                }
            }
        }
        if (!BendGUI::IsLeftMouseDown())
        {
            modelling.isGraphBandDrawn = false;
            modelling.isGraphBandWide = false;
            isBandLetGo = true;
        }
    }
    bool isBandBusy = modelling.isGraphBandDrawn || isBandLetGo;
    const std::vector<std::string>& selectedNow = isBandBusy ? bandSelected : modelling.graphSelected;

    // The boxes.
    std::string clickedBox;
    for (GraphBox& box : boxes)
    {
        // A step's box is chosen while its card is open.
        bool isChosen = box.isStep ? modelling.chosenStep == box.id && modelling.isStepCardOpen
                                    : box.id == "new" && modelling.form == ModellingPanel::Form::Object;
        glm::vec4 stroke = Theme::Border;
        float strokeWidth = Theme::StrokeRegular;
        std::string word = BoxWord(box);
        if (word == "stale" || word == "waits for you")
        {
            stroke = Theme::StatusWaiting;
            strokeWidth = 1.5f;
        }
        else if (word == "failed" || word == "to mend")
        {
            stroke = Theme::StatusDown;
            strokeWidth = 1.5f;
        }
        else if (word == "working")
        {
            stroke = Theme::AppSign;
            strokeWidth = 1.5f;
        }
        bool isBoxSelected = isAmong(selectedNow, box.id);
        if (isChosen || isBoxSelected)
        {
            stroke = Theme::Selection;
            strokeWidth = 1.5f;
        }
        glm::vec4 fill = isChosen ? Theme::ButtonHover : Theme::Button;
        bool isBoxPressed = BendGUI::DrawButton(box.x, box.y, box.width, box.height, fill, Theme::ButtonHover,
                                                Theme::RadiusButton, strokeWidth, stroke) &&
                            isPointerOverArea && !isBandBusy;
        float padding = measure.padding;
        float lineOne = box.y + padding + 8.0f * scale;
        float lineTwo = lineOne + 15.0f * scale;
        DrawStateDot(box.x + padding, lineOne - 3.5f * scale, 7.0f * scale, word);
        float idX = box.x + padding + 12.0f * scale;
        float titleRight = box.x + box.width - padding;
        text(BoxLabel(box), idX, lineOne, measure.labelScale, Theme::TextLightGray, titleRight - idX);
        text(BoxSubtitle(box), box.x + padding, lineTwo, measure.smallScale, StateColor(word),
             box.width - padding * 2.0f);
        // An object's steps, a dot each in the step's colour, under its two
        // lines.
        nlohmann::json dotsShown;
        if (box.dotsHeight > 0.0f)
        {
            float dotSize = std::round(5.0f * scale);
            float dotsY = box.y + box.titleHeight - box.dotsHeight + (box.dotsHeight - dotSize) * 0.5f - 2.0f * scale;
            for (size_t at = 0; at < box.dots.size(); ++at)
            {
                BendGUI::DrawPanel(box.x + padding + (float)at * DotStep * scale, dotsY, dotSize, dotSize,
                                   StepColor(box.dots[at]), dotSize * 0.5f);
            }
            dotsShown = RectJson(box.x + padding, dotsY, (float)box.dots.size() * DotStep * scale, dotSize);
        }
        // Its picture, in the middle under its two lines: a fill until it is
        // read.
        nlohmann::json pictureShown;
        if (box.pictureSide > 0.0f)
        {
            float pictureX = std::round(box.x + (box.width - box.pictureSide) * 0.5f);
            float pictureY = box.y + box.titleHeight;
            bool isDrawn = DrawModellingThumb(box.picturePath, box.pictureVersion, false, pictureX, pictureY,
                                              box.pictureSide, box.pictureSide);
            pictureShown = {{"rect", RectJson(pictureX, pictureY, box.pictureSide, box.pictureSide)},
                            {"path", box.picturePath},
                            {"of", box.pictureOf},
                            {"drawn", isDrawn}};
        }
        // Its ports: an input's dot on the left edge, an output's on the
        // right, filled where a wire is, in the kind's colour.
        float dot = std::round(6.0f * scale);
        // An input's name has the room the outputs leave it, and the other
        // way round, as MeasureBox made the box.
        float inputRoom = box.width - box.widestOut - 7.0f * scale - 4.0f * scale;
        float outputRoom = box.width - box.widestIn - 7.0f * scale - 4.0f * scale;
        nlohmann::json inputs = nlohmann::json::array();
        nlohmann::json outputs = nlohmann::json::array();
        for (const GraphPort& port : box.inputs)
        {
            glm::vec4 color = KindColor(port.kind);
            BendGUI::DrawPanel(port.at.x - dot * 0.5f, port.at.y - dot * 0.5f, dot, dot,
                               port.isWired ? color : glm::vec4(Theme::Background), dot * 0.5f, 1.2f, color);
            text(port.name, port.at.x + 7.0f * scale, port.at.y, measure.smallScale,
                 port.isWired ? glm::vec4(Theme::TextGray) : dim, inputRoom);
            inputs.push_back({{"name", port.name}, {"kind", port.kind}, {"wired", port.isWired},
                              {"at", {port.at.x, port.at.y}}});
        }
        for (const GraphPort& port : box.outputs)
        {
            glm::vec4 color = KindColor(port.kind);
            BendGUI::DrawPanel(port.at.x - dot * 0.5f, port.at.y - dot * 0.5f, dot, dot,
                               port.isWired ? color : glm::vec4(Theme::Background), dot * 0.5f, 1.2f, color);
            float nameWidth = BendGUI::GetTextWidth(port.name, measure.smallScale);
            text(port.name, port.at.x - 7.0f * scale - nameWidth, port.at.y, measure.smallScale,
                 port.isWired ? glm::vec4(Theme::TextGray) : dim, outputRoom);
            outputs.push_back({{"name", port.name}, {"kind", port.kind}, {"wired", port.isWired},
                               {"at", {port.at.x, port.at.y}}});
        }
        if (isBoxPressed)
        {
            clickedBox = box.id;
        }
        nlohmann::json shown = {{"id", box.id},
                                {"type", box.type},
                                {"condition", box.state},
                                {"why", box.why},
                                {"word", word},
                                {"rank", box.rank},
                                {"rect", RectJson(box.x, box.y, box.width, box.height)},
                                {"step", box.isStep},
                                {"chosen", isChosen},
                                {"selected", isBoxSelected},
                                {"cells", {box.cellsWide, box.cellsHigh}},
                                {"inputs", inputs},
                                {"outputs", outputs}};
        if (box.opensParts)
        {
            shown["opensParts"] = true;
        }
        if (box.isObject)
        {
            // A box of the objects' map (D45): the name it shows, its state
            // and word as the map says them, and its steps' dots.
            shown["object"] = {{"label", BoxLabel(box)},
                               {"state", box.objectState},
                               {"word", box.objectWord},
                               {"subtitle", BoxSubtitle(box)},
                               {"steps", box.dots},
                               {"dots", dotsShown}};
        }
        if (!pictureShown.is_null())
        {
            shown["picture"] = pictureShown;
        }
        // Where its corner stands in the map's units, and whether the user
        // put it there.
        shown["at"] = {box.at.x, box.at.y};
        shown["placed"] = box.isPlaced;
        modelling.graphBoxes.push_back(shown);
    }
    // The rectangle being drawn, over the boxes.
    if (isBandShown && modelling.isGraphBandDrawn)
    {
        BendGUI::DrawPanel(bandRect.x, bandRect.y, bandRect.z, bandRect.w, WithAlphaOf(Theme::Selection, 0.12f), 2.0f,
                           1.0f, WithAlphaOf(Theme::Selection, 0.8f));
    }
    float aboutY = bottom - inset - legendHeight * 0.5f;
    float aboutX = x + inset;
    const float chipHeight = 18.0f;
    std::string pressed;
    nlohmann::json pressedArgs;
    nlohmann::json chips = nlohmann::json::array();
    auto chip = [&](const std::string& said, const glm::vec4& color, const nlohmann::json& args, const std::string& kind,
                    float givenWidth = 0.0f)
    {
        float chipWidth = std::max(ChipWidth(said, smallScale, Theme::TextInset), givenWidth);
        if (aboutX + chipWidth > x + inset + headingRoom)
        {
            modelling.graphShortened++;
            return;
        }
        float chipY = aboutY - chipHeight * 0.5f;
        if (BendGUI::DrawButton(aboutX, chipY, chipWidth, chipHeight, Theme::Button, Theme::ButtonHover,
                                Theme::RadiusButtonSmall, 0.0f, Theme::Border) &&
            isPointerOverMap)
        {
            pressedArgs = args;
            pressed = kind;
        }
        BendGUI::DrawText(said, aboutX + (chipWidth - BendGUI::GetTextWidth(said, smallScale)) * 0.5f,
                          BendGUI::GetCenteredTextBaseline(aboutY, smallScale), smallScale, color);
        chips.push_back({{"kind", kind}, {"text", said}, {"args", args},
                         {"rect", RectJson(aboutX, chipY, chipWidth, chipHeight)}});
        aboutX += chipWidth + 6.0f;
    };
    int placedCount = 0;
    for (const GraphBox& box : boxes)
    {
        placedCount += box.isPlaced ? 1 : 0;
    }
    bool isTidyPressed = false;
    // Boxes that overlap: none, when it reads whole.
    for (size_t first = 0; first < boxes.size(); ++first)
    {
        for (size_t second = first + 1; second < boxes.size(); ++second)
        {
            const GraphBox& one = boxes[first];
            const GraphBox& other = boxes[second];
            if (one.x < other.x + other.width - 0.5f && other.x < one.x + one.width - 0.5f &&
                one.y < other.y + other.height - 0.5f && other.y < one.y + one.height - 0.5f)
            {
                modelling.graphOverlaps++;
            }
        }
    }

    // THE CARD'S BOTTOM RIGHT (G10), over the map, on one row: the legend,
    // then tidy while a node is put somewhere by hand, then the zoom. The
    // buttons' group is measured first, since the legend ends where it
    // begins.
    const float between = 6.0f;
    const float afterTidy = 6.0f;
    float percentWidth = ChipWidth("400%", smallScale, Theme::TextInset);
    float groupWidth = ChipWidth("-", smallScale, Theme::TextInset) + between + percentWidth + between +
                       ChipWidth("+", smallScale, Theme::TextInset);
    if (placedCount > 0)
    {
        groupWidth += ChipWidth("tidy", smallScale, Theme::TextInset) + between + afterTidy;
    }
    float groupLeft = x + width - inset - groupWidth - 1.0f;
    float legendY = bottom - inset - legendHeight * 0.5f;

    // The legend: each kind a wire carries here, in its colour, as many as
    // there is room for left of the buttons, ending beside them.
    const float legendLine = 16.0f;
    const float legendGap = 16.0f;
    float legendEnd = groupLeft - legendGap;
    float legendWidth = 0.0f;
    size_t legendCount = 0;
    for (const std::string& kind : kindsShown)
    {
        float entryWidth = legendLine + 5.0f + BendGUI::GetTextWidth(kind, smallScale);
        float widthWithIt = legendWidth + (legendCount > 0 ? legendGap : 0.0f) + entryWidth;
        if (legendEnd - widthWithIt < x + inset)
        {
            modelling.graphShortened++;
            break;
        }
        legendWidth = widthWithIt;
        legendCount++;
    }
    float legendX = legendEnd - legendWidth;
    float legendTop = legendY - legendHeight * 0.5f;
    float legendLeft = legendX - 8.0f;
    if (legendCount > 0)
    {
        // One ground under the legend and the buttons, so a box drawn under
        // them does not read through.
        BendGUI::DrawPanel(legendLeft, legendTop, x + width - 2.0f - legendLeft, bottom - 2.0f - legendTop,
                           WithAlphaOf(Theme::SceneBackground, 0.88f), Theme::RadiusButton);
    }
    nlohmann::json legend = nlohmann::json::array();
    for (size_t index = 0; index < legendCount; index++)
    {
        const std::string& kind = kindsShown[index];
        glm::vec4 color = KindColor(kind);
        float kindWidth = BendGUI::GetTextWidth(kind, smallScale);
        glm::vec2 start(legendX, legendY);
        glm::vec2 end(legendX + legendLine, legendY);
        BendGUI::DrawCurve(start, start, end, end, 1.5f, color);
        text(kind, legendX + legendLine + 5.0f, legendY, smallScale, Theme::TextGray, kindWidth + 1.0f);
        legend.push_back(kind);
        legendX += legendLine + 5.0f + kindWidth + legendGap;
    }
    modelling.graphLegendRect = glm::vec4(0.0f);
    if (legendCount > 0)
    {
        modelling.graphLegendRect =
            glm::vec4(legendLeft, legendTop, groupLeft - 6.0f - legendLeft, bottom - 2.0f - legendTop);
    }
    // The zoom: a step out, the size it is at (a press goes back to the one
    // that fits, the graph in the map's middle), a step in. The percent is
    // as wide as its widest, so the other two stand still as the size
    // changes. Left of them tidy: every node given back to the layout.
    {
        float zoomOut = std::max(modelling.graphZoom / ModellingPanel::GraphZoomStep, ModellingPanel::GraphZoomLeast);
        float zoomIn = std::min(modelling.graphZoom * ModellingPanel::GraphZoomStep, ModellingPanel::GraphZoomMost);
        glm::vec4 atEnd = dim;
        aboutX = groupLeft;
        aboutY = legendY;
        if (placedCount > 0)
        {
            std::string before = pressed;
            chip("tidy", Theme::TextLightGray, nlohmann::json::object(), "tidy");
            if (pressed == "tidy")
            {
                isTidyPressed = true;
                pressed = before;
            }
            aboutX += afterTidy;
        }
        chip("-", zoomOut < modelling.graphZoom ? glm::vec4(Theme::TextLightGray) : atEnd, {{"graphZoom", zoomOut}},
             "zoomOut");
        bool isAsItFits = modelling.graphZoom == 1.0f && modelling.graphPan == 0.0f && modelling.graphScroll == 0.0f;
        chip(std::to_string((int)std::lround(modelling.graphZoom * 100.0f)) + "%",
             isAsItFits ? atEnd : glm::vec4(Theme::TextLightGray), {{"graphZoom", 1.0}}, "zoomFit", percentWidth);
        chip("+", zoomIn > modelling.graphZoom ? glm::vec4(Theme::TextLightGray) : atEnd, {{"graphZoom", zoomIn}},
             "zoomIn");
        float zoomTop = legendY - legendHeight * 0.5f;
        modelling.graphZoomRect =
            glm::vec4(groupLeft - 6.0f, zoomTop, x + width - 2.0f - (groupLeft - 6.0f), bottom - 2.0f - zoomTop);
    }
    EndSidePanelCard();

    modelling.graphExtras = {{"read", true},
                             {"map", graph["map"]},
                             {"object", modelling.chosenObject},
                             {"columns", columns.size()},
                             {"content", {contentWidth, contentHeight}},
                             {"area", RectJson(x + inset, areaTop, areaWidth, areaHeight)},
                             {"scrolls", isScrolling},
                             {"origin", {originX, originY}},
                             {"placed", placedCount},
                             {"legendRect", RectJson(modelling.graphLegendRect.x, modelling.graphLegendRect.y,
                                                     modelling.graphLegendRect.z, modelling.graphLegendRect.w)},
                             {"zoomRect", RectJson(modelling.graphZoomRect.x, modelling.graphZoomRect.y,
                                                   modelling.graphZoomRect.z, modelling.graphZoomRect.w)},
                             {"grid", graphGrid},
                             {"boxWidth", boxes.empty() ? 0.0f : boxes.front().width},
                             {"held", modelling.graphHeldBox},
                             {"selected", selectedNow},
                             {"band", isBandShown ? RectJson(bandRect.x, bandRect.y, bandRect.z, bandRect.w)
                                                  : nlohmann::json()},
                             {"boxDragged", modelling.isGraphBoxDragged},
                             {"moves", modelling.graphMoves.size()},
                             {"chips", chips},
                             {"legend", legend}};

    // Presses: a chip, a box, and the map outside the boxes.
    CommandRegistry* commands = Contexts::Get<CommandRegistry>();
    auto isStepBox = [&boxes](const std::string& id)
    {
        for (const GraphBox& box : boxes)
        {
            if (box.id == id && box.isStep)
            {
                return true;
            }
        }
        return false;
    };
    if (!droppedPlaces.empty())
    {
        // The chosen let go after a drag: each stands where it was taken.
        commands->Execute("move_graph_node", {{"places", droppedPlaces}, {"objects", isObjects}},
                          "drag");
    }
    else if (!droppedBox.empty())
    {
        // A box let go after a drag: its node stands there, and the let go
        // is no click on it.
        commands->Execute("move_graph_node",
                          {{"graphNode", droppedBox},
                           {"at", {droppedAt.x, droppedAt.y}},
                           {"objects", isObjects}},
                          "drag");
    }
    else if (isTidyPressed)
    {
        commands->Execute("move_graph_node", {{"auto", true}, {"objects", isObjects}}, "click");
    }
    else if (!pressed.empty())
    {
        commands->Execute("show_modelling_panel", pressedArgs, "click");
    }
    else if (isBandLetGo)
    {
        // The rectangle let go: what it touched is the chosen.
        if (bandSelected != modelling.graphSelected)
        {
            commands->Execute("show_modelling_panel", {{"graphSelected", bandSelected}}, "drag");
        }
    }
    else if (!clickedBox.empty() && !isDragLetGo && isShiftDown)
    {
        // A Shift click: the box among the chosen, or no longer.
        std::vector<std::string> chosen;
        for (const std::string& id : modelling.graphSelected)
        {
            if (id != clickedBox)
            {
                chosen.push_back(id);
            }
        }
        if (chosen.size() == modelling.graphSelected.size())
        {
            chosen.push_back(clickedBox);
        }
        commands->Execute("show_modelling_panel", {{"graphSelected", chosen}}, "click");
    }
    else if (!clickedBox.empty() && !isDragLetGo && isObjects)
    {
        // A box of the objects' map (D45): an object's opens its own map, a
        // set's part is entered from the set's, + New its form.
        if (clickedBox == "new")
        {
            PressModelling({{"kind", modelling.form == ModellingPanel::Form::Object ? "cancel" : "new"}});
        }
        else
        {
            commands->Execute("show_modelling_panel",
                              {{modelling.isPartsShown ? "enter" : "object", clickedBox}}, "click");
        }
    }
    else if (!clickedBox.empty() && !isDragLetGo && isStepBox(clickedBox))
    {
        // A step's box opens the step's own card, Approve and Fix on it, on
        // the step map (D43); its click again shuts it.
        // A set's assemble, pressed twice in a short while, opens the map of
        // its parts.
        bool opensParts = false;
        for (const GraphBox& box : boxes)
        {
            if (box.id == clickedBox && box.opensParts)
            {
                opensParts = true;
            }
        }
        auto now = std::chrono::steady_clock::now();
        bool isSecondPress = opensParts && modelling.lastPressedBox == clickedBox &&
                             now - modelling.lastPressedBoxAt < std::chrono::milliseconds(400);
        modelling.lastPressedBox = opensParts && !isSecondPress ? clickedBox : std::string();
        modelling.lastPressedBoxAt = now;
        if (isSecondPress)
        {
            commands->Execute("show_modelling_panel", {{"parts", true}}, "double click");
        }
        else
        {
            bool isOpen = modelling.isStepCardOpen && modelling.chosenStep == clickedBox;
            commands->Execute("show_modelling_panel", {{"step", isOpen ? "" : clickedBox}}, "click");
        }
    }
    else if (isPointerOverMap && BendGUI::WasLeftMousePressed())
    {
        bool isOnBox = false;
        for (const nlohmann::json& shown : modelling.graphBoxes)
        {
            isOnBox = isOnBox || IsInside(shown["rect"], pointerX, pointerY);
        }
        for (const nlohmann::json& shown : chips)
        {
            isOnBox = isOnBox || IsInside(shown["rect"], pointerX, pointerY);
        }
        if (!isOnBox && isPointerOverArea)
        {
            // A press on the map outside its boxes begins the rectangle
            // that chooses; never dragged, it is a click that chooses none.
            modelling.isGraphBandDrawn = true;
            modelling.isGraphBandWide = false;
            modelling.isGraphBandAdding = isShiftDown;
            modelling.graphBandBase = isShiftDown ? modelling.graphSelected : std::vector<std::string>();
            modelling.graphBandFrom = pointerNow;
            modelling.graphBandFromOnMap = (pointerNow - modelling.graphOrigin) / std::max(modelling.graphScale, 0.01f);
        }
    }
}

nlohmann::json EditorUIProjectScene::ModellingGraphState() const
{
    // What the map showed last frame, so it is checked without a picture: each
    // box with its ports and where they stand, each wire, and the texts cut
    // and the boxes overlapping (both 0 when it reads whole).
    auto rect = [](const glm::vec4& value) { return nlohmann::json::array({value.x, value.y, value.z, value.w}); };
    nlohmann::json state = modelling.graphExtras;
    state["parts"] = modelling.isPartsShown;
    state["rect"] = rect(modelling.graphRect);
    state["boxes"] = modelling.graphBoxes;
    state["wires"] = modelling.graphWires;
    state["scale"] = modelling.graphScale;
    state["scroll"] = modelling.graphScroll;
    // The zoom over the size that fits, how far the boxes are moved across
    // and down from standing in the map's middle, the point of them at the
    // map's middle (0 to 1 while it is one of theirs), and whether a drag
    // holds them.
    state["zoom"] = modelling.graphZoom;
    state["zoomRange"] = {ModellingPanel::GraphZoomLeast, ModellingPanel::GraphZoomMost};
    state["pan"] = {modelling.graphPan, modelling.graphScroll};
    if (modelling.graphContent.x > 0.0f && modelling.graphContent.y > 0.0f)
    {
        glm::vec2 middle(modelling.graphArea.x + modelling.graphArea.z * 0.5f,
                         modelling.graphArea.y + modelling.graphArea.w * 0.5f);
        glm::vec2 at = (middle - modelling.graphOrigin) / modelling.graphContent;
        state["at"] = {at.x, at.y};
    }
    state["dragged"] = modelling.isGraphDragged;
    state["shortened"] = modelling.graphShortened;
    state["overlaps"] = modelling.graphOverlaps;
    return state;
}
