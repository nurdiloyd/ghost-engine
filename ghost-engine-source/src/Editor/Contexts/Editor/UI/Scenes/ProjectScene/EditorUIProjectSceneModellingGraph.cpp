// THE BUILD'S GRAPH (combined-modelling.md G3, D15): an object built by a
// recipe has its build as a graph of typed nodes, written in recipe.json and
// only shown here, read only. Everything drawn is `pipeline.py recipe <object>
// --json`'s answer, read on a thread (UpdateModellingReadings): a box for each
// of the recipe's own nodes with its type, its state as the pipeline tells it,
// its inputs on its left and its outputs on its right; a wire for each `in`,
// coloured by the kind it carries and dashed into a setting; a group folded
// into one box that opens into its inner nodes. The boxes stand by the wires:
// each to the right of what it reads, a column a depth, the nodes a column
// reads from as late as they can be, the columns ordered to cross few wires.
// A node's card beside its box says what is set and wired, its note, what its
// last run told and its log. A node that makes something to look at shows it
// in its box, under its name: a mesh's picture as the session rendered it, an
// image itself, small (the answer's "picture"). Nothing here writes the recipe
// or runs a node: every press is show_modelling_panel's (graph, graphCard,
// group). The map is zoomed by the wheel, about the pointer, and by the
// heading's - and + (graphZoom), and moved by a drag begun outside the boxes
// (graphAt); the size that fits is where it starts (G5). A box dragged puts
// its node where it is let go (move_graph_node), kept beside the recipe in
// recipe-map.json and told back with the graph; the heading's "tidy" gives
// every node back to the layout (G6).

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

    // A value as the card says it: a number short, a list by its items.
    std::string ValueText(const nlohmann::json& value)
    {
        if (value.is_string())
        {
            return value.get<std::string>();
        }
        if (value.is_number_float())
        {
            char written[32];
            std::snprintf(written, sizeof(written), "%g", value.get<double>());
            return written;
        }
        if (value.is_array())
        {
            std::string joined;
            for (const nlohmann::json& item : value)
            {
                joined += (joined.empty() ? "" : ", ") + ValueText(item);
            }
            return "[" + joined + "]";
        }
        if (value.is_object())
        {
            std::string joined;
            for (auto entry = value.begin(); entry != value.end(); ++entry)
            {
                joined += (joined.empty() ? "" : ", ") + entry.key() + " " + ValueText(entry.value());
            }
            return "{" + joined + "}";
        }
        return value.dump();
    }

    // What flows along a wire, told apart (the plan's "Kinds"): the meshes and
    // solids, a picture, values, a place; a single value dimmer.
    bool IsWireKind(const std::string& kind)
    {
        return kind == "mesh" || kind == "solid" || kind == "image" || kind == "values" || kind == "place";
    }

    glm::vec4 KindColor(const std::string& kind)
    {
        if (kind == "mesh")
        {
            return Theme::AxisZ;
        }
        if (kind == "solid")
        {
            return Theme::AxisX;
        }
        if (kind == "image")
        {
            return Theme::CameraOutline;
        }
        if (kind == "values")
        {
            return Theme::AxisY;
        }
        if (kind == "place")
        {
            return Theme::GizmoHeld;
        }
        return Theme::TextGray;
    }

    // A node's state as the pipeline words it, in the steps' colours: made
    // and as it was made green, made from what has changed amber, a file not
    // there or a refusal red, never run or waiting grey.
    glm::vec4 StateColor(const std::string& state)
    {
        // A node's states, and the breakdown step's words (D41).
        if (state == "fresh" || state == "kept" || state == "set" || state == "passed" || state == "passed elsewhere")
        {
            return Theme::StatusConnected;
        }
        if (state == "stale" || state == "waits for you")
        {
            return Theme::StatusWaiting;
        }
        if (state == "missing" || state == "refused" || state == "failed" || state == "to mend")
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
        if (state == "set")
        {
            // A place written in the recipe: nothing made, nothing to go stale.
            BendGUI::DrawPanel(x, y, size, size, glm::vec4(0.0f), size * 0.5f, 1.5f, color);
            return;
        }
        if (state == "new" || state == "waits" || state == "pending" || state == "next, to make")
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

    // A box: one of the recipe's own nodes (a group folded), or a node inside
    // a group that is open.
    struct GraphBox
    {
        std::string id;
        std::string type;
        std::string kind;
        std::string group;
        std::string state;
        std::string why;
        // A set's part (combined-modelling.md D38): the object it is, the
        // step it is at, each of its steps' conditions as its row of dots,
        // whether its build is a recipe of its own, which its box then
        // opens into, and whether it is open now.
        bool isPart = false;
        std::string partObject;
        std::string partNext;
        std::vector<std::string> dots;
        bool canOpen = false;
        bool isOpenPart = false;
        // The build step's box on the step map (D43), when its build is a
        // recipe: its graph chip opens that graph.
        bool hasGraphChip = false;
        // A box of the objects' map (D45): an object, + New or Assets, the
        // name it shows when it is not its id, its state as the map says it
        // (waiting, working, failed, placed, next) and its word.
        bool isObject = false;
        std::string label;
        std::string objectState;
        std::string objectWord;
        float dotsHeight = 0.0f;
        // The object's breakdown STEP, the first box of the build's inside
        // (combined-modelling.md D41): its state is the step's condition,
        // whether the object waits on it now and whether its file is
        // written, and its click opens the step's own card.
        bool isStep = false;
        bool isTurn = false;
        bool isMade = false;
        // A node of an open part's own recipe: the part's node it is inside,
        // whose map it stands in, and where it stands on that map.
        std::string canvas;
        glm::vec2 ownAt = glm::vec2(0.0f);
        std::vector<GraphPort> inputs;
        std::vector<GraphPort> outputs;
        bool isModel = false;
        bool isRefused = false;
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
        std::string key;
        bool isSetting = false;
    };

    // The ports a node's box draws, from its row of the answer: its inputs in
    // the order its type declares them, those a wire carries (a mesh, a
    // solid, a picture, values, a place) always and a setting only when it is
    // wired; then its outputs.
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

    // The name a box shows: a node's id, and for a node of an open part's
    // own recipe its id there, the part's ground saying whose it is.
    std::string BoxLabel(const GraphBox& box)
    {
        if (!box.label.empty())
        {
            return box.label;
        }
        return box.canvas.empty() ? box.id : box.id.substr(box.canvas.size() + 1);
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
        return box.isRefused ? std::string("refused") : box.state;
    }

    // The second line of a box: its type, a group's how many inside, and its
    // state's word.
    std::string BoxSubtitle(const GraphBox& box, size_t insideCount)
    {
        if (box.isObject)
        {
            // An object's kind and its word, as the objects' map said them.
            return box.objectWord.empty() ? box.type : box.type + "  -  " + box.objectWord;
        }
        std::string type = box.type;
        if (box.kind == "group")
        {
            type += ", a group of " + std::to_string(insideCount);
        }
        if (box.isPart)
        {
            // Where the part's own work stands: the step it is at.
            type += box.partNext.empty() ? std::string(", through") : ", at " + box.partNext;
        }
        return type + "  -  " + BoxWord(box);
    }

    // The box's sizes at a scale: as wide as its words need, never cut.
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

    void MeasureBox(GraphBox& box, size_t insideCount, const GraphMeasure& measure)
    {
        float scale = measure.scale;
        float padding = measure.padding;
        box.rowHeight = std::round(15.0f * scale);
        box.headerHeight = std::round(padding + 16.0f * scale + 14.0f * scale + 4.0f * scale);
        float title = 12.0f * scale + BendGUI::GetTextWidth(BoxLabel(box), measure.labelScale);
        if (box.isModel)
        {
            title += 6.0f * scale + ChipWidth("model", measure.smallScale, 4.0f * scale);
        }
        if (box.kind == "group" || box.canOpen)
        {
            title += 6.0f * scale + ChipWidth(box.isOpenPart ? "shut" : "open", measure.smallScale, 5.0f * scale);
        }
        if (box.isPart)
        {
            title += 6.0f * scale + ChipWidth("enter", measure.smallScale, 5.0f * scale);
        }
        if (box.hasGraphChip)
        {
            title += 6.0f * scale + ChipWidth("graph", measure.smallScale, 5.0f * scale);
        }
        float subtitle = BendGUI::GetTextWidth(BoxSubtitle(box, insideCount), measure.smallScale);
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
        float ports = widestIn + widestOut + 16.0f * scale;
        box.dotsHeight = box.dots.empty() ? 0.0f : std::round(DotsRow * scale);
        box.headerHeight += box.dotsHeight;
        float dotsWidth = (float)box.dots.size() * DotStep * scale;
        box.titleHeight = box.headerHeight;
        box.pictureSide = box.picturePath.empty() ? 0.0f : std::round(PictureSide * scale);
        if (box.pictureSide > 0.0f)
        {
            box.headerHeight += box.pictureSide + std::round(5.0f * scale);
        }
        box.width = std::ceil(padding * 2.0f + std::max({title, subtitle, ports, box.pictureSide, dotsWidth}));
        size_t rows = std::max(box.inputs.size(), box.outputs.size());
        box.height = std::round(box.headerHeight + box.rowHeight * (float)rows + padding);
        if (measure.grid > 0.0f)
        {
            // As tall as the grid's cells that hold it (G12), reckoned at the
            // boxes' own size, so it is the same number of cells at every
            // scale: what is over is left under its ports.
            float ownHeight = 7.0f + 16.0f + 14.0f + 4.0f + (box.dots.empty() ? 0.0f : DotsRow) +
                              (box.picturePath.empty() ? 0.0f : PictureSide + 5.0f) + 15.0f * (float)rows + 7.0f;
            box.cellsHigh = (int)std::ceil(ownHeight / measure.grid);
            box.height = std::round((float)box.cellsHigh * measure.grid * scale);
        }
    }
}

bool EditorUIProjectScene::ModellingObjectHasRecipe() const
{
    if (!modelling.hasDetail || TextAt(modelling.detail, "name") != modelling.chosenObject)
    {
        return false;
    }
    return modelling.detail.contains("recipe") && modelling.detail["recipe"].is_string() &&
           !modelling.detail["recipe"].get<std::string>().empty();
}

nlohmann::json EditorUIProjectScene::ModellingStepsGraph() const
{
    // The step map told as the build's graph is (combined-modelling.md D43):
    // each step a node of type step, the ports and wires the pipeline tells
    // (steps_graph: what a step makes, and what it reads that another step
    // makes), its condition, turn and picture as the detail reads them. The
    // breakdown is no box: the build says its state while it waits, fails or
    // is stale, and its card holds it (D41).
    const nlohmann::json& detail = modelling.detail;
    nlohmann::json told = {{"object", modelling.chosenObject},
                           {"recipe", "steps"},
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
        std::string type = "step";
        if (id == "build" && stepOf.count("breakdown") > 0)
        {
            const nlohmann::json& breakdown = *stepOf["breakdown"];
            std::string held = TextAt(breakdown, "condition");
            bool isHeldShown = held != "passed" && held != "absent" &&
                               (next == "breakdown" || held == "failed" || held == "stale" || held == "rejected");
            if (isHeldShown)
            {
                condition = held;
                why = TextAt(breakdown, "why");
                isTurn = next == "breakdown";
                isMade = breakdown.value("made", false);
                type = "step, its breakdown";
            }
        }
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
                               {"type", type},
                               {"runs", "step"},
                               {"of", "step"},
                               {"condition", condition},
                               {"condition_why", why},
                               {"step", {{"name", id}, {"turn", isTurn}, {"made", isMade}}},
                               {"inputs", inputs},
                               {"outputs", outputs},
                               {"ports", {{"in", inOrder}, {"out", outOrder}}},
                               {"in", in},
                               {"plain", nlohmann::json::array()},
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
    // The Modelling node's map of its objects told as the build's graph is
    // (combined-modelling.md D45): an object a box, a set's parts folded into
    // it, its model drawn (its look until it has one), its steps as dots and
    // its word; + New, where an object is begun; and Assets, where a placed
    // model goes, each object's model wired into it, dashed while it is
    // still under way and goes there only on the user's word.
    nlohmann::json told = {{"object", ""},
                           {"recipe", "objects"},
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
    size_t placedCount = 0;
    for (const nlohmann::json& object : objects)
    {
        std::string parent = TextAt(object, "parent");
        if (!parent.empty() && names.count(parent) > 0)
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
        bool isPlaced = state == "placed";
        placedCount += isPlaced ? 1 : 0;
        nlohmann::json steps = nlohmann::json::array();
        if (object.contains("steps") && object["steps"].is_array())
        {
            for (const nlohmann::json& step : object["steps"])
            {
                steps.push_back(TextAt(step, "condition"));
            }
        }
        std::string title = TextAt(object, "title");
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
                                 {"runs", "object"},
                                 {"condition", state},
                                 {"object", said},
                                 {"outputs", {{"model", "mesh"}}},
                                 {"ports", {{"in", nlohmann::json::array()}, {"out", {"model"}}}},
                                 {"in", nlohmann::json::object()},
                                 {"plain", nlohmann::json::array()},
                                 {"at", placeOf(name)}});
        // Only a placed model is wired into the assets (D48): one under way
        // is not theirs yet.
        if (isPlaced)
        {
            told["wires"].push_back({{"from", name},
                                     {"output", "model"},
                                     {"port", "model"},
                                     {"to", "assets"},
                                     {"input", "placed"}});
        }
    }
    told["nodes"].push_back({{"id", "new"},
                             {"type", "a brief first"},
                             {"runs", "object"},
                             {"object", {{"label", "+ New object"}}},
                             {"ports", {{"in", nlohmann::json::array()}, {"out", nlohmann::json::array()}}},
                             {"in", nlohmann::json::object()},
                             {"plain", nlohmann::json::array()},
                             {"at", placeOf("new")}});
    // Assets: one input, the placed models (D48).
    nlohmann::json assetsIn = nlohmann::json::object();
    nlohmann::json assetsOrder = {"placed"};
    if (placedCount > 0)
    {
        assetsIn["placed"] = "models";
    }
    told["nodes"].push_back(
        {{"id", "assets"},
         {"type", "the project's assets"},
         {"runs", "object"},
         {"object",
          {{"label", "Assets"},
           {"state", placedCount > 0 ? "placed" : ""},
           {"word", std::to_string(placedCount) + (placedCount == 1 ? " model placed" : " models placed")}}},
         {"inputs", {{"placed", "mesh"}}},
         {"ports", {{"in", assetsOrder}, {"out", nlohmann::json::array()}}},
         {"in", assetsIn},
         {"plain", nlohmann::json::array()},
         {"at", placeOf("assets")}});
    return told;
}

void EditorUIProjectScene::DrawModellingGraph(float x, float width, float top, float bottom, bool isSteps,
                                              bool isObjects)
{
    // The objects' map and an object's step map stand on the project map's
    // ground, with no card, under the bar too (D46, D47, D52, D53); the
    // recipe's graph keeps its card.
    const bool isOnGround = isObjects || isSteps;
    // The map's cell: a map on the ground has its dots' (D48, D53).
    const float graphGrid = isOnGround ? ModellingPanel::ObjectsGrid : ModellingPanel::GraphGrid;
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

    if (isOnGround)
    {
        // The objects' map and the step map stand on the project map's
        // ground (D46, D53): no card, the viewport's colour edge to edge
        // from the window's top, under the bar too, on every frame, the
        // ones before the map is read included (D56).
        BendGUI::DrawPanel(x, 0.0f, width, top + height, Theme::SceneBackground);
        BendGUI::BeginRoundedClip(x, top, width, height, 0.0f);
        sidePanelCards.push_back({x, top, width, height});
    }
    else
    {
        BeginSidePanelCard(x, top, width, height);
    }
    modelling.graphRect = glm::vec4(x, top, width, height);

    const nlohmann::json told = isSteps     ? ModellingStepsGraph()
                                : isObjects ? ModellingObjectsGraph()
                                            : nlohmann::json();
    const nlohmann::json& graph = isSteps || isObjects ? told : modelling.graph;
    bool isRead = isObjects ? modelling.hasList
                  : isSteps ? modelling.hasDetail && TextAt(modelling.detail, "name") == modelling.chosenObject &&
                                  modelling.detail.contains("steps_graph")
                            : modelling.hasGraph && TextAt(graph, "object") == modelling.chosenObject;
    bool hasRecipe = isRead && graph.contains("recipe") && graph["recipe"].is_string();
    if (!isRead || !hasRecipe)
    {
        if (isOnGround)
        {
            // Its dots up to the window's top while it is read, as after,
            // out of the map's clip, which begins under the bar.
            BendGUI::EndRoundedClip();
            DrawGraphGround(x, 0.0f, width, top + height, 22.0f, glm::vec2(x + 11.0f, top + 22.0f), 0.09f, true, 0.0f);
            BendGUI::BeginRoundedClip(x, top, width, height, 0.0f);
        }
        else
        {
            DrawGraphGround(x, top, width, height, 22.0f, glm::vec2(x + 11.0f, top + 22.0f), 0.09f);
        }
        std::string said = isObjects ? std::string("Reading the objects...")
                                     : "Reading " + modelling.chosenObject + (isSteps ? "'s steps..." : "'s recipe...");
        glm::vec4 color = Theme::TextGray;
        if (isObjects && !modelling.listProblem.empty())
        {
            said = modelling.listProblem;
            color = Theme::StatusDown;
        }
        else if (isSteps && !modelling.detailProblem.empty())
        {
            said = modelling.detailProblem;
            color = Theme::StatusDown;
        }
        else if (!isSteps && !modelling.graphProblem.empty())
        {
            said = modelling.graphProblem;
            color = Theme::StatusDown;
        }
        else if (isRead)
        {
            said = modelling.chosenObject + " has no recipe: its build is " + TextAt(graph, "script") +
                   " alone, and its build step's card is its.";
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
        modelling.graphExtras = {{"read", isRead}, {"recipe", hasRecipe}, {"problem", modelling.graphProblem}};
        return;
    }

    // THE BOXES. The recipe's own nodes, a group open by its inner ones.
    const nlohmann::json nodes = graph.value("nodes", nlohmann::json::array());
    auto isOpenGroup = [this](const nlohmann::json& node)
    {
        return TextAt(node, "runs") == "group" &&
               std::find(modelling.openGroups.begin(), modelling.openGroups.end(), TextAt(node, "id")) !=
                   modelling.openGroups.end();
    };
    auto isOpen = [this](const std::string& id)
    {
        return std::find(modelling.openGroups.begin(), modelling.openGroups.end(), id) != modelling.openGroups.end();
    };
    // An open part whose own recipe the reading does not hold yet: read
    // again at once, asking for it, once for each reading.
    bool isInsideMissing = false;
    std::vector<std::string> openParts;
    std::vector<GraphBox> boxes;
    const std::string pictureRoot =
        modelling.detail.contains("where") ? TextAt(modelling.detail["where"], "root") : std::string();
    std::map<std::string, int> boxOf;
    std::map<std::string, std::string> topOf;
    std::map<std::string, const nlohmann::json*> rowOf;
    std::map<std::string, size_t> insideCount;
    for (const nlohmann::json& node : nodes)
    {
        std::string id = TextAt(node, "id");
        rowOf[id] = &node;
        const nlohmann::json plains = node.value("plain", nlohmann::json::array());
        insideCount[id] = plains.size();
        for (const nlohmann::json& plain : plains)
        {
            topOf[TextAt(plain, "id")] = id;
        }
        if (isOpenGroup(node))
        {
            for (const nlohmann::json& plain : plains)
            {
                GraphBox box;
                box.id = TextAt(plain, "id");
                box.type = TextAt(plain, "type");
                box.kind = "inner";
                box.group = id;
                box.state = TextAt(plain, "condition");
                box.why = TextAt(plain, "condition_why");
                std::vector<std::string> wired;
                for (const nlohmann::json& wire : plain.value("in", nlohmann::json::array()))
                {
                    wired.push_back(TextAt(wire, "input"));
                }
                PortsOf(plain, wired, box);
                PictureOf(plain, pictureRoot, box);
                PlaceOf(plain, graphGrid, box);
                boxOf[box.id] = (int)boxes.size();
                boxes.push_back(box);
            }
            continue;
        }
        GraphBox box;
        box.id = id;
        box.type = TextAt(node, "type");
        box.kind = TextAt(node, "runs") == "group" ? "group" : "node";
        box.group = box.kind == "group" ? id : "";
        box.state = TextAt(node, "condition");
        box.why = TextAt(node, "condition_why");
        if (node.contains("step") && node["step"].is_object())
        {
            box.isStep = true;
            box.hasGraphChip = isSteps && id == "build" && ModellingObjectHasRecipe();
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
        if (node.contains("part") && node["part"].is_object())
        {
            // A SET'S PART (D38): its steps as dots, its look until its
            // model is drawn, and, open, the nodes of its own recipe before
            // it, each on the part's own map.
            const nlohmann::json& part = node["part"];
            box.isPart = true;
            box.partObject = TextAt(part, "object");
            box.partNext = TextAt(part, "next");
            if (part.contains("steps") && part["steps"].is_array())
            {
                for (const nlohmann::json& step : part["steps"])
                {
                    box.dots.push_back(TextAt(step, "condition"));
                }
            }
            box.canOpen = part.contains("recipe") && part["recipe"].is_string();
            box.isOpenPart = box.canOpen && isOpen(id);
            if (box.picturePath.empty() && part.contains("look") && part["look"].is_object() && !pictureRoot.empty())
            {
                box.picturePath = pictureRoot + "/" + TextAt(part["look"], "path");
                box.pictureVersion = part["look"].contains("version") ? part["look"]["version"].dump() : "0";
                box.pictureOf = "image";
            }
            bool isInsideRead = part.contains("graph") && part["graph"].is_object() &&
                                part["graph"].contains("nodes") && part["graph"]["nodes"].is_array();
            if (box.isOpenPart && !isInsideRead)
            {
                isInsideMissing = true;
            }
            if (box.isOpenPart && isInsideRead)
            {
                for (const nlohmann::json& inner : part["graph"]["nodes"])
                {
                    GraphBox innerBox;
                    innerBox.id = id + "/" + TextAt(inner, "id");
                    innerBox.type = TextAt(inner, "type");
                    innerBox.kind = "inner";
                    innerBox.group = id;
                    innerBox.canvas = id;
                    innerBox.state = TextAt(inner, "condition");
                    innerBox.why = TextAt(inner, "condition_why");
                    std::vector<std::string> innerWired;
                    if (inner.contains("in") && inner["in"].is_object())
                    {
                        for (auto entry = inner["in"].begin(); entry != inner["in"].end(); ++entry)
                        {
                            innerWired.push_back(entry.key());
                        }
                    }
                    PortsOf(inner, innerWired, innerBox);
                    PictureOf(inner, pictureRoot, innerBox);
                    PlaceOf(inner, graphGrid, innerBox);
                    boxOf[innerBox.id] = (int)boxes.size();
                    boxes.push_back(innerBox);
                }
                // What its own recipe builds comes into the part's box.
                GraphPort built;
                built.name = "model";
                built.kind = "mesh";
                box.inputs.insert(box.inputs.begin(), built);
                openParts.push_back(id);
            }
        }
        boxOf[id] = (int)boxes.size();
        boxes.push_back(box);
    }
    if (isInsideMissing && modelling.graphInsideAsked != modelling.graphVersion)
    {
        modelling.graphInsideAsked = modelling.graphVersion;
        modelling.graphStarted = std::chrono::steady_clock::time_point();
    }
    // A part shut lets go of where its nodes stood.
    for (auto kept = modelling.graphInnerOffsets.begin(); kept != modelling.graphInnerOffsets.end();)
    {
        if (std::find(openParts.begin(), openParts.end(), kept->first) == openParts.end())
        {
            kept = modelling.graphInnerOffsets.erase(kept);
            continue;
        }
        ++kept;
    }

    // THE WIRES: the recipe's own between boxes of its own nodes, and the
    // plain ones into an open group's nodes; a wire out of an open group
    // leaves the inner node its output is, one out of a shut group's inner
    // node leaves the group's output it is.
    std::vector<GraphWire> wires;
    auto exposedAs = [&](const std::string& group, const std::string& plainNode, const std::string& output)
    {
        const nlohmann::json* row = rowOf.count(group) > 0 ? rowOf[group] : nullptr;
        if (row == nullptr)
        {
            return std::string();
        }
        const nlohmann::json exposes = row->value("exposes", nlohmann::json::object());
        for (auto entry = exposes.begin(); entry != exposes.end(); ++entry)
        {
            if (TextAt(entry.value(), "node") == plainNode && TextAt(entry.value(), "output") == output)
            {
                return entry.key();
            }
        }
        return std::string();
    };
    auto finishWire = [&](GraphWire wire, bool isAcross = false)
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
                wire.isSetting = !IsWireKind(port.kind);
            }
        }
        // A wire from an open part's own nodes into its box is no part of
        // either one's columns.
        if (!isAcross && std::find(to.readsFrom.begin(), to.readsFrom.end(), wire.fromBox) == to.readsFrom.end())
        {
            to.readsFrom.push_back(wire.fromBox);
            from.readBy.push_back(wire.toBox);
        }
        wires.push_back(wire);
    };
    auto keyText = [](const nlohmann::json& wire)
    {
        std::string key;
        for (const nlohmann::json& part : wire.value("key", nlohmann::json::array()))
        {
            key += (key.empty() ? "" : ".") + (part.is_string() ? part.get<std::string>() : part.dump());
        }
        return key;
    };
    for (const nlohmann::json& written : graph.value("wires", nlohmann::json::array()))
    {
        std::string to = TextAt(written, "to");
        std::string from = TextAt(written, "from");
        if (rowOf.count(to) == 0 || rowOf.count(from) == 0 || isOpenGroup(*rowOf[to]))
        {
            continue;
        }
        GraphWire wire;
        wire.toBox = boxOf[to];
        wire.input = TextAt(written, "input");
        wire.key = keyText(written);
        std::string port = TextAt(written, "port");
        if (port.empty())
        {
            port = TextAt(written, "output");
        }
        if (isOpenGroup(*rowOf[from]))
        {
            const nlohmann::json exposed =
                rowOf[from]->value("exposes", nlohmann::json::object()).value(port, nlohmann::json::object());
            std::string inner = TextAt(exposed, "node");
            wire.fromBox = boxOf.count(inner) > 0 ? boxOf[inner] : -1;
            wire.output = TextAt(exposed, "output");
        }
        else
        {
            wire.fromBox = boxOf[from];
            wire.output = port;
        }
        finishWire(wire);
    }
    for (const nlohmann::json& written : graph.value("plain_wires", nlohmann::json::array()))
    {
        std::string to = TextAt(written, "to");
        std::string from = TextAt(written, "from");
        if (topOf.count(to) == 0 || topOf.count(from) == 0 || !isOpenGroup(*rowOf[topOf[to]]))
        {
            continue;
        }
        GraphWire wire;
        wire.toBox = boxOf.count(to) > 0 ? boxOf[to] : -1;
        wire.input = TextAt(written, "input");
        wire.key = keyText(written);
        std::string fromTop = topOf[from];
        if (boxOf.count(from) > 0)
        {
            wire.fromBox = boxOf[from];
            wire.output = TextAt(written, "output");
        }
        else
        {
            wire.output = exposedAs(fromTop, from, TextAt(written, "output"));
            wire.fromBox = wire.output.empty() ? -1 : boxOf[fromTop];
        }
        finishWire(wire);
    }

    // An open part's own wires, between the nodes of its recipe, and the one
    // from its model's node into the part's box.
    for (const nlohmann::json& node : nodes)
    {
        std::string id = TextAt(node, "id");
        if (std::find(openParts.begin(), openParts.end(), id) == openParts.end())
        {
            continue;
        }
        const nlohmann::json& inner = node["part"]["graph"];
        if (inner.contains("wires") && inner["wires"].is_array())
        {
            for (const nlohmann::json& written : inner["wires"])
            {
                std::string from = id + "/" + TextAt(written, "from");
                std::string to = id + "/" + TextAt(written, "to");
                if (boxOf.count(from) == 0 || boxOf.count(to) == 0)
                {
                    continue;
                }
                GraphWire wire;
                wire.fromBox = boxOf[from];
                wire.toBox = boxOf[to];
                wire.input = TextAt(written, "input");
                wire.key = keyText(written);
                wire.output = TextAt(written, "port");
                if (wire.output.empty())
                {
                    wire.output = TextAt(written, "output");
                }
                finishWire(wire);
            }
        }
        std::string innerModel = inner.contains("model") ? TextAt(inner["model"], "wire") : std::string();
        size_t dot = innerModel.find('.');
        std::string innerTop = id + "/" + innerModel.substr(0, dot);
        if (innerModel.empty() || boxOf.count(innerTop) == 0)
        {
            continue;
        }
        GraphBox& innerBox = boxes[boxOf[innerTop]];
        innerBox.isModel = true;
        GraphWire wire;
        wire.fromBox = boxOf[innerTop];
        wire.toBox = boxOf[id];
        wire.input = "model";
        if (dot != std::string::npos)
        {
            std::string rest = innerModel.substr(dot + 1);
            wire.output = rest.substr(0, rest.find('.'));
        }
        else if (!innerBox.outputs.empty())
        {
            wire.output = innerBox.outputs.front().name;
        }
        finishWire(wire, true);
    }

    // The model's node, and the node the last session refused at.
    const nlohmann::json model = graph.value("model", nlohmann::json::object());
    std::string modelWire = TextAt(model, "wire");
    std::string modelTop = modelWire.substr(0, modelWire.find('.'));
    std::string modelBox = rowOf.count(modelTop) > 0 && isOpenGroup(*rowOf[modelTop]) ? TextAt(model, "node") : modelTop;
    if (boxOf.count(modelBox) > 0)
    {
        boxes[boxOf[modelBox]].isModel = true;
    }
    const nlohmann::json refused = graph.value("refused", nlohmann::json());
    std::string refusedBox;
    if (refused.is_object())
    {
        std::string of = TextAt(refused, "of");
        refusedBox = rowOf.count(of) > 0 && isOpenGroup(*rowOf[of]) ? TextAt(refused, "node") : of;
        if (boxOf.count(refusedBox) > 0)
        {
            boxes[boxOf[refusedBox]].isRefused = true;
        }
    }

    // THE COLUMNS. Each box is right of every box it reads (its depth), then
    // moved as far right as what reads it lets it be, so a source stands
    // beside the node that takes it; the boxes are made in an order where
    // each reads only those before it.
    // Each map has its own: the set's own boxes (""), and each open part's
    // nodes among themselves, as that part's own graph lays them.
    auto columnsOf = [&](const std::string& canvas)
    {
        int lastRank = 0;
        for (GraphBox& box : boxes)
        {
            if (box.canvas != canvas)
            {
                continue;
            }
            for (int from : box.readsFrom)
            {
                box.rank = std::max(box.rank, boxes[from].rank + 1);
            }
            lastRank = std::max(lastRank, box.rank);
        }
        for (int index = (int)boxes.size() - 1; index >= 0; --index)
        {
            GraphBox& box = boxes[index];
            if (box.canvas != canvas || box.readBy.empty())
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
        if (isObjects && canvas.empty())
        {
            // Assets stands in a column of its own right of the objects,
            // whether a placed model is wired into it or none is (D48).
            for (GraphBox& box : boxes)
            {
                if (box.id == "assets")
                {
                    box.rank = std::max(box.rank, 1);
                    lastRank = std::max(lastRank, box.rank);
                }
            }
        }
        std::vector<std::vector<int>> columns((size_t)lastRank + 1);
        for (int index = 0; index < (int)boxes.size(); ++index)
        {
            // The breakdown's box is in no column: it stands over the first
            // (D41), so a map laid by hand keeps its places. On the step map
            // every box is a step's, each in its column (D43).
            if (boxes[index].canvas == canvas && (isSteps || !boxes[index].isStep))
            {
                columns[(size_t)boxes[index].rank].push_back(index);
            }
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
    std::vector<std::vector<int>> columns = columnsOf("");
    std::map<std::string, std::vector<std::vector<int>>> innerColumns;
    for (const std::string& part : openParts)
    {
        innerColumns[part] = columnsOf(part);
    }

    // THE HEADING, at the card's top left, only while it has something to
    // hold: each open group's shut, and a refusal. The object's name is the
    // top bar's path's, and the graph has no title of its own (G10).
    float headingRoom = width - inset * 2.0f;
    std::vector<std::string> refusalLines;
    if (refused.is_object())
    {
        refusalLines = BendGUI::WrapText("refused: " + TextAt(refused, "said"), headingRoom, smallScale);
    }
    bool isGroupOpen = false;
    for (const std::string& group : modelling.openGroups)
    {
        isGroupOpen = isGroupOpen || rowOf.count(group) > 0;
    }
    const float headingLine = 18.0f;
    float headingRows = (isGroupOpen ? 1.0f : 0.0f) + (float)refusalLines.size();
    float headingHeight = headingRows > 0.0f ? headingLine * headingRows + 12.0f : 0.0f;
    const float legendHeight = 22.0f;
    float areaTop = top + inset + headingHeight;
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
            // the detail the step map's, the graph the recipe's.
            move->second.isReadAgain = true;
            if (isObjects)
            {
                modelling.listStarted = std::chrono::steady_clock::time_point();
            }
            else if (isSteps)
            {
                modelling.detailStarted = std::chrono::steady_clock::time_point();
            }
            else
            {
                modelling.graphStarted = std::chrono::steady_clock::time_point();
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
    // A node's card, or the breakdown's step card over the graph (D41).
    bool isPointerOverCard = (modelling.graphCardRect.z > 0.0f &&
                              IsInside(RectJson(modelling.graphCardRect.x, modelling.graphCardRect.y,
                                                modelling.graphCardRect.z, modelling.graphCardRect.w),
                                       pointerNow.x, pointerNow.y)) ||
                             (modelling.stepCardRect.z > 0.0f &&
                              IsInside(RectJson(modelling.stepCardRect.x, modelling.stepCardRect.y,
                                                modelling.stepCardRect.z, modelling.stepCardRect.w),
                                       pointerNow.x, pointerNow.y));
    // The map is the whole card (G9), under its heading and its legend: the
    // pointer is the map's wherever neither stands, nor a node's card.
    auto isPointerOn = [&](const glm::vec4& rect)
    {
        return rect.z > 0.0f && IsInside(RectJson(rect.x, rect.y, rect.z, rect.w), pointerNow.x, pointerNow.y);
    };
    bool isPointerOverArea = BendGUI::IsPointerOver(x, top, width, height) && !isPointerOverCard &&
                             !isPointerOn(modelling.graphHeadingRect) && !isPointerOn(modelling.graphLegendRect) &&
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
    // Where an open part's own map's corner stood last frame: a box inside
    // it is put where it stands on that map.
    auto originOf = [this](const GraphBox& box)
    {
        auto found = modelling.graphInnerOrigins.find(box.canvas);
        return box.canvas.empty() || found == modelling.graphInnerOrigins.end() ? glm::vec2(0.0f) : found->second;
    };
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
                        if (!box.canvas.empty() && modelling.graphHeldGroup.count(box.canvas) > 0)
                        {
                            // Its part's box is moved too, and takes its map with it.
                            continue;
                        }
                        glm::vec2 memberAt = member.second + movedBy - originOf(box);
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
                    box.placedAt = standsAt - originOf(box);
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

    // THE LAYOUT (G7), in the map's units: every box as wide as the widest,
    // taken up to the grid, and as tall as the cells that hold it (G12); a
    // column a box's width and three cells on from the one before; down a
    // column each box on the grid's next line that leaves it half a cell
    // under the one above, which is a cell; the columns centred on the
    // tallest, to the grid. THE SCALE: the boxes as large as the map lets
    // all of them stand whole in it, up to a quarter over their own size.
    glm::vec2 layoutLeast(0.0f);
    std::map<std::string, glm::vec2> innerOrigins;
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
        float widest = 0.0f;
        for (GraphBox& box : boxes)
        {
            MeasureBox(box, box.kind == "group" ? insideCount[box.id] : 0, measure);
            widest = std::max(widest, box.width);
        }
        float widthInUnits = std::ceil(widest / scale / grid) * grid;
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
        for (const auto& entry : innerColumns)
        {
            layColumns(entry.second);
        }
        // The breakdown's box over the first column, on the grid, a cell
        // above its first box (D41): where the build begins, nothing else
        // moved by it.
        float firstTop = 0.0f;
        if (!columns.empty() && !columns[0].empty())
        {
            firstTop = boxes[columns[0][0]].at.y;
            for (int index : columns[0])
            {
                firstTop = std::min(firstTop, boxes[index].at.y);
            }
        }
        for (GraphBox& box : boxes)
        {
            if (box.isStep && box.canvas.empty() && !isSteps)
            {
                float above = firstTop - box.height / scale - grid;
                box.at = glm::vec2(0.0f, std::floor(above / grid) * grid);
            }
        }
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
            box.ownAt = box.at;
        }
        // AN OPEN PART'S OWN MAP (D38), in the set's: its nodes as its own
        // graph lays them, the whole of them left of the part's box and
        // level with it when it is opened, under an open part's above it,
        // and kept that far from the box while it is open, so a node moved
        // there moves nothing else and the box takes them with it.
        std::vector<glm::vec4> innerRects;
        for (const std::string& part : openParts)
        {
            const GraphBox& partBox = boxes[boxOf[part]];
            glm::vec2 innerLeast(0.0f);
            glm::vec2 innerMost(0.0f);
            bool isFirstInner = true;
            for (const GraphBox& box : boxes)
            {
                if (box.canvas != part)
                {
                    continue;
                }
                glm::vec2 otherCorner = box.at + glm::vec2(box.width, box.height) / scale;
                innerLeast = isFirstInner ? box.at : glm::min(innerLeast, box.at);
                innerMost = isFirstInner ? otherCorner : glm::max(innerMost, otherCorner);
                isFirstInner = false;
            }
            if (isFirstInner)
            {
                continue;
            }
            auto kept = modelling.graphInnerOffsets.find(part);
            glm::vec2 offset(0.0f);
            if (kept == modelling.graphInnerOffsets.end())
            {
                offset = OnGrid(glm::vec2(-columnGap - innerMost.x,
                                          partBox.height / scale * 0.5f - (innerLeast.y + innerMost.y) * 0.5f),
                                grid);
                for (const glm::vec4& other : innerRects)
                {
                    float innerTop = partBox.at.y + offset.y + innerLeast.y;
                    float innerBottom = partBox.at.y + offset.y + innerMost.y;
                    float innerLeft = partBox.at.x + offset.x + innerLeast.x;
                    float innerRight = partBox.at.x + offset.x + innerMost.x;
                    if (innerLeft < other.x + other.z && other.x < innerRight && innerTop < other.y + other.w + grid &&
                        other.y < innerBottom + grid)
                    {
                        offset.y += std::ceil((other.y + other.w + grid * 2.0f - innerTop) / grid) * grid;
                    }
                }
                modelling.graphInnerOffsets[part] = offset;
            }
            else
            {
                offset = kept->second;
            }
            glm::vec2 origin = partBox.at + offset;
            innerOrigins[part] = origin;
            innerRects.push_back(glm::vec4(origin.x + innerLeast.x, origin.y + innerLeast.y, innerMost.x - innerLeast.x,
                                           innerMost.y - innerLeast.y));
            for (GraphBox& box : boxes)
            {
                if (box.canvas == part)
                {
                    box.at += origin;
                }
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
    modelling.graphInnerOrigins = innerOrigins;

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
        DrawGraphGround(x, top, width, height, spacing, through, ground * fine, isOnGround);
        DrawGraphGround(x, top, width, height, spacing * 2.0f, through, ground * (1.0f - fine), isOnGround);
        if (isOnGround && top > 0.0f)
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
                            !(modelling.graphCardRect.z > 0.0f &&
                              IsInside(RectJson(modelling.graphCardRect.x, modelling.graphCardRect.y,
                                                modelling.graphCardRect.z, modelling.graphCardRect.w),
                                       pointerX, pointerY)) &&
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
        BendGUI::DrawCurve(start, start + glm::vec2(reach, 0.0f), end - glm::vec2(reach, 0.0f), end, 1.5f, color,
                           wire.isSetting ? 4.0f : 0.0f, wire.isSetting ? 4.0f : 0.0f);
        std::string kindName = !wire.isSetting ? wire.kind : "a setting";
        if (std::find(kindsShown.begin(), kindsShown.end(), kindName) == kindsShown.end())
        {
            kindsShown.push_back(kindName);
        }
        modelling.graphWires.push_back({{"from", from.id},
                                        {"output", wire.output},
                                        {"to", to.id},
                                        {"input", wire.input},
                                        {"key", wire.key},
                                        {"kind", wire.kind},
                                        {"setting", wire.isSetting},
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

    // An open part's ground, under the nodes of its own recipe: they are
    // one thing, the part's build, with the part's name at its top left.
    nlohmann::json grounds = nlohmann::json::array();
    for (const std::string& part : openParts)
    {
        const GraphBox& partBox = boxes[boxOf[part]];
        glm::vec2 groundLeast(0.0f);
        glm::vec2 groundMost(0.0f);
        bool isFirstInGround = true;
        for (const GraphBox& box : boxes)
        {
            if (box.canvas != part)
            {
                continue;
            }
            glm::vec2 otherCorner(box.x + box.width, box.y + box.height);
            groundLeast = isFirstInGround ? glm::vec2(box.x, box.y) : glm::min(groundLeast, glm::vec2(box.x, box.y));
            groundMost = isFirstInGround ? otherCorner : glm::max(groundMost, otherCorner);
            isFirstInGround = false;
        }
        if (isFirstInGround)
        {
            continue;
        }
        float around = std::round(graphGrid * scale);
        float nameHeight = std::round(16.0f * scale);
        glm::vec4 ground(groundLeast.x - around, groundLeast.y - around - nameHeight,
                         groundMost.x - groundLeast.x + around * 2.0f,
                         groundMost.y - groundLeast.y + around * 2.0f + nameHeight);
        BendGUI::DrawPanel(ground.x, ground.y, ground.z, ground.w, WithAlphaOf(Theme::AppSign, 0.06f),
                           Theme::RadiusPanel, Theme::StrokeRegular, WithAlphaOf(Theme::AppSign, 0.35f));
        text(partBox.partObject, ground.x + around, ground.y + around * 0.5f + nameHeight * 0.5f, measure.smallScale,
             Theme::TextGray, ground.z - around * 2.0f);
        grounds.push_back({{"part", part}, {"object", partBox.partObject},
                           {"rect", RectJson(ground.x, ground.y, ground.z, ground.w)}});
    }
    // The boxes.
    std::string clickedBox;
    bool isGraphChipPressed = false;
    std::string enteredBox;
    std::string toggledGroup;
    bool isToggledOpen = true;
    for (GraphBox& box : boxes)
    {
        // The breakdown's box is chosen while its step's card is open (D41).
        // On the step map the build's box is chosen with the breakdown's card
        // too, which it holds (D41, D43).
        bool isChosen = box.isStep ? (modelling.chosenStep == box.id ||
                                      (isSteps && box.id == "build" && modelling.chosenStep == "breakdown")) &&
                                         modelling.isStepCardOpen
                        : isObjects ? box.id == "new" && modelling.form == ModellingPanel::Form::Object
                                    : box.id == modelling.graphCard;
        glm::vec4 stroke = Theme::Border;
        float strokeWidth = Theme::StrokeRegular;
        std::string word = BoxWord(box);
        if (word == "stale" || word == "waits for you")
        {
            stroke = Theme::StatusWaiting;
            strokeWidth = 1.5f;
        }
        else if (word == "missing" || word == "refused" || word == "failed" || word == "to mend")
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
        glm::vec4 fill = isChosen || box.kind == "inner" ? Theme::ButtonHover : Theme::Button;
        bool isBoxPressed = BendGUI::DrawButton(box.x, box.y, box.width, box.height, fill, Theme::ButtonHover,
                                                Theme::RadiusButton, strokeWidth, stroke) &&
                            isPointerOverArea && !isBandBusy;
        if (box.kind == "group")
        {
            // A group's box drawn as a stack: one more edge under it.
            BendGUI::DrawPanel(box.x + 3.0f * scale, box.y + box.height, box.width - 6.0f * scale, 2.0f * scale,
                               Theme::BorderLight, Theme::RadiusButtonSmall);
        }
        if (box.kind == "inner")
        {
            // A node of an open group: its group's mark down its left edge.
            BendGUI::DrawPanel(box.x + 1.0f, box.y + 6.0f * scale, 3.0f * scale, box.height - 12.0f * scale,
                               WithAlphaOf(Theme::AppSign, 0.7f), 1.5f * scale);
        }
        float padding = measure.padding;
        float lineOne = box.y + padding + 8.0f * scale;
        float lineTwo = lineOne + 15.0f * scale;
        DrawStateDot(box.x + padding, lineOne - 3.5f * scale, 7.0f * scale, word);
        float idX = box.x + padding + 12.0f * scale;
        float titleRight = box.x + box.width - padding;
        // Its chips at the right of its first line: a part's enter, a
        // group's open, and model.
        nlohmann::json graphChip;
        if (box.hasGraphChip)
        {
            // The build's graph, from its step's box (D43).
            const std::string graphWord = "graph";
            float chipWidth = ChipWidth(graphWord, measure.smallScale, 5.0f * scale);
            float chipHeight = std::round(14.0f * scale);
            float chipX = titleRight - chipWidth;
            float chipY = lineOne - chipHeight * 0.5f;
            if (BendGUI::DrawButton(chipX, chipY, chipWidth, chipHeight, Theme::Background, Theme::ButtonHover,
                                    Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::BorderLight) &&
                isPointerOverArea)
            {
                isGraphChipPressed = true;
            }
            BendGUI::DrawText(graphWord, chipX + 5.0f * scale,
                              BendGUI::GetCenteredTextBaseline(lineOne, measure.smallScale), measure.smallScale,
                              Theme::TextLightGray);
            graphChip = RectJson(chipX, chipY, chipWidth, chipHeight);
            titleRight = chipX - 6.0f * scale;
        }
        nlohmann::json enterChip;
        if (box.isPart)
        {
            // A set's part is entered (D42): the part itself shown, its graph
            // when its build is a recipe, its steps when it is not, as its
            // box's double click does; Escape comes back to this graph.
            const std::string enterWord = "enter";
            float enterWidth = ChipWidth(enterWord, measure.smallScale, 5.0f * scale);
            float enterHeight = std::round(14.0f * scale);
            float enterX = titleRight - enterWidth;
            float enterY = lineOne - enterHeight * 0.5f;
            if (BendGUI::DrawButton(enterX, enterY, enterWidth, enterHeight, Theme::Background, Theme::ButtonHover,
                                    Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::BorderLight) &&
                isPointerOverArea)
            {
                enteredBox = box.id;
            }
            BendGUI::DrawText(enterWord, enterX + 5.0f * scale,
                              BendGUI::GetCenteredTextBaseline(lineOne, measure.smallScale), measure.smallScale,
                              Theme::TextLightGray);
            enterChip = RectJson(enterX, enterY, enterWidth, enterHeight);
            titleRight = enterX - 6.0f * scale;
        }
        nlohmann::json groupChip;
        if (box.kind == "group" || box.canOpen)
        {
            // A group's open, and a part's whose build is a recipe of its
            // own: open, the same chip shuts it.
            const std::string openWord = box.isOpenPart ? "shut" : "open";
            float openWidth = ChipWidth(openWord, measure.smallScale, 5.0f * scale);
            float openHeight = std::round(14.0f * scale);
            float openX = titleRight - openWidth;
            float openY = lineOne - openHeight * 0.5f;
            if (BendGUI::DrawButton(openX, openY, openWidth, openHeight, Theme::Background, Theme::ButtonHover,
                                    Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::BorderLight) &&
                isPointerOverArea)
            {
                toggledGroup = box.id;
                isToggledOpen = !box.isOpenPart;
            }
            BendGUI::DrawText(openWord, openX + 5.0f * scale, BendGUI::GetCenteredTextBaseline(lineOne, measure.smallScale),
                              measure.smallScale, Theme::TextLightGray);
            groupChip = RectJson(openX, openY, openWidth, openHeight);
            titleRight = openX - 6.0f * scale;
        }
        if (box.isModel)
        {
            float modelWidth = ChipWidth("model", measure.smallScale, 4.0f * scale);
            float modelHeight = std::round(14.0f * scale);
            float modelX = titleRight - modelWidth;
            BendGUI::DrawPanel(modelX, lineOne - modelHeight * 0.5f, modelWidth, modelHeight,
                               WithAlphaOf(Theme::AppSign, 0.25f), Theme::RadiusButtonSmall, Theme::StrokeRegular,
                               Theme::AppSign);
            BendGUI::DrawText("model", modelX + 4.0f * scale, BendGUI::GetCenteredTextBaseline(lineOne, measure.smallScale),
                              measure.smallScale, Theme::TextLightGray);
            titleRight = modelX - 6.0f * scale;
        }
        text(BoxLabel(box), idX, lineOne, measure.labelScale, Theme::TextLightGray, titleRight - idX);
        text(BoxSubtitle(box, box.kind == "group" ? insideCount[box.id] : 0), box.x + padding, lineTwo,
             measure.smallScale, StateColor(word) * glm::vec4(1.0f, 1.0f, 1.0f, word == "new" ? 0.8f : 1.0f),
             box.width - padding * 2.0f);
        // A part's steps, a dot each in the step's colour, under its two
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
                                {"kind", box.kind},
                                {"group", box.group},
                                {"condition", box.state},
                                {"why", box.why},
                                {"word", word},
                                {"rank", box.rank},
                                {"rect", RectJson(box.x, box.y, box.width, box.height)},
                                {"model", box.isModel},
                                {"refused", box.isRefused},
                                {"step", box.isStep},
                                {"chosen", isChosen},
                                {"selected", isBoxSelected},
                                {"cells", {box.cellsWide, box.cellsHigh}},
                                {"inputs", inputs},
                                {"outputs", outputs}};
        if (box.kind == "group")
        {
            shown["inside"] = insideCount[box.id];
            shown["open"] = groupChip;
        }
        if (box.hasGraphChip)
        {
            shown["graph"] = graphChip;
        }
        if (box.isObject)
        {
            // A box of the objects' map (D45): the name it shows, its state
            // and word as the map says them, and its steps' dots.
            shown["object"] = {{"label", BoxLabel(box)},
                               {"state", box.objectState},
                               {"word", box.objectWord},
                               {"subtitle", BoxSubtitle(box, 0)},
                               {"steps", box.dots},
                               {"dots", dotsShown}};
        }
        if (box.isPart)
        {
            // A set's part: the object, the step it is at, its steps'
            // conditions and where their dots are, whether its build is a
            // recipe its box opens into (open: the chip), and whether it is
            // open.
            shown["part"] = {{"object", box.partObject}, {"next", box.partNext},   {"steps", box.dots},
                             {"dots", dotsShown},        {"recipe", box.canOpen},  {"isOpen", box.isOpenPart}};
            shown["enter"] = enterChip;
            if (box.canOpen)
            {
                shown["open"] = groupChip;
            }
        }
        if (!box.canvas.empty())
        {
            // A node of an open part's own recipe: the part's node, and
            // where it stands on the part's own map, which a move of it is
            // written to.
            shown["of"] = box.canvas;
            shown["own"] = {box.ownAt.x, box.ownAt.y};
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
    // The heading, drawn over the map: the card's colour behind its words,
    // where they stood last frame, so a box moved under them is not read
    // through them.
    if (modelling.graphHeadingRect.z > 0.0f)
    {
        BendGUI::DrawPanel(modelling.graphHeadingRect.x, modelling.graphHeadingRect.y, modelling.graphHeadingRect.z,
                           modelling.graphHeadingRect.w, WithAlphaOf(isOnGround ? Theme::SceneBackground : Theme::Background, 0.88f), Theme::RadiusButton);
    }
    float headingY = top + inset;
    float aboutY = headingY + headingLine * 0.5f;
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
    // The way back to the build step is the top bar's path (G10), and the
    // zoom and tidy are at the card's bottom right.
    int placedCount = 0;
    for (const GraphBox& box : boxes)
    {
        placedCount += box.isPlaced ? 1 : 0;
    }
    bool isTidyPressed = false;
    for (const std::string& group : modelling.openGroups)
    {
        if (rowOf.count(group) > 0)
        {
            chip("shut " + group, Theme::TextLightGray, {{"group", group}, {"groupOpen", false}}, "shut");
        }
    }
    float refusalY = aboutY + (isGroupOpen ? headingLine : 0.0f);
    for (const std::string& line : refusalLines)
    {
        text(line, x + inset, refusalY, smallScale, Theme::StatusDown, headingRoom);
        refusalY += headingLine;
    }
    modelling.graphHeadingRect = glm::vec4(0.0f);
    if (headingRows > 0.0f)
    {
        float widest = aboutX - (x + inset);
        for (const std::string& line : refusalLines)
        {
            widest = std::max(widest, std::min(BendGUI::GetTextWidth(line, smallScale), headingRoom));
        }
        const float around = 6.0f;
        float headingTop = top + 2.0f;
        float headingBottom = headingY + headingLine * headingRows + around;
        modelling.graphHeadingRect =
            glm::vec4(x + 2.0f, headingTop, x + inset + widest + around - (x + 2.0f), headingBottom - headingTop);
    }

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
                           WithAlphaOf(isOnGround ? Theme::SceneBackground : Theme::Background, 0.88f), Theme::RadiusButton);
    }
    nlohmann::json legend = nlohmann::json::array();
    for (size_t index = 0; index < legendCount; index++)
    {
        const std::string& kind = kindsShown[index];
        bool isDashed = kind == "a setting";
        glm::vec4 color = KindColor(isDashed ? std::string() : kind);
        float kindWidth = BendGUI::GetTextWidth(kind, smallScale);
        glm::vec2 start(legendX, legendY);
        glm::vec2 end(legendX + legendLine, legendY);
        BendGUI::DrawCurve(start, start, end, end, 1.5f, color, isDashed ? 4.0f : 0.0f, isDashed ? 3.0f : 0.0f);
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
        float headingAboutX = aboutX;
        float headingAboutY = aboutY;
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
        aboutX = headingAboutX;
        aboutY = headingAboutY;
        float zoomTop = legendY - legendHeight * 0.5f;
        modelling.graphZoomRect =
            glm::vec4(groupLeft - 6.0f, zoomTop, x + width - 2.0f - (groupLeft - 6.0f), bottom - 2.0f - zoomTop);
    }
    EndSidePanelCard();

    modelling.graphExtras = {{"read", true},
                             {"recipe", graph["recipe"]},
                             {"object", modelling.chosenObject},
                             {"model", {{"wire", modelWire}, {"box", modelBox}, {"condition", TextAt(model, "condition")}}},
                             {"refused", refused.is_object() ? nlohmann::json({{"said", TextAt(refused, "said")},
                                                                               {"box", refusedBox}})
                                                             : nlohmann::json()},
                             {"columns", columns.size()},
                             {"content", {contentWidth, contentHeight}},
                             {"area", RectJson(x + inset, areaTop, areaWidth, areaHeight)},
                             {"scrolls", isScrolling},
                             {"origin", {originX, originY}},
                             {"placed", placedCount},
                             {"heading", RectJson(modelling.graphHeadingRect.x, modelling.graphHeadingRect.y,
                                                  modelling.graphHeadingRect.z, modelling.graphHeadingRect.w)},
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
                             {"openParts", openParts},
                             {"grounds", grounds},
                             {"legend", legend}};

    // Presses: a group's open, a heading's chip, a box (its card, or shut
    // when it is open), and the map outside the boxes (the card shut).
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
        commands->Execute("move_graph_node", {{"places", droppedPlaces}, {"steps", isSteps}, {"objects", isObjects}},
                          "drag");
    }
    else if (!droppedBox.empty())
    {
        // A box let go after a drag: its node stands there, and the let go
        // is no click on it.
        commands->Execute("move_graph_node",
                          {{"graphNode", droppedBox},
                           {"at", {droppedAt.x, droppedAt.y}},
                           {"steps", isSteps},
                           {"objects", isObjects}},
                          "drag");
    }
    else if (isTidyPressed)
    {
        commands->Execute("move_graph_node", {{"auto", true}, {"steps", isSteps}, {"objects", isObjects}}, "click");
    }
    else if (isGraphChipPressed)
    {
        commands->Execute("show_modelling_panel", {{"graph", true}}, "click");
    }
    else if (!enteredBox.empty())
    {
        commands->Execute("show_modelling_panel", {{"enter", enteredBox}}, "click");
    }
    else if (!toggledGroup.empty())
    {
        commands->Execute("show_modelling_panel", {{"group", toggledGroup}, {"groupOpen", isToggledOpen}}, "click");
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
        // A box of the objects' map (D45): an object's opens its own map,
        // Assets its node's card on the project's map, + New its form.
        if (clickedBox == "assets")
        {
            commands->Execute("open_node", {{"node", "assets"}}, "click");
        }
        else if (clickedBox == "new")
        {
            PressModelling({{"kind", modelling.form == ModellingPanel::Form::Object ? "cancel" : "new"}});
        }
        else
        {
            commands->Execute("show_modelling_panel", {{"object", clickedBox}}, "click");
        }
    }
    else if (!clickedBox.empty() && !isDragLetGo && isStepBox(clickedBox))
    {
        // A step's box opens the step's own card, Approve and Fix on it: the
        // breakdown's in the build's graph (D41), every step's on the step
        // map (D43); its click again shuts it.
        bool isOpen = modelling.isStepCardOpen &&
                      (modelling.chosenStep == clickedBox ||
                       (isSteps && clickedBox == "build" && modelling.chosenStep == "breakdown"));
        commands->Execute("show_modelling_panel", {{"step", isOpen ? "" : clickedBox}}, "click");
    }
    else if (!clickedBox.empty() && !isDragLetGo)
    {
        // A part's box pressed twice in a short while is entered (D42); the
        // first press opened its card, as any box's does.
        bool isPart = false;
        for (const GraphBox& box : boxes)
        {
            if (box.id == clickedBox && box.isPart)
            {
                isPart = true;
            }
        }
        auto now = std::chrono::steady_clock::now();
        bool isSecondPress = isPart && modelling.lastPressedPart == clickedBox &&
                             now - modelling.lastPressedPartAt < std::chrono::milliseconds(400);
        modelling.lastPressedPart = isPart && !isSecondPress ? clickedBox : std::string();
        modelling.lastPressedPartAt = now;
        if (isSecondPress)
        {
            commands->Execute("show_modelling_panel", {{"enter", clickedBox}}, "double click");
        }
        else
        {
            commands->Execute("show_modelling_panel",
                              {{"graphCard", clickedBox == modelling.graphCard ? "" : clickedBox}}, "click");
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
        if (!isOnBox && !modelling.graphCard.empty())
        {
            commands->Execute("show_modelling_panel", {{"graphCard", ""}}, "click");
        }
    }
}

void EditorUIProjectScene::DrawModellingGraphCard(float leftX, float rightX, float top, float bottom)
{
    modelling.graphCardRect = glm::vec4(0.0f);
    if (modelling.graphCard.empty())
    {
        return;
    }
    // The box it is of, as drawn this frame.
    nlohmann::json anchor;
    for (const nlohmann::json& shown : modelling.graphBoxes)
    {
        if (TextAt(shown, "id") == modelling.graphCard)
        {
            anchor = shown;
        }
    }
    if (!anchor.is_object())
    {
        return;
    }
    // What it is of in the reading: a recipe's own node, or a node inside a
    // group, and the row that holds what it last ran. Pointers into the
    // reading itself, never into a copy (value() hands one back), so they
    // hold for the whole of this frame.
    if (!modelling.graph.contains("nodes") || !modelling.graph["nodes"].is_array())
    {
        return;
    }
    const nlohmann::json& readNodes = modelling.graph["nodes"];
    const nlohmann::json* row = nullptr;
    const nlohmann::json* plain = nullptr;
    for (const nlohmann::json& node : readNodes)
    {
        if (TextAt(node, "id") == modelling.graphCard)
        {
            row = &node;
        }
        if (!node.contains("plain"))
        {
            continue;
        }
        for (const nlohmann::json& inner : node["plain"])
        {
            if (TextAt(inner, "id") == modelling.graphCard)
            {
                plain = &inner;
            }
        }
    }
    size_t slash = modelling.graphCard.find('/');
    if (row == nullptr && plain == nullptr && slash != std::string::npos)
    {
        // A node of an open part's own recipe (D38), from the part's graph.
        for (const nlohmann::json& node : readNodes)
        {
            if (TextAt(node, "id") != modelling.graphCard.substr(0, slash) || !node.contains("part") ||
                !node["part"].is_object() || !node["part"].contains("graph") || !node["part"]["graph"].is_object() ||
                !node["part"]["graph"].contains("nodes") || !node["part"]["graph"]["nodes"].is_array())
            {
                continue;
            }
            for (const nlohmann::json& inner : node["part"]["graph"]["nodes"])
            {
                if (TextAt(inner, "id") == modelling.graphCard.substr(slash + 1))
                {
                    row = &inner;
                }
            }
        }
    }
    if (row == nullptr && plain == nullptr)
    {
        return;
    }
    bool isGroup = row != nullptr && TextAt(*row, "runs") == "group";
    // A set's part: its card says where the part's own work stands; its
    // box's enter leads to it (D42).
    const nlohmann::json* partOf =
        row != nullptr && row->contains("part") && (*row)["part"].is_object() ? &(*row)["part"] : nullptr;
    const nlohmann::json& said = row != nullptr ? *row : *plain;

    float cardWidth = modelling.drawnPanelWidth > 0.0f ? modelling.drawnPanelWidth : 380.0f;
    float inset = Theme::CardPadding();
    float labelScale = Theme::LabelScale;
    float smallScale = Theme::LabelScale * 0.85f;
    float textX = inset + Theme::TextInset;
    float textWidth = cardWidth - (inset + Theme::TextInset) * 2.0f;
    const float headHeight = 36.0f;

    // Its lines, laid out again when the node, the reading or the width
    // changes.
    std::string key = modelling.graphCard + "|" + std::to_string(modelling.graphVersion) + "|" +
                      std::to_string((int)std::round(cardWidth));
    if (key != modelling.graphCardKey)
    {
        modelling.graphCardKey = key;
        std::vector<ModellingPanel::GraphCardLine>& lines = modelling.graphCardLines;
        lines.clear();
        float y = 0.0f;
        glm::vec4 dim = Theme::TextGray;
        dim.a *= 0.75f;
        auto add = [&](const std::string& words, float indent, float scale, const glm::vec4& color)
        {
            float lineHeight = std::round(scale / labelScale * 17.0f);
            for (const std::string& line : BendGUI::WrapText(words, textWidth - indent, scale))
            {
                lines.push_back({line, color, scale, textX + indent, y, lineHeight});
                y += lineHeight;
            }
        };
        auto heading = [&](const std::string& words)
        {
            y += 8.0f;
            add(words, 0.0f, labelScale, Theme::TextLightGray);
            y += 2.0f;
        };
        auto pair = [&](const std::string& name, const std::string& value)
        {
            add(name + "   " + value, 8.0f, smallScale, Theme::TextGray);
        };
        std::string condition = TextAt(said, "condition");
        std::string why = TextAt(said, "condition_why");
        add(TextAt(said, "type") + (isGroup ? ", a group" : "") + ": " + TextAt(said, "does"), 0.0f, smallScale, dim);
        y += 4.0f;
        add(condition + (why.empty() ? "" : ": " + why), 0.0f, labelScale, StateColor(condition));
        const nlohmann::json refused = modelling.graph.value("refused", nlohmann::json());
        if (refused.is_object() && (TextAt(refused, "node") == modelling.graphCard || TextAt(refused, "of") == modelling.graphCard))
        {
            add("refused: " + TextAt(refused, "said"), 0.0f, labelScale, Theme::StatusDown);
        }
        if (anchor.value("model", false))
        {
            add("the model: the object's build is this node's output.", 0.0f, smallScale, Theme::TextLightGray);
        }
        if (partOf != nullptr)
        {
            heading("Part");
            pair("object", TextAt(*partOf, "object"));
            pair("title", TextAt(*partOf, "title"));
            std::string next = TextAt(*partOf, "next");
            pair("stands", next.empty() ? std::string("through every step") : "at " + next);
            std::string waiting;
            if (partOf->contains("steps") && (*partOf)["steps"].is_array())
            {
                for (const nlohmann::json& step : (*partOf)["steps"])
                {
                    if (TextAt(step, "condition") != "passed")
                    {
                        waiting += (waiting.empty() ? "" : ", ") + TextAt(step, "step") + " " + TextAt(step, "condition");
                    }
                }
            }
            if (!waiting.empty())
            {
                pair("not passed", waiting);
            }
            bool hasOwnRecipe = partOf->contains("recipe") && (*partOf)["recipe"].is_string();
            pair("build", hasOwnRecipe ? TextAt(*partOf, "recipe") + ", which its box opens into"
                                       : std::string("a script of its own"));
        }

        // What is wired: as the recipe writes it for one of its own nodes, as
        // laid open for a node inside a group.
        heading("Wired");
        bool isAnyWired = false;
        if (row != nullptr)
        {
            const nlohmann::json in = row->value("in", nlohmann::json::object());
            for (auto entry = in.begin(); entry != in.end(); ++entry)
            {
                pair(entry.key(), "from " + ValueText(entry.value()));
                isAnyWired = true;
            }
        }
        else
        {
            for (const nlohmann::json& wire : plain->value("in", nlohmann::json::array()))
            {
                std::string from = TextAt(wire, "from") + "." + TextAt(wire, "output");
                for (const nlohmann::json& part : wire.value("key", nlohmann::json::array()))
                {
                    from += "." + (part.is_string() ? part.get<std::string>() : part.dump());
                }
                pair(TextAt(wire, "input"), "from " + from);
                isAnyWired = true;
            }
        }
        if (!isAnyWired)
        {
            add("nothing: it reads no other node.", 8.0f, smallScale, dim);
        }
        heading("Set");
        const nlohmann::json set = said.value("set", nlohmann::json::object());
        for (auto entry = set.begin(); entry != set.end(); ++entry)
        {
            pair(entry.key(), ValueText(entry.value()));
        }
        if (set.empty())
        {
            add("nothing: its type's defaults.", 8.0f, smallScale, dim);
        }
        const nlohmann::json note = said.value("note", nlohmann::json::object());
        if (note.is_object() && !note.empty())
        {
            heading("Note");
            for (auto entry = note.begin(); entry != note.end(); ++entry)
            {
                pair(entry.key(), ValueText(entry.value()));
            }
        }
        // A group: the nodes inside it, each as it stands.
        if (isGroup)
        {
            heading("Inside");
            for (const nlohmann::json& inner : row->value("plain", nlohmann::json::array()))
            {
                std::string innerWhy = TextAt(inner, "condition_why");
                add(TextAt(inner, "id") + "  " + TextAt(inner, "type") + "  " + TextAt(inner, "condition") +
                        (innerWhy.empty() ? "" : ": " + innerWhy),
                    8.0f, smallScale, StateColor(TextAt(inner, "condition")));
            }
        }
        // What its last run told, and its log: a node of its own is one plain
        // node, whose run it is.
        const nlohmann::json* ran = plain;
        if (ran == nullptr && !isGroup && row->contains("plain") && !(*row)["plain"].empty())
        {
            ran = &(*row)["plain"][0];
        }
        if (ran != nullptr)
        {
            heading("Last told");
            const nlohmann::json last = ran->value("ran", nlohmann::json::object());
            if (last.empty())
            {
                add("never run", 8.0f, smallScale, dim);
            }
            else
            {
                char seconds[32];
                std::snprintf(seconds, sizeof(seconds), "%g", last.value("seconds", 0.0));
                add("run " + std::to_string(last.value("runs", 0)) + ", " + TextAt(last, "time") + ", " + seconds + " s, " +
                        TextAt(*ran, "runs"),
                    8.0f, smallScale, Theme::TextGray);
                const nlohmann::json told = last.value("told", nlohmann::json::object());
                for (auto entry = told.begin(); entry != told.end(); ++entry)
                {
                    pair(entry.key(), ValueText(entry.value()));
                }
            }
            const nlohmann::json wrote = ran->value("wrote", nlohmann::json::object());
            for (auto entry = wrote.begin(); entry != wrote.end(); ++entry)
            {
                pair("wrote " + entry.key(), ValueText(entry.value()));
            }
            std::string log = TextAt(*ran, "log");
            heading("Log");
            if (log.empty())
            {
                add("none: it has not run, or runs in no program of its own.", 8.0f, smallScale, dim);
            }
            else
            {
                add(log, 8.0f, smallScale, dim);
                const std::string& logText =
                    ModellingFileText(modelling.project + "/" + log, TextAt(last, "time") + "|" + log);
                std::vector<std::string> logLines;
                std::istringstream reading(logText);
                std::string read;
                while (std::getline(reading, read))
                {
                    if (!read.empty() && read.back() == '\r')
                    {
                        read.pop_back();
                    }
                    logLines.push_back(read);
                }
                const size_t most = 40;
                size_t first = logLines.size() > most ? logLines.size() - most : 0;
                if (first > 0)
                {
                    add("(its last " + std::to_string(most) + " lines of " + std::to_string(logLines.size()) + ")", 8.0f,
                        smallScale, dim);
                }
                for (size_t line = first; line < logLines.size(); ++line)
                {
                    add(logLines[line].empty() ? " " : logLines[line], 8.0f, smallScale * 0.95f, Theme::TextGray);
                }
            }
        }
        modelling.graphCardContent = y;
    }

    // Where it stands: beside its box, right of it, else left of it, never
    // over it, its top at the box's as the window lets it be.
    float boxX = anchor["rect"][0].get<float>();
    float boxY = anchor["rect"][1].get<float>();
    float boxWidth = anchor["rect"][2].get<float>();
    const float gap = 14.0f;
    float wanted = headHeight + modelling.graphCardContent + inset * 2.0f;
    float cardHeight = std::min(std::max(wanted, 160.0f), bottom - top);
    float cardX = rightX - cardWidth;
    if (boxX + boxWidth + gap + cardWidth <= rightX)
    {
        cardX = boxX + boxWidth + gap;
    }
    else if (boxX - gap - cardWidth >= leftX)
    {
        cardX = boxX - gap - cardWidth;
    }
    float cardY = std::clamp(boxY, top, std::max(top, bottom - cardHeight));
    glm::vec4 card(cardX, cardY, cardWidth, cardHeight);
    modelling.graphCardRect = card;

    BendGUI::BeginLayer("editor.modelling-graph-card");
    BendGUI::OccupyRect(card.x, card.y, card.z, card.w);
    BendGUI::DrawDropShadow(card.x, card.y, card.z, card.w, Theme::MenuShadow, 18.0f, 6.0f, Theme::RadiusPanel);
    BendGUI::DrawPanel(card.x, card.y, card.z, card.w, Theme::Background, Theme::RadiusPanel, Theme::StrokeRegular,
                       Theme::BorderLight);
    // Its head: the state's dot and the node's id. Escape, a click on its
    // box again or on the bare map shut it.
    float headY = card.y + headHeight * 0.5f + 2.0f;
    float titleX = card.x + inset + Theme::TextInset;
    DrawStateDot(titleX, headY - 4.0f, 8.0f, TextAt(anchor, "word"));
    float titleScale = Theme::LabelScale * 1.1f;
    float titleRoom = card.x + card.z - inset - Theme::TextInset - (titleX + 14.0f);
    std::vector<std::string> shownTitle = BendGUI::WrapText(modelling.graphCard, std::max(titleRoom, 20.0f), titleScale,
                                                            BendGUI::TextWrapMode::Ellipsis);
    BendGUI::DrawText(shownTitle.empty() ? std::string() : shownTitle.front(), titleX + 14.0f,
                      BendGUI::GetCenteredTextBaseline(headY, titleScale), titleScale, Theme::TextLightGray);

    // Its lines, scrolling inside it.
    float contentTop = card.y + headHeight;
    float contentHeight = card.y + card.w - contentTop;
    float fullHeight = modelling.graphCardContent + inset * 2.0f;
    modelling.graphCardScroll = std::clamp(modelling.graphCardScroll, std::min(contentHeight - fullHeight, 0.0f), 0.0f);
    BendGUI::BeginScrollView(card.x, contentTop, card.z, contentHeight, modelling.graphCardScroll,
                             std::max(fullHeight, contentHeight));
    float originY = contentTop + inset * 0.5f + modelling.graphCardScroll;
    for (const ModellingPanel::GraphCardLine& line : modelling.graphCardLines)
    {
        float lineTop = originY + line.y;
        if (lineTop + line.height < contentTop || lineTop > card.y + card.w)
        {
            continue;
        }
        BendGUI::DrawText(line.text, card.x + line.x, BendGUI::GetCenteredTextBaseline(lineTop + line.height * 0.5f, line.scale),
                          line.scale, line.color);
    }
    BendGUI::EndScrollView();
    BendGUI::EndLayer();
}

nlohmann::json EditorUIProjectScene::ModellingGraphState() const
{
    // What the graph showed last frame (combined-modelling.md G3), so it is
    // checked without a picture: the object, each box with its ports and
    // where they stand, each wire, the groups open, the card, and the texts
    // cut and the boxes overlapping (both 0 when it reads whole).
    auto rect = [](const glm::vec4& value) { return nlohmann::json::array({value.x, value.y, value.z, value.w}); };
    nlohmann::json state = modelling.graphExtras;
    state["shown"] = modelling.isGraphShown;
    state["asked"] = modelling.isGraphAsked;
    state["rect"] = rect(modelling.graphRect);
    state["boxes"] = modelling.graphBoxes;
    state["wires"] = modelling.graphWires;
    state["openGroups"] = modelling.openGroups;
    state["card"] = modelling.graphCard;
    state["cardRect"] = rect(modelling.graphCardRect);
    state["cardLines"] = modelling.graphCardLines.size();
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
    state["problem"] = modelling.graphProblem;
    state["seconds"] = modelling.graphSeconds;
    if (modelling.hasGraph)
    {
        state["ageSeconds"] =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - modelling.graphReadAt).count();
    }
    return state;
}
