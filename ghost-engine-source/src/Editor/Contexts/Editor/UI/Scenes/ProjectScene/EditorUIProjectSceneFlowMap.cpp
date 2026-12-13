// The project's map drawn (project-flow.md M1 c): in place of the viewport
// and the column while it is shown, the project's title and a line that sums
// the flow up, its nodes' cards laid out for the window's size (Modelling,
// the Architect, the Game, Export), the edges between them, a legend and the
// keys. A card is a button that opens its node; Export and the Game carry an
// action of their own, and the Architect's a line to type to it. The engine
// lays the map out (D1): nothing is dragged, panned or zoomed.
//
// Here too the Game's own map (D16): in the Game workspace, in the
// viewport's place, Assets and Codes at its left going into Build, and Build
// into the Scene at its right (D17), whose card opens the viewport.
//
// And the small nodes' cards (M2 b): Build, Export and Assets open beside
// their node on a map, or under the bar's middle in a workspace.
//
// The Game node's picture is the game drawn into the card now and then and
// read back into a texture, drawn every frame in between: while the map is
// shown the game is not drawn every frame (ProjectFlow::PictureEvery*).

#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"
#include "BendGUI.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/Builder/UnbuiltGame.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/WindowService.h"
#include "Contexts/Editor/AI/AIService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/Input.h"
#include "Infrastructure/Bridges/IGLBridge.h"
#include <glad/glad.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace
{
    // Text, on the font BendGUI loads at 64 (Theme::LabelScale is a card's
    // name): the map's title, a card's name, its facts, the word beside a
    // state dot, a big number, an edge's word.
    const float TitleScale = 0.68f;
    const float NameScale = 0.45f;
    const float FactScale = 0.38f;
    const float WordScale = 0.36f;
    const float BigScale = 0.72f;
    const float SmallScale = 0.33f;

    // A card's inside, in points: its padding, its title row, the gap under
    // it, a line of facts.
    const float Padding = 12.0f;
    const float HeadHeight = 18.0f;
    const float HeadGap = 8.0f;
    const float LineHeight = 16.0f;
    const float ActionHeight = 23.0f;

    // The map's margins and the room its heading and legend take.
    const float Margin = 48.0f;
    const float HeadingHeight = 58.0f;
    const float LegendHeight = 48.0f;

    // The columns: Modelling over the Architect, the Game, Export; the gaps
    // between them stretch with the window, within these. On the Game's map
    // Assets and Codes are a narrow column of their own, and Build another.
    const float WideColumn = 300.0f;
    const float NarrowColumn = 190.0f;
    const float GameMapNarrowColumn = 230.0f;
    const float GameColumn = 360.0f;
    const float ExportColumn = 180.0f;
    const float LeastGap = 28.0f;
    // The project's own nodes' row (M4 d): how far under the map's, and apart.
    const float OwnRowGap = 28.0f;
    const float OwnCardGap = 16.0f;
    const float MostGap = 130.0f;
    // The Game card takes what a large window has to spare, up to this.
    const float MostGameColumn = 720.0f;

    const size_t RowsShown = 3;
    const float RowHeight = 30.0f;

    glm::vec4 WithAlpha(glm::vec4 color, float alpha)
    {
        color.a *= alpha;
        return color;
    }

    glm::vec4 Mixed(const glm::vec4& from, const glm::vec4& to, float amount)
    {
        return from + (to - from) * amount;
    }

    glm::vec4 StateColor(const std::string& state)
    {
        if (state == "waiting")
        {
            return Theme::StatusWaiting;
        }
        if (state == "working")
        {
            return Theme::AppSign;
        }
        if (state == "failed")
        {
            return Theme::StatusDown;
        }
        return Theme::StatusConnected;
    }

    // A project's own node (M4 d) has a run's icon or an open's.
    unsigned int IconFor(const std::string& id, const std::string& ownKind = std::string())
    {
        static std::map<std::string, unsigned int> icons;
        // Every Modelling node has Modelling's icon (D18).
        std::string node = !ownKind.empty() ? "own " + ownKind : id.rfind("modelling:", 0) == 0 ? "modelling" : id;
        auto found = icons.find(node);
        if (found != icons.end())
        {
            return found->second;
        }
        static const std::map<std::string, std::string> paths = {
            {"modelling", Constants::IconModelling}, {"assets", Constants::IconCopy},
            {"codes", Constants::IconOpenProject},
            {"architect", Constants::IconChat},      {"build", Constants::IconSettings},
            {"game", Constants::IconPlay},           {"scene", Constants::IconMove},
            {"export", Constants::IconExport},
            {"own run", Constants::IconAdjust},      {"own open", Constants::IconOpenProject}};
        auto path = paths.find(node);
        unsigned int icon = BendGUI::LoadIcon(path != paths.end() ? path->second : Constants::IconAdjust);
        icons[node] = icon;
        return icon;
    }

    void DrawDot(float centreX, float centreY, float size, const glm::vec4& color)
    {
        BendGUI::DrawPanel(centreX - size * 0.5f, centreY - size * 0.5f, size, size, color, size * 0.5f);
    }

    void DrawRing(float centreX, float centreY, float size, const glm::vec4& color)
    {
        BendGUI::DrawPanel(centreX - size * 0.5f, centreY - size * 0.5f, size, size, glm::vec4(0.0f), size * 0.5f,
                           1.2f, color);
    }

    // The flow's nodes are the scene's own (a private type), read here by shape.
    template <typename Nodes>
    const nlohmann::json& FactsOf(const Nodes& nodes, const std::string& id)
    {
        static const nlohmann::json none = nlohmann::json::object();
        for (const auto& node : nodes)
        {
            if (node.id == id)
            {
                return node.facts;
            }
        }
        return none;
    }

    std::string TextOf(const nlohmann::json& object, const char* key)
    {
        if (!object.is_object() || !object.contains(key) || !object[key].is_string())
        {
            return std::string();
        }
        return object[key].get<std::string>();
    }

    // One kind of the assets as a card says it: "138 models", "1 font" (M4 b).
    std::string KindCounted(const nlohmann::json& kind)
    {
        unsigned long long count = kind.value("count", 0ULL);
        return std::to_string(count) + " " + (count == 1 ? TextOf(kind, "one") : TextOf(kind, "kind"));
    }

    // "run" or "open" for a project's own node (M4 d), "" for the engine's.
    std::string OwnKind(const nlohmann::json& facts)
    {
        return facts.value("own", false) ? facts.value("kind", std::string()) : std::string();
    }

    // What a project's own node says (M4 d), first and second: a run node
    // where its last run stands and its command, an open node what it opens
    // and with what.
    std::pair<std::string, std::string> OwnLines(const nlohmann::json& facts)
    {
        if (facts.value("kind", std::string()) == "open")
        {
            std::string open = facts.value("open", std::string());
            bool isAddress = open.rfind("http", 0) == 0;
            if (isAddress)
            {
                size_t hostStart = open.find("//") + 2;
                std::string host = open.substr(hostStart, open.find('/', hostStart) - hostStart);
                return {"a page on " + host, "opens in the browser"};
            }
            return {open.substr(open.find_last_of('/') + 1), "opens with the system"};
        }
        std::string command = facts.value("command", std::string());
        if (facts.value("running", false))
        {
            return {"running for " + std::to_string((int)facts.value("seconds", 0.0)) + " s", command};
        }
        if (!facts.contains("last"))
        {
            return {"not run yet", command};
        }
        const nlohmann::json& last = facts["last"];
        std::string ago = last.value("ago", std::string());
        if (last.value("passed", false))
        {
            return {"passed " + ago + ", in " + last.value("took", std::string()), command};
        }
        if (!last.value("refused", std::string()).empty())
        {
            return {"not run: its code is not trusted", "Build asks about it first"};
        }
        if (last.value("stopped", false))
        {
            return {"stopped " + ago, command};
        }
        return {"failed " + ago + ", exit code " + std::to_string(last.value("exitCode", 0)), command};
    }

    // Text cut with an ellipsis to fit, or nothing when no character fits.
    std::string Fitted(const std::string& text, float maxWidth, float scale)
    {
        if (maxWidth <= 0.0f)
        {
            return std::string();
        }
        if (BendGUI::GetTextWidth(text, scale) <= maxWidth)
        {
            return text;
        }
        std::vector<std::string> lines = BendGUI::WrapText(text, maxWidth, scale, BendGUI::TextWrapMode::Ellipsis);
        return lines.empty() ? std::string() : lines.front();
    }

    // + Modelling's card (D18): a row, or its field and a line while a new
    // node is named.
    const float NewModellingHeight = 30.0f;
    const float NewModellingFormHeight = Padding + 26.0f + 6.0f + LineHeight + Padding;
    const float ModellingGap = 12.0f;
    const float CompactModellingHeight = Padding * 2.0f + HeadHeight;

    float ModellingCardHeight(size_t rows)
    {
        float height = Padding + HeadHeight + 6.0f + 30.0f + LineHeight + Padding;
        if (rows > 0)
        {
            height += 6.0f + (float)rows * RowHeight;
        }
        return height;
    }

    bool Overlap(const glm::vec4& a, const glm::vec4& b)
    {
        return a.x < b.x + b.z && b.x < a.x + a.z && a.y < b.y + b.w && b.y < a.y + a.w;
    }

    // The faint dots of a map inside a card, as Modelling's maps have them.
    void DrawCardDots(float x, float top, float width, float height)
    {
        const float spacing = 22.0f;
        const float dot = 1.2f;
        glm::vec4 dotColor = WithAlpha(Theme::TextGray, 0.09f);
        for (float y = top + spacing; y < top + height; y += spacing)
        {
            glm::vec2 start(x + spacing * 0.5f - dot * 0.5f, y);
            glm::vec2 end(x + width, y);
            BendGUI::DrawCurve(start, start, end, end, dot, dotColor, dot, spacing - dot);
        }
    }

    // A build at its work (ProjectBuilder::IsWorking), as the Build and Game
    // cards show it in place of a popup (parallel-project-builds.md D6): its
    // word, "compiling 12 of 35", "linking" or "building", and how far its
    // compiles have come, 0 to 1, or -1 while they are not counted. False for
    // no build, and for one that only finds its module kept.
    bool BuildAtWork(std::string& outWord, float& outFraction)
    {
        ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();
        if (!builder->IsBusy() || builder->PendingTrust().has_value() || !builder->IsWorking())
        {
            return false;
        }
        size_t finished = 0;
        size_t needed = 0;
        outWord = "building";
        outFraction = -1.0f;
        if (builder->CompileProgress(finished, needed) && needed > 0)
        {
            outWord = finished < needed ? "compiling " + std::to_string(finished) + " of " + std::to_string(needed)
                                        : "linking";
            outFraction = std::min(1.0f, (float)finished / (float)needed);
        }
        return true;
    }

    // The build's bar: a track, and as much of it filled as its compiles have
    // come; the track alone while they are not counted.
    void DrawBuildBar(float x, float y, float width, float fraction)
    {
        const float barHeight = 2.0f;
        BendGUI::DrawPanel(x, y, width, barHeight, Theme::Border, barHeight * 0.5f);
        float fillWidth = width * std::max(0.0f, fraction);
        if (fillWidth >= barHeight)
        {
            BendGUI::DrawPanel(x, y, fillWidth, barHeight, Theme::AppSign, barHeight * 0.5f);
        }
    }

    double SecondsSinceStart()
    {
        static const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }
}

void EditorUIProjectScene::DrawFlowText(const std::string& text, float x, float centreY, float scale,
                                        const glm::vec4& color, float maxWidth)
{
    std::string shown = text;
    if (maxWidth <= 0.0f)
    {
        return;
    }
    if (BendGUI::GetTextWidth(text, scale) > maxWidth)
    {
        std::vector<std::string> lines = BendGUI::WrapText(text, maxWidth, scale, BendGUI::TextWrapMode::Ellipsis);
        shown = lines.empty() ? std::string() : lines.front();
        flow.shortenedTexts++;
    }
    BendGUI::DrawText(shown, x, BendGUI::GetCenteredTextBaseline(centreY, scale), scale, color);
}

void EditorUIProjectScene::DrawFlowEdge(const ProjectFlow::Edge& edge, glm::vec2 start, glm::vec2 end, bool isSoft,
                                        nlohmann::json& drawnEdges)
{
    glm::vec4 color = Theme::BorderLight;
    float dash = 0.0f;
    float gapLength = 0.0f;
    float phase = 0.0f;
    if (edge.runs)
    {
        // Its dashes run along it, eleven points in 0.7 s, drawn every frame
        // (editor-performance.md M4 (2)).
        WindowService::KeepDrawing();
        color = Theme::AppSign;
        dash = 5.0f;
        gapLength = 6.0f;
        phase = (float)std::fmod(SecondsSinceStart() * 11.0 / 0.7, 11.0);
    }
    else
    {
        if (edge.state == "waiting" || edge.state == "failed")
        {
            color = WithAlpha(StateColor(edge.state), 0.8f);
        }
        if (isSoft)
        {
            dash = 3.0f;
            gapLength = 5.0f;
        }
    }
    std::string colorName = edge.runs ? "working" : (edge.state == "waiting" || edge.state == "failed") ? edge.state
                                                                                                         : "border";
    drawnEdges.push_back(
        {{"from", edge.from}, {"to", edge.to}, {"color", colorName}, {"dashed", dash > 0.0f}, {"phase", phase}});
    float reach = std::max(36.0f, std::abs(end.x - start.x) * 0.5f);
    BendGUI::DrawCurve(start, start + glm::vec2(reach, 0.0f), end - glm::vec2(reach, 0.0f), end, 1.4f, color, dash,
                       gapLength, -phase);
    DrawDot(start.x, start.y, 5.2f, color);
    DrawDot(end.x, end.y, 5.2f, color);
    if (!edge.label.empty())
    {
        float labelWidth = BendGUI::GetTextWidth(edge.label, SmallScale);
        glm::vec2 middlePoint = (start + end) * 0.5f;
        BendGUI::DrawText(edge.label, middlePoint.x - labelWidth * 0.5f,
                          BendGUI::GetCenteredTextBaseline(middlePoint.y - 8.0f, SmallScale), SmallScale,
                          WithAlpha(Theme::TextGray, 0.75f));
    }
}

const std::map<std::string, glm::vec4>* EditorUIProjectScene::ShownFlowCards() const
{
    if (IsMapDrawn())
    {
        return &flow.cards;
    }
    if (IsGameMapDrawn())
    {
        return &flow.gameCards;
    }
    return nullptr;
}

void EditorUIProjectScene::DrawProjectFlow(int win_w, int win_h)
{
    UpdateProjectFlow();
    flow.drawnFrames++;
    flow.shortenedTexts = 0;
    float width = (float)win_w;
    float height = (float)win_h;
    float top = BarBottom();

    // The ground: the viewport's colour and a faint grid of dots, each row
    // one dashed curve of dots a point and a fifth long, going on under the
    // top bar in the same rows, where its card floats on them with no band
    // (D54, as the objects' map's, D47, D49).
    BendGUI::DrawPanel(0.0f, 0.0f, width, height, Theme::SceneBackground);
    const float spacing = 22.0f;
    const float dot = 1.2f;
    glm::vec4 dotColor = Mixed(Theme::SceneBackground, Theme::TextGray, 0.13f);
    modelling.isGroundUnderBar = true;
    float firstRow = top + spacing;
    while (firstRow - spacing > 4.0f)
    {
        firstRow -= spacing;
    }
    for (float y = firstRow; y < height; y += spacing)
    {
        glm::vec2 start(spacing * 0.5f - dot * 0.5f, y);
        glm::vec2 end(width, y);
        BendGUI::DrawCurve(start, start, end, end, dot, dotColor, dot, spacing - dot);
    }

    // The heading: the project's title and the line that sums the map up.
    std::string title;
    {
        ProjectService* projectService = Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService->projectMutex);
        title = projectService->activeProjectTitle;
    }
    float headingTop = top + 18.0f;
    // The title is renamed here, as it was in the bar before the bar became
    // the workspaces' (M2 a): its field's text where the heading's stands.
    DrawProjectTitle(Margin - Theme::TextInset, width - Margin * 2.0f, headingTop + 12.0f, TitleScale, 30.0f, 420.0f);
    glm::vec4 summaryColor = StateColor(flow.waiting > 0 ? "waiting" : flow.failed > 0 ? "failed" : "ready");
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (flow.waiting == 0 && flow.failed == 0 && node.state == "working")
        {
            summaryColor = Theme::AppSign;
        }
    }
    DrawDot(Margin + 3.5f, headingTop + 36.0f, 7.0f, summaryColor);
    DrawFlowText(flow.summary, Margin + 14.0f, headingTop + 36.0f, FactScale, Theme::TextGray,
                 width - Margin * 2.0f - 14.0f);

    // The columns across, their gaps stretched with the window; narrowed
    // where it is too small, the Game's first. A window with room to spare
    // once the gaps are at their widest gives it to the Game's picture, as
    // far as the height lets it.
    float contentTop = headingTop + HeadingHeight;
    float contentBottom = height - LegendHeight;
    // The project's own nodes (M4 d): a row of narrow cards under the map's,
    // which have the room above it.
    std::vector<const ProjectFlow::Node*> ownNodes;
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (!OwnKind(node.facts).empty())
        {
            ownNodes.push_back(&node);
        }
    }
    float ownHeight = Padding + HeadHeight + HeadGap + LineHeight * 2.0f + Padding;
    float ownTop = contentBottom - ownHeight;
    if (!ownNodes.empty())
    {
        contentBottom = ownTop - OwnRowGap;
    }
    float wide = WideColumn;
    float room = width - Margin * 2.0f;
    float gameChrome = Padding + HeadHeight + 9.0f + 8.0f + LineHeight + Padding;
    float tallestGame = (contentBottom - contentTop - 24.0f - gameChrome) * 16.0f / 9.0f + Padding * 2.0f;
    float spareGame = room - (wide + ExportColumn) - MostGap * 2.0f;
    float game = std::max(GameColumn, std::min({spareGame, MostGameColumn, tallestGame}));
    float columns = wide + game + ExportColumn;
    float gap = (room - columns) / 2.0f;
    if (gap < LeastGap)
    {
        float missing = LeastGap * 2.0f + columns - room;
        float fromGame = std::min(missing, game - 260.0f);
        game -= fromGame;
        wide -= std::min(missing - fromGame, wide - 240.0f);
        gap = LeastGap;
    }
    gap = std::min(gap, MostGap);
    float spread = wide + game + ExportColumn + gap * 2.0f;
    float left = std::max(Margin, (width - spread) * 0.5f);
    float wideX = left;
    float gameX = wideX + wide + gap;
    float exportX = gameX + game + gap;

    // Down: each card as tall as what it holds, the Game and Export in the
    // middle, the Modelling nodes (D18) one over another and + Modelling
    // under them, over the Architect, with room between for the edges into
    // the Game. Each Modelling node shows its objects under way while the
    // column has room for them, else its count alone.
    std::vector<const ProjectFlow::Node*> modellingCards;
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (node.in.empty() && IsModellingFlowNode(node.id))
        {
            modellingCards.push_back(&node);
        }
    }
    float architectHeight = Padding + HeadHeight + HeadGap + 44.0f + 8.0f + 26.0f + Padding;
    float pictureHeight = (game - Padding * 2.0f) * 9.0f / 16.0f;
    float gameHeight = Padding + HeadHeight + 9.0f + pictureHeight + 8.0f + LineHeight + Padding;
    float exportHeight = Padding + HeadHeight + 6.0f + 30.0f + LineHeight + 8.0f + ActionHeight + Padding;
    float newModellingHeight = flow.isNamingModelling ? NewModellingFormHeight : NewModellingHeight;
    auto modellingHeights = [&](size_t rowsAtMost)
    {
        std::vector<float> heights;
        for (const ProjectFlow::Node* node : modellingCards)
        {
            size_t rows = std::min(rowsAtMost, node->facts.value("underWay", nlohmann::json::array()).size());
            heights.push_back(ModellingCardHeight(rows));
        }
        return heights;
    };
    auto stackHeight = [&](const std::vector<float>& heights)
    {
        float total = newModellingHeight;
        for (float height : heights)
        {
            total += height + ModellingGap;
        }
        return total;
    };
    size_t rowsEach = RowsShown;
    while (rowsEach > 0 &&
           stackHeight(modellingHeights(rowsEach)) + 36.0f + architectHeight > contentBottom - contentTop)
    {
        rowsEach--;
    }
    std::vector<float> heights = modellingHeights(rowsEach);
    if (stackHeight(heights) + 36.0f + architectHeight > contentBottom - contentTop)
    {
        // Still too many: each its title row alone, its state and word.
        for (float& height : heights)
        {
            height = CompactModellingHeight;
        }
    }
    float modellingHeight = stackHeight(heights);

    float middle = (contentTop + contentBottom) * 0.5f;
    float between = std::clamp(contentBottom - contentTop - modellingHeight - architectHeight - 40.0f, 36.0f, 150.0f);
    float columnHeight = modellingHeight + between + architectHeight;
    float modellingY = std::max(contentTop, middle - columnHeight * 0.5f);
    float architectY = modellingY + modellingHeight + between;
    float gameY = std::max(contentTop, middle - gameHeight * 0.5f);

    std::map<std::string, glm::vec4> cards;
    float stackY = modellingY;
    for (size_t index = 0; index < modellingCards.size(); index++)
    {
        cards[modellingCards[index]->id] = {wideX, stackY, wide, heights[index]};
        stackY += heights[index] + ModellingGap;
    }
    flow.newModellingRect = {wideX, stackY, wide, newModellingHeight};
    cards["architect"] = {wideX, architectY, wide, architectHeight};
    cards["game"] = {gameX, gameY, game, gameHeight};
    cards["export"] = {exportX, gameY + (gameHeight - exportHeight) * 0.5f, ExportColumn, exportHeight};
    if (!ownNodes.empty())
    {
        float count = (float)ownNodes.size();
        float across = std::min(NarrowColumn, (room - OwnCardGap * (count - 1.0f)) / count);
        for (size_t index = 0; index < ownNodes.size(); index++)
        {
            cards[ownNodes[index]->id] = {left + (float)index * (across + OwnCardGap), ownTop, across, ownHeight};
        }
    }
    flow.cards = cards;
    flow.overlappingCards = 0;
    for (auto first = cards.begin(); first != cards.end(); ++first)
    {
        for (auto second = std::next(first); second != cards.end(); ++second)
        {
            flow.overlappingCards += Overlap(first->second, second->second) ? 1 : 0;
        }
        flow.overlappingCards += Overlap(first->second, flow.newModellingRect) ? 1 : 0;
    }

    // The edges, under the cards: out of a card's right side, into the next
    // one's left, each by the state of the node it leaves.
    flow.drawnEdges = nlohmann::json::array();
    flow.drawnRings.clear();
    auto rightAt = [&](const std::string& id, float fraction)
    {
        const glm::vec4& card = cards[id];
        return glm::vec2(card.x + card.z, card.y + card.w * fraction);
    };
    auto leftAt = [&](const std::string& id, float fraction)
    {
        const glm::vec4& card = cards[id];
        return glm::vec2(card.x, card.y + card.w * fraction);
    };
    for (const ProjectFlow::Edge& edge : flow.edges)
    {
        if (!edge.in.empty())
        {
            continue;
        }
        if (IsModellingFlowNode(edge.from) && edge.to == "game" && cards.count(edge.from) > 0)
        {
            // Into the Game's upper part, one under another (D18).
            size_t index = 0;
            for (size_t at = 0; at < modellingCards.size(); at++)
            {
                index = modellingCards[at]->id == edge.from ? at : index;
            }
            float into = modellingCards.size() < 2 ? 0.3f
                                                   : 0.14f + 0.36f * (float)index / (float)(modellingCards.size() - 1);
            DrawFlowEdge(edge, rightAt(edge.from, 0.5f), leftAt("game", into), false, flow.drawnEdges);
        }
        else if (edge.from == "architect" && edge.to == "game")
        {
            DrawFlowEdge(edge, rightAt("architect", 0.5f), leftAt("game", 0.72f), false, flow.drawnEdges);
        }
        else if (edge.from == "game" && edge.to == "export")
        {
            DrawFlowEdge(edge, rightAt("game", 0.5f), leftAt("export", 0.5f), false, flow.drawnEdges);
        }
    }

    // The cards, in the order of D3; a click opens the node. The Game's own
    // nodes stand on its map (D16).
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (!node.in.empty())
        {
            continue;
        }
        if (DrawFlowCard(node, cards[node.id]))
        {
            // A second click on a node whose card is open closes it.
            Contexts::Get<CommandRegistry>()->Execute("open_node", {{"node", node.id}, {"open", flow.card != node.id}},
                                                      "map");
        }
    }
    DrawNewModellingCard(flow.newModellingRect);

    // The legend, bottom left, and the keys, bottom right.
    float legendY = height - 24.0f;
    float x = Margin;
    const char* words[] = {"ready", "waits for you", "working", "failed"};
    const char* states[] = {"ready", "waiting", "working", "failed"};
    for (int index = 0; index < 4; index++)
    {
        DrawDot(x + 3.5f, legendY, 7.0f, StateColor(states[index]));
        BendGUI::DrawText(words[index], x + 13.0f, BendGUI::GetCenteredTextBaseline(legendY, WordScale), WordScale,
                          WithAlpha(Theme::TextGray, 0.8f));
        x += 13.0f + BendGUI::GetTextWidth(words[index], WordScale) + 18.0f;
    }
#ifdef __APPLE__
    std::string keys = "M  the map      Cmd+K  commands";
#else
    std::string keys = "M  the map      Ctrl+K  commands";
#endif
    float keysWidth = BendGUI::GetTextWidth(keys, WordScale);
    if (width - Margin - keysWidth > x + 24.0f)
    {
        BendGUI::DrawText(keys, width - Margin - keysWidth, BendGUI::GetCenteredTextBaseline(legendY, WordScale),
                          WordScale, WithAlpha(Theme::TextGray, 0.8f));
    }
}

void EditorUIProjectScene::DrawGameMap(int win_w, int win_h, float top)
{
    // The Game's own map (D16, the user, 2026-12-09: "Assets ve Build
    // node'larını Game node'unun içine alalım. Game node'una girdiğimizde
    // orda da bir node görünümü olsun"): in a card under the bar, as
    // Modelling's objects' map stands, its heading (Game and a line that sums
    // its nodes up), Assets over Codes at the left, both going into Build,
    // and Build alone into the Scene at the right (D17), as large as the
    // card lets it be, with the module that runs it. The Scene's card opens
    // the viewport.
    flow.gameDrawnFrames++;
    int projectShortened = flow.shortenedTexts;
    flow.shortenedTexts = 0;
    flow.gameDrawnRings.clear();
    flow.gameDrawnEdges = nlohmann::json::array();
    float mapLeft = Theme::WindowPadding();
    float mapTop = top + Theme::PanelGap;
    float mapWidth = (float)win_w - Theme::WindowPadding() * 2.0f;
    float mapHeight = (float)win_h - Theme::WindowPadding() - mapTop;
    flow.gameMapRect = {mapLeft, mapTop, mapWidth, mapHeight};
    if (mapWidth <= 0.0f || mapHeight <= 0.0f)
    {
        flow.shortenedTexts = projectShortened;
        return;
    }
    BeginSidePanelCard(mapLeft, mapTop, mapWidth, mapHeight);
    DrawCardDots(mapLeft, mapTop, mapWidth, mapHeight);

    // The heading, as Modelling's: the name, then the line with its dot.
    float inset = Theme::CardPadding() + 6.0f;
    float titleScale = Theme::LabelScale * 1.3f;
    float innerWidth = mapWidth - inset * 2.0f;
    DrawFlowText("Game", mapLeft + inset, mapTop + inset + 13.0f, titleScale, Theme::TextLightGray, innerWidth);
    float summaryY = mapTop + inset + 35.0f;
    flow.gameMapHeadingBottom = summaryY + 12.0f;
    std::string summaryState = flow.gameWaiting > 0 ? "waiting" : flow.gameFailed > 0 ? "failed" : "ready";
    glm::vec4 summaryColor = StateColor(summaryState);
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (node.in == "game" && summaryState == "ready" && node.state == "working")
        {
            summaryColor = Theme::AppSign;
        }
    }
    DrawDot(mapLeft + inset + 3.5f, summaryY, 7.0f, summaryColor);
    DrawFlowText(flow.gameSummary, mapLeft + inset + 14.0f, summaryY, FactScale, Theme::TextGray, innerWidth - 14.0f);

    // The columns (D17): Assets over Codes, then Build, then the Scene, as
    // wide as the room and the height let its picture be; the two gaps
    // stretch within their bounds, and the whole is centred. Build stands
    // level with the Scene's middle, Assets and Codes either side of it.
    float contentTop = mapTop + inset + 62.0f;
    float contentBottom = mapTop + mapHeight - inset - 12.0f;
    float room = innerWidth - 48.0f;
    float narrow = GameMapNarrowColumn;
    float sceneChrome = Padding + HeadHeight + 9.0f + 8.0f + LineHeight + Padding;
    float tallestScene = (contentBottom - contentTop - sceneChrome) * 16.0f / 9.0f + Padding * 2.0f;
    float scene = std::min({room - narrow * 2.0f - 120.0f, tallestScene, 960.0f});
    scene = std::max(scene, 300.0f);
    float gap = std::clamp((room - narrow * 2.0f - scene) * 0.5f, 60.0f, 120.0f);
    float spread = narrow * 2.0f + gap * 2.0f + scene;
    float columnLeft = mapLeft + std::max(inset, (mapWidth - spread) * 0.5f);
    float buildX = columnLeft + narrow + gap;
    float sceneX = buildX + narrow + gap;
    float sceneHeight = sceneChrome + (scene - Padding * 2.0f) * 9.0f / 16.0f;
    float middle = (contentTop + contentBottom) * 0.5f;
    float sceneY = std::max(contentTop, middle - sceneHeight * 0.5f);
    float sceneMiddle = sceneY + sceneHeight * 0.5f;
    float smallHeight = Padding + HeadHeight + HeadGap + LineHeight * 2.0f + Padding;
    float buildHeight = Padding + HeadHeight + HeadGap + LineHeight * 2.0f + 8.0f + ActionHeight + Padding;
    const float between = 44.0f;
    float buildY = std::max(contentTop, sceneMiddle - buildHeight * 0.5f);
    float assetsY = std::max(contentTop, sceneMiddle - between * 0.5f - smallHeight);
    float codesY = assetsY + smallHeight + between;

    std::map<std::string, glm::vec4> cards;
    cards["assets"] = {columnLeft, assetsY, narrow, smallHeight};
    cards["codes"] = {columnLeft, codesY, narrow, smallHeight};
    cards["build"] = {buildX, buildY, narrow, buildHeight};
    cards["scene"] = {sceneX, sceneY, scene, sceneHeight};
    flow.gameCards = cards;

    // The edges, under the cards: into Build above and below its middle,
    // into the Scene at its middle.
    for (const ProjectFlow::Edge& edge : flow.edges)
    {
        if (edge.in != "game" || cards.count(edge.from) == 0 || cards.count(edge.to) == 0)
        {
            continue;
        }
        const glm::vec4& from = cards[edge.from];
        const glm::vec4& to = cards[edge.to];
        float into = edge.to != "build" ? 0.5f : edge.from == "assets" ? 0.35f : 0.65f;
        DrawFlowEdge(edge, glm::vec2(from.x + from.z, from.y + from.w * 0.5f), glm::vec2(to.x, to.y + to.w * into),
                     false, flow.gameDrawnEdges);
    }

    // The cards: Assets, Codes and Build open their own beside them (a
    // second click closes it), the Scene the viewport.
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (node.in != "game" || cards.count(node.id) == 0)
        {
            continue;
        }
        if (DrawFlowCard(node, cards[node.id]))
        {
            if (node.id == "scene")
            {
                registry->Execute("open_node", {{"node", "scene"}}, "map");
            }
            else
            {
                registry->Execute("open_node", {{"node", node.id}, {"open", flow.card != node.id}}, "map");
            }
        }
    }
    EndSidePanelCard();

    // Escape goes up to the project's map, as it does from Modelling's
    // objects' map; an open card takes it first, and a field, the chat or a
    // popup keep it.
    const int escapeKey = 256;
    bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    bool pressedEscape = isEscapeDown && !flow.wasGameMapEscapeDown && flow.card.empty() && !isChatCardShown &&
                         !IsModalOpen() && !BendGUI::IsAnyInputActive() && !flow.transition.isRunning;
    flow.wasGameMapEscapeDown = isEscapeDown;
    if (pressedEscape)
    {
        registry->Execute("show_flow", nlohmann::json::object(), "key Escape");
    }

    flow.gameShortenedTexts = flow.shortenedTexts;
    flow.shortenedTexts = projectShortened;
}

void EditorUIProjectScene::DrawNewModellingCard(const glm::vec4& rect)
{
    float x = rect.x;
    float y = rect.y;
    float w = rect.z;
    float h = rect.w;
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    const int escapeKey = 256;
    bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    bool pressedEscape = isEscapeDown && !flow.wasNamingEscapeDown;
    flow.wasNamingEscapeDown = isEscapeDown;
    flow.newModellingField = glm::vec4(0.0f);
    if (!flow.isNamingModelling)
    {
        // A quiet row: it makes something, and is no node of its own.
        bool isHovered = false;
        bool isClicked = BendGUI::DrawButton(x, y, w, h, WithAlpha(Theme::Background, 0.35f), Theme::Background,
                                             Theme::RadiusPanel, 1.0f, WithAlpha(Theme::Border, 0.7f), &isHovered);
        glm::vec4 color = isHovered ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray);
        std::string label = flow.isMakingModelling ? "Making a Modelling node..." : "+ Modelling";
        float labelWidth = BendGUI::GetTextWidth(label, FactScale);
        float startX = x + (w - labelWidth - 21.0f) * 0.5f;
        float centreY = y + h * 0.5f;
        BendGUI::DrawIcon(IconFor("modelling", ""), startX, centreY - 7.0f, 14.0f, 14.0f, color);
        DrawFlowText(label, startX + 21.0f, centreY, FactScale, color, labelWidth + 1.0f);
        if (isClicked && !flow.isMakingModelling)
        {
            flow.isNamingModelling = true;
            flow.modellingName.clear();
            flow.modellingNameProblem.clear();
            BendGUI::FocusInput(flow.modellingName);
        }
        return;
    }
    // Its name typed in its field: Enter makes it, Escape lets it go.
    BendGUI::DrawPanel(x, y, w, h, Theme::Background, Theme::RadiusPanel, 1.0f, Theme::BorderLight);
    float fieldX = x + Padding;
    float fieldY = y + Padding;
    float fieldWidth = w - Padding * 2.0f;
    flow.newModellingField = {fieldX, fieldY, fieldWidth, 26.0f};
    bool isTyping = BendGUI::IsInputActive(flow.modellingName);
    bool isSubmitted = BendGUI::DrawInput(fieldX, fieldY, fieldWidth, 26.0f, flow.modellingName,
                                          Theme::SceneBackground, Theme::TextLightGray, Theme::RadiusButtonSmall, 1.0f,
                                          isTyping ? glm::vec4(Theme::BorderLight) : glm::vec4(Theme::Border),
                                          "A new Modelling node's name...", FactScale);
    bool hasProblem = !flow.modellingNameProblem.empty();
    std::string line = flow.isMakingModelling ? "Making it..."
                       : hasProblem          ? flow.modellingNameProblem
                                             : "Enter makes it, Escape lets it go";
    DrawFlowText(line, fieldX, fieldY + 26.0f + 6.0f + LineHeight * 0.5f, FactScale,
                 hasProblem ? glm::vec4(Theme::StatusDown) : glm::vec4(Theme::TextGray), fieldWidth);
    if (pressedEscape && !flow.isMakingModelling)
    {
        flow.isNamingModelling = false;
        flow.modellingName.clear();
        flow.modellingNameProblem.clear();
        BendGUI::ClearInputFocus();
        return;
    }
    bool hasName = flow.modellingName.find_first_not_of(" 	") != std::string::npos;
    if (isSubmitted && hasName && !flow.isMakingModelling)
    {
        flow.modellingNameProblem.clear();
        CommandRegistry::Run made = registry->Execute("new_modelling_node", {{"name", flow.modellingName}}, "map");
        if (made.outcome != CommandRegistry::Run::Outcome::Ran)
        {
            flow.modellingNameProblem = made.problem;
        }
        else if (made.reply.IsDone() && !made.reply.Succeeded())
        {
            flow.modellingNameProblem = made.reply.Message();
        }
    }
}

bool EditorUIProjectScene::DrawFlowCard(const ProjectFlow::Node& node, const glm::vec4& rect)
{
    float x = rect.x;
    float y = rect.y;
    float w = rect.z;
    float h = rect.w;
    bool isInFront = flow.overlay == node.id;
    bool isRinged = node.state != "ready";
    glm::vec4 ring = StateColor(node.state);

    // A ring and a glow of its state's colour round a node that is not
    // ready; a soft shadow under every card.
    if (isRinged)
    {
        BendGUI::DrawDropShadow(x, y, w, h, WithAlpha(ring, 0.18f), 16.0f, 0.0f, Theme::RadiusPanel);
        (node.in.empty() ? flow.drawnRings : flow.gameDrawnRings)[node.id] = node.state;
    }
    else
    {
        BendGUI::DrawDropShadow(x, y, w, h, WithAlpha(Theme::MenuShadow, 0.6f), 14.0f, 5.0f, Theme::RadiusPanel);
    }
    static std::map<std::string, bool> wasHovered;
    bool isHovered = false;
    glm::vec4 border = (wasHovered[node.id] || isInFront) ? glm::vec4(Theme::BorderLight) : glm::vec4(Theme::Border);
    if (isRinged)
    {
        border = WithAlpha(ring, 0.65f);
    }
    bool isClicked = BendGUI::DrawButton(x, y, w, h, Theme::Background, Theme::Background, Theme::RadiusPanel, 1.0f,
                                         border, &isHovered);
    wasHovered[node.id] = isHovered;

    // The title row: the icon, the name, and at the right its state's dot
    // and word.
    float headY = y + Padding + HeadHeight * 0.5f;
    BendGUI::DrawIcon(IconFor(node.id, OwnKind(node.facts)), x + Padding, headY - 7.0f, 14.0f, 14.0f, Theme::TextGray);
    // A failed build's word names its file (M3 a); on the map the body names
    // it, so the title row keeps the short word and the node's name whole.
    std::string headWord = node.id == "build" && node.state == "failed" ? std::string("failed") : node.word;
    // So too the last export's (M4 a), whose version the body shows large.
    if (node.id == "export" && node.facts.value("exports", 0) > 0 && !node.facts.value("exporting", false) &&
        node.state != "failed")
    {
        headWord = node.facts.value("changed", false) ? "changed" : "current";
    }
    float wordWidth = std::min(BendGUI::GetTextWidth(headWord, WordScale), w * 0.55f);
    float wordX = x + w - Padding - wordWidth;
    DrawFlowText(headWord, wordX, headY, WordScale, Theme::TextGray, wordWidth + 0.5f);
    DrawDot(wordX - 10.0f, headY, 7.0f, ring);
    float nameX = x + Padding + 21.0f;
    DrawFlowText(node.name, nameX, headY, NameScale, Theme::TextLightGray, wordX - 18.0f - nameX);

    float bodyX = x + Padding;
    float bodyWidth = w - Padding * 2.0f;
    float bodyY = y + Padding + HeadHeight;
    const nlohmann::json& facts = node.facts;
    bool isActionHovered = false;
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    auto action = [&](const std::string& label, float rightX, float bottomY) -> bool
    {
        float buttonWidth = BendGUI::GetTextWidth(label, FactScale) + 24.0f;
        bool hovered = false;
        bool clicked = BendGUI::DrawButtonWithText(rightX - buttonWidth, bottomY - ActionHeight, buttonWidth,
                                                   ActionHeight, label, Theme::Button, Theme::ButtonHover,
                                                   Theme::TextLightGray, FactScale, Theme::RadiusButtonSmall, 1.0f,
                                                   Theme::Border, &hovered);
        isActionHovered = isActionHovered || hovered;
        return clicked;
    };

    if (!OwnKind(facts).empty())
    {
        // A project's own node (M4 d): where it stands, then its command or
        // what it opens; the command is the project's words, cut to fit
        // without counting as the map's own text shortened.
        std::pair<std::string, std::string> lines = OwnLines(facts);
        DrawFlowText(lines.first, bodyX, bodyY + HeadGap + LineHeight * 0.5f, FactScale,
                     node.state == "failed" ? glm::vec4(Theme::StatusDown) : glm::vec4(Theme::TextLightGray), bodyWidth);
        BendGUI::DrawText(Fitted(lines.second, bodyWidth, FactScale), bodyX,
                          BendGUI::GetCenteredTextBaseline(bodyY + HeadGap + LineHeight * 1.5f, FactScale), FactScale,
                          Theme::TextGray);
    }
    else if (IsModellingFlowNode(node.id) && h < ModellingCardHeight(0) - 1.0f)
    {
        // Laid out its title row alone (D18): its word says it.
    }
    else if (IsModellingFlowNode(node.id))
    {
        // As many of its objects under way as its height was laid out for.
        size_t rowsShown = h > ModellingCardHeight(0) + 1.0f
                               ? std::min(RowsShown, (size_t)((h - ModellingCardHeight(0) - 6.0f + 0.5f) / RowHeight))
                               : 0;
        bool isRead = facts.value("read", false);
        float bigY = bodyY + 6.0f + 15.0f;
        std::string count = isRead ? std::to_string(facts.value("objects", 0)) : "-";
        BendGUI::DrawText(count, bodyX, BendGUI::GetCenteredTextBaseline(bigY, BigScale), BigScale,
                          Theme::TextLightGray);
        float countWidth = BendGUI::GetTextWidth(count, BigScale);
        DrawFlowText(isRead && facts.value("objects", 0) == 1 ? "object" : "objects", bodyX + countWidth + 7.0f, bigY + 3.0f, FactScale, Theme::TextGray,
                     bodyWidth - countWidth - 7.0f);
        float rowY = bodyY + 6.0f + 30.0f + 6.0f;
        const nlohmann::json& underWay = facts.value("underWay", nlohmann::json::array());
        for (size_t index = 0; index < std::min(rowsShown, underWay.size()); index++)
        {
            const nlohmann::json& row = underWay[index];
            std::string state = TextOf(row, "state");
            std::string tag = state == "waiting" ? "waits for you" : state == "failed" ? "failed" : "working";
            float tagWidth = BendGUI::GetTextWidth(tag, WordScale);
            std::string name = TextOf(row, "title").empty() ? TextOf(row, "name") : TextOf(row, "title");
            DrawFlowText(name, bodyX, rowY + 7.0f, FactScale, Theme::TextLightGray, bodyWidth - tagWidth - 10.0f);
            BendGUI::DrawText(tag, bodyX + bodyWidth - tagWidth, BendGUI::GetCenteredTextBaseline(rowY + 7.0f, WordScale),
                              WordScale, StateColor(state));
            // Its steps, a dot each: passed filled, the next in the object's
            // state's colour, a failed one red, the rest rings.
            std::string next = TextOf(row, "next");
            const nlohmann::json& conditions = row.value("conditions", nlohmann::json::array());
            float dotX = bodyX + 3.0f;
            for (size_t step = 0; step < conditions.size(); step++)
            {
                std::string condition = conditions[step].is_string() ? conditions[step].get<std::string>() : "";
                bool isNext = condition != "passed" &&
                              (step == 0 || (conditions[step - 1].is_string() &&
                                             conditions[step - 1].get<std::string>() == "passed"));
                if (condition == "passed")
                {
                    DrawDot(dotX, rowY + 20.0f, 6.0f, WithAlpha(Theme::TextGray, 0.7f));
                }
                else if (condition == "failed" || condition == "rejected")
                {
                    DrawDot(dotX, rowY + 20.0f, 6.0f, Theme::StatusDown);
                }
                else if (isNext)
                {
                    DrawDot(dotX, rowY + 20.0f, 6.0f, StateColor(state));
                }
                else
                {
                    DrawRing(dotX, rowY + 20.0f, 6.0f, WithAlpha(Theme::TextGray, 0.45f));
                }
                dotX += 9.0f;
            }
            rowY += RowHeight;
        }
        std::string line;
        if (!isRead)
        {
            line = TextOf(facts, "problem").empty() ? "reading the pipeline" : TextOf(facts, "problem");
        }
        else
        {
            int others = facts.value("others", 0);
            int placed = facts.value("placed", 0);
            line = underWay.size() > rowsShown
                       ? (rowsShown == 0 ? "" : "and ") + std::to_string(underWay.size() - rowsShown) +
                             (rowsShown == 0 ? " under way, " : " more under way, ") + std::to_string(placed) +
                             " placed"
                   : underWay.empty() ? std::to_string(placed) + " of them placed in the game"
                                      : "and " + std::to_string(others) + " more, " + std::to_string(placed) +
                                            " placed in the game";
        }
        DrawFlowText(line, bodyX, y + h - Padding - LineHeight * 0.5f, FactScale, Theme::TextGray, bodyWidth);
    }
    else if (node.id == "assets")
    {
        // Its first two kinds, then the rest and how large it all is (M4 b):
        // the rest without the size when both do not fit, else how many
        // kinds more.
        std::string first = "counting assets/";
        std::string second;
        if (facts.value("counted", false))
        {
            const nlohmann::json& kinds = facts["kinds"];
            std::string rest;
            for (size_t index = 0; index < kinds.size(); index++)
            {
                std::string& line = index < 2 ? first : rest;
                if (index == 0)
                {
                    line.clear();
                }
                line += (line.empty() ? "" : " \xC2\xB7 ") + KindCounted(kinds[index]);
            }
            std::string size = TextOf(facts, "size");
            if (kinds.empty())
            {
                first = facts.value("folder", false) ? "assets/ is empty" : "no assets/ folder";
                second = "its files are counted here";
            }
            else if (rest.empty())
            {
                second = size + " in all";
            }
            else
            {
                size_t more = kinds.size() - 2;
                for (const std::string& candidate :
                     {rest + " \xC2\xB7 " + size, rest,
                      "and " + std::to_string(more) + (more == 1 ? " kind more" : " kinds more") + " \xC2\xB7 " + size})
                {
                    second = candidate;
                    if (BendGUI::GetTextWidth(candidate, FactScale) <= bodyWidth)
                    {
                        break;
                    }
                }
            }
        }
        DrawFlowText(first, bodyX, bodyY + HeadGap + LineHeight * 0.5f, FactScale, Theme::TextLightGray, bodyWidth);
        DrawFlowText(second, bodyX, bodyY + HeadGap + LineHeight * 1.5f, FactScale, Theme::TextGray, bodyWidth);
    }
    else if (node.id == "codes")
    {
        // Its kinds (D17), then its behaviours and lines, else how large it
        // is; the line shortest first when the long one does not fit.
        std::string first = "counting src/";
        std::string second;
        if (facts.value("counted", false))
        {
            const nlohmann::json& kinds = facts["kinds"];
            first.clear();
            for (const nlohmann::json& kind : kinds)
            {
                first += (first.empty() ? "" : " \xC2\xB7 ") + KindCounted(kind);
            }
            unsigned long long behaviours = facts.value("behaviours", 0ULL);
            unsigned long long lines = facts.value("lines", 0ULL);
            std::string linesText = std::to_string(lines) + (lines == 1 ? " line" : " lines");
            if (kinds.empty())
            {
                first = facts.value("folder", false) ? "src/ is empty" : "no src/ folder";
                second = "its code is counted here";
            }
            else
            {
                std::string behavioursText =
                    std::to_string(behaviours) + (behaviours == 1 ? " behaviour" : " behaviours");
                for (const std::string& candidate :
                     {behavioursText + " \xC2\xB7 " + linesText, linesText + " \xC2\xB7 " + TextOf(facts, "size"),
                      linesText})
                {
                    second = candidate;
                    if (BendGUI::GetTextWidth(candidate, FactScale) <= bodyWidth)
                    {
                        break;
                    }
                }
            }
        }
        DrawFlowText(first, bodyX, bodyY + HeadGap + LineHeight * 0.5f, FactScale, Theme::TextLightGray, bodyWidth);
        DrawFlowText(second, bodyX, bodyY + HeadGap + LineHeight * 1.5f, FactScale, Theme::TextGray, bodyWidth);
    }
    else if (node.id == "architect")
    {
        float sayY = bodyY + HeadGap;
        BendGUI::DrawPanel(bodyX, sayY, bodyWidth, 44.0f, Theme::Button, 8.0f);
        std::string said = TextOf(facts, "lastMessage");
        if (facts.value("writing", false))
        {
            said = node.word;
        }
        if (said.empty())
        {
            said = "No messages yet.";
        }
        // Two lines of it, the second ending in an ellipsis when there is
        // more: a cut meant, not one the layout forced (not counted).
        std::vector<std::string> lines = BendGUI::WrapText(said, bodyWidth - 18.0f, FactScale, BendGUI::TextWrapMode::Wrap);
        for (size_t index = 0; index < std::min<size_t>(2, lines.size()); index++)
        {
            std::string text = lines[index];
            if (index == 1 && lines.size() > 2)
            {
                std::vector<std::string> cut =
                    BendGUI::WrapText(text + "...", bodyWidth - 18.0f, FactScale, BendGUI::TextWrapMode::Ellipsis);
                text = cut.empty() ? std::string() : cut.front();
            }
            float lineY = sayY + 14.0f + (float)index * 15.0f;
            BendGUI::DrawText(text, bodyX + 9.0f, BendGUI::GetCenteredTextBaseline(lineY, FactScale), FactScale,
                              Theme::TextGray);
        }
        // The line to type to it: Enter opens the chat with the words sent
        // (M2 b). Its key, while it is empty and not typed into.
        float askY = sayY + 44.0f + 8.0f;
        flow.architectField = {bodyX, askY, bodyWidth, 26.0f};
        bool isTyping = BendGUI::IsInputActive(flow.architectWords);
        bool isSubmitted = BendGUI::DrawInput(bodyX, askY, bodyWidth, 26.0f, flow.architectWords, Theme::SceneBackground,
                                              Theme::TextLightGray, Theme::RadiusButtonSmall, 1.0f,
                                              isTyping ? glm::vec4(Theme::BorderLight) : glm::vec4(Theme::Border),
                                              "Ask the Architect...", FactScale);
        if (flow.architectWords.empty() && !isTyping)
        {
#ifdef __APPLE__
            std::string chord = "Cmd+L";
#else
            std::string chord = "Ctrl+L";
#endif
            float chordWidth = BendGUI::GetTextWidth(chord, WordScale);
            BendGUI::DrawText(chord, bodyX + bodyWidth - 10.0f - chordWidth,
                              BendGUI::GetCenteredTextBaseline(askY + 13.0f, WordScale), WordScale,
                              WithAlpha(Theme::TextGray, 0.6f));
        }
        isActionHovered = BendGUI::IsPointerOver(bodyX, askY, bodyWidth, 26.0f);
        if (isSubmitted)
        {
            SendFlowArchitectWords();
        }
    }
    else if (node.id == "build")
    {
        std::string failure = TextOf(facts, "failure");
        float lineY = bodyY + HeadGap + LineHeight * 0.5f;
        if (node.state == "failed" && !failure.empty())
        {
            // The file it failed in and its line, then what the compiler said
            // (M3 a); the whole line when it names none. Its place in the
            // project is the node card's.
            std::string file = TextOf(facts, "failedFile");
            if (!file.empty())
            {
                std::string where = file.substr(file.find_last_of('/') + 1) + (facts.value("failedLine", 0) > 0
                                                ? ", line " + std::to_string(facts.value("failedLine", 0))
                                                : std::string());
                BendGUI::DrawText(Fitted(where, bodyWidth, FactScale), bodyX,
                                  BendGUI::GetCenteredTextBaseline(lineY, FactScale), FactScale, Theme::StatusDown);
                BendGUI::DrawText(Fitted(TextOf(facts, "failedSaid"), bodyWidth, FactScale), bodyX,
                                  BendGUI::GetCenteredTextBaseline(lineY + LineHeight, FactScale), FactScale,
                                  Theme::TextGray);
            }
            else
            {
                std::vector<std::string> lines =
                    BendGUI::WrapText(failure, bodyWidth, FactScale, BendGUI::TextWrapMode::Wrap);
                for (size_t index = 0; index < std::min<size_t>(2, lines.size()); index++)
                {
                    std::string text = lines[index] + (index == 1 && lines.size() > 2 ? "..." : "");
                    BendGUI::DrawText(Fitted(text, bodyWidth, FactScale), bodyX,
                                      BendGUI::GetCenteredTextBaseline(lineY + (float)index * LineHeight, FactScale),
                                      FactScale, Theme::StatusDown);
                }
            }
        }
        else
        {
            std::string first = facts.value("trustPending", false) ? "its code waits for your trust"
                              : facts.value("busy", false)        ? node.word
                              : facts.value("moduleLoaded", false) ? "the module is loaded"
                                                                   : "nothing built yet";
            DrawFlowText(first, bodyX, lineY, FactScale, Theme::TextLightGray, bodyWidth);
            DrawFlowText(facts.value("busy", false) ? "the game waits for it" : "the game's code, compiled", bodyX,
                         lineY + LineHeight, FactScale, Theme::TextGray, bodyWidth);
        }
        std::string buildWord;
        float buildFraction = 0.0f;
        if (BuildAtWork(buildWord, buildFraction))
        {
            // Where Build's button stands, the build's bar (D6).
            DrawBuildBar(bodyX, y + h - Padding - ActionHeight * 0.5f - 1.0f, bodyWidth, buildFraction);
        }
        else if (!facts.value("busy", false) && !facts.value("trustPending", false) &&
                 action("Build", x + w - Padding, y + h - Padding))
        {
            registry->Execute("build", nlohmann::json::object(), "map");
        }
    }
    else if (node.id == "game" || node.id == "scene")
    {
        // The game's picture. On the project's map the Game (D16): Scene
        // opens the viewport in the Scene view and Play plays, the card the
        // Game's own map. On the Game's map the Scene: Open opens the
        // viewport as it was left, and Play plays.
        bool isScene = node.id == "scene";
        glm::vec4 picture(bodyX, bodyY + 9.0f, bodyWidth, bodyWidth * 9.0f / 16.0f);
        DrawFlowGamePicture(picture);
        // Over the picture's bottom left: the viewport, and Play or Stop.
        bool isRunning = facts.value("running", false);
        float pillY = picture.y + picture.w - 8.0f;
        std::string openLabel = isScene ? "Open" : "Scene";
        float sceneWidth = BendGUI::GetTextWidth(openLabel, FactScale) + 24.0f;
        bool sceneHovered = false;
        glm::vec4 pillColor = WithAlpha(Theme::Background, 0.82f);
        if (BendGUI::DrawButtonWithText(picture.x + 8.0f, pillY - ActionHeight, sceneWidth, ActionHeight, openLabel,
                                        pillColor, Theme::ButtonHover, Theme::TextLightGray, FactScale,
                                        Theme::RadiusButtonSmall, 1.0f, Theme::BorderLight, &sceneHovered))
        {
            registry->Execute("open_node", {{"node", "scene"}}, "map");
            if (!isScene)
            {
                registry->Execute("set_view", {{"view", "scene"}}, "map");
            }
        }
        std::string runLabel = isRunning ? "Stop" : "Play";
        float runWidth = BendGUI::GetTextWidth(runLabel, FactScale) + 24.0f;
        bool runHovered = false;
        if (BendGUI::DrawButtonWithText(picture.x + 8.0f + sceneWidth + 6.0f, pillY - ActionHeight, runWidth,
                                        ActionHeight, runLabel, pillColor, Theme::ButtonHover, Theme::TextLightGray,
                                        FactScale, Theme::RadiusButtonSmall, 1.0f, Theme::BorderLight, &runHovered))
        {
            // Play opens the viewport (D9); Stop leaves the map where it is.
            registry->Execute(isRunning ? "stop" : "play", nlohmann::json::object(), "map");
        }
        isActionHovered = sceneHovered || runHovered;
        // Under it, the run (M4 c): this one so far, or the last that ended,
        // its length and frame rate; else where it opens. The Game's card
        // says first what waits, failed or works inside it: Build's word in
        // its state's colour (D16).
        std::string view = TextOf(facts, "view") == "scene" ? "the Scene view" : "the Game view";
        std::string line = "opens in " + view;
        glm::vec4 lineColor = Theme::TextGray;
        auto rate = [](const nlohmann::json& run)
        { return std::to_string((int)std::lround(run.value("fps", 0.0))) + " fps"; };
        if (isRunning && facts.contains("run"))
        {
            const nlohmann::json& run = facts["run"];
            line = facts.value("paused", false) ? "held at " + TextOf(run, "length")
                                                : "playing " + TextOf(run, "length") + ", " + rate(run);
        }
        else if (facts.contains("lastRun"))
        {
            line = "the last run " + TextOf(facts["lastRun"], "length") + ", " + rate(facts["lastRun"]);
        }
        if (!isScene && TextOf(facts, "stateOf") == "build" && facts.contains("build"))
        {
            std::string buildState = TextOf(facts["build"], "state");
            line = "Build: " + TextOf(facts["build"], "word");
            lineColor = buildState == "working" ? glm::vec4(Theme::TextGray) : StateColor(buildState);
        }
        DrawFlowText(line, bodyX, y + h - Padding - LineHeight * 0.5f, FactScale, lineColor, bodyWidth);
    }
    else if (node.id == "export")
    {
        // The last export (M4 a): its version large, its platform and kind
        // beside it, then how long ago and how large, or what changed since.
        const nlohmann::json& history = facts.contains("history") ? facts["history"] : nlohmann::json::array();
        bool hasExport = history.is_array() && !history.empty();
        float bigY = bodyY + 6.0f + 15.0f;
        std::string big = hasExport ? TextOf(history[0], "label") : "-";
        BendGUI::DrawText(big, bodyX, BendGUI::GetCenteredTextBaseline(bigY, BigScale), BigScale, Theme::TextLightGray);
        float bigWidth = BendGUI::GetTextWidth(big, BigScale);
        DrawFlowText(hasExport ? TextOf(history[0], "kind") : "not exported yet", bodyX + bigWidth + 7.0f, bigY + 3.0f,
                     FactScale, Theme::TextGray, bodyWidth - bigWidth - 7.0f);
        std::string line = hasExport ? TextOf(history[0], "ago") + " \xC2\xB7 " + TextOf(history[0], "size")
                                     : "the game, to hand out";
        if (facts.value("changed", false))
        {
            line = "changed since: " + TextOf(facts, "changedFile");
        }
        if (facts.contains("last"))
        {
            const nlohmann::json& last = facts["last"];
            if (!last.value("over", true))
            {
                line = "exporting";
            }
            else if (!last.value("succeeded", false))
            {
                line = last.value("cancelled", false) ? "the last export was stopped" : "the last export failed";
            }
        }
        if (facts.value("exporting", false))
        {
            line = node.word;
        }
        DrawFlowText(line, bodyX, bodyY + 6.0f + 30.0f + LineHeight * 0.5f, FactScale, Theme::TextGray, bodyWidth);
        // Straight to today's popup; the card's click opens its own card.
        if (!facts.value("exporting", false) && action("Export", x + w - Padding, y + h - Padding))
        {
            registry->Execute("show_export_popup", nlohmann::json::object(), "map");
        }
    }
    return isClicked && !isActionHovered;
}

void EditorUIProjectScene::DrawFlowGamePicture(const glm::vec4& rect)
{
    GameHost* gameHost = Contexts::Get<GameHost>();
    IGame* game = gameHost->ActiveGame();
    bool isUnbuilt = game == nullptr || dynamic_cast<UnbuiltGame*>(game) != nullptr;
    const float radius = 8.0f;
    BendGUI::DrawPanel(rect.x, rect.y, rect.z, rect.w, Theme::SceneBackground, radius);
    static IGame* picturedGame = nullptr;
    if (!isUnbuilt)
    {
        double every = gameHost->IsRunning() ? ProjectFlow::PictureEveryPlaying : ProjectFlow::PictureEveryStopped;
        double age = std::chrono::duration<double>(std::chrono::steady_clock::now() - flow.pictureTakenAt).count();
        bool isResized = std::abs(flow.pictureRectSize.x - rect.z) > 1.0f || std::abs(flow.pictureRectSize.y - rect.w) > 1.0f;
        if (flow.pictureTexture == 0 || flow.isPictureWanted || picturedGame != game || age >= every || isResized)
        {
            TakeFlowGamePicture(rect);
            picturedGame = game;
            flow.pictureRectSize = glm::vec2(rect.z, rect.w);
        }
    }
    if (flow.pictureTexture != 0 && !isUnbuilt)
    {
        BendGUI::BeginRoundedClip(rect.x, rect.y, rect.z, rect.w, BendGUI::Corner(radius));
        BendGUI::DrawImage(flow.pictureTexture, rect.x, rect.y, rect.z, rect.w);
        BendGUI::EndRoundedClip();
    }
    // A build at its work over the picture (parallel-project-builds.md D6):
    // the picture dimmed, the build's word and its bar in the middle, as the
    // popup had them, and no notice under them.
    std::string buildWord;
    float buildFraction = 0.0f;
    bool isBuilding = BuildAtWork(buildWord, buildFraction);
    if (!isBuilding && (flow.pictureTexture == 0 || isUnbuilt))
    {
        std::string notice = isUnbuilt ? "not built yet" : "no picture yet";
        float noticeWidth = BendGUI::GetTextWidth(notice, FactScale);
        BendGUI::DrawText(notice, rect.x + (rect.z - noticeWidth) * 0.5f,
                          BendGUI::GetCenteredTextBaseline(rect.y + rect.w * 0.5f, FactScale), FactScale,
                          WithAlpha(Theme::TextGray, 0.7f));
    }
    if (isBuilding)
    {
        BendGUI::DrawPanel(rect.x, rect.y, rect.z, rect.w, WithAlpha(Theme::Background, 0.78f), radius);
        float wordWidth = BendGUI::GetTextWidth(buildWord, FactScale);
        float middleY = rect.y + rect.w * 0.5f;
        BendGUI::DrawText(buildWord, rect.x + (rect.z - wordWidth) * 0.5f,
                          BendGUI::GetCenteredTextBaseline(middleY - 8.0f, FactScale), FactScale, Theme::TextLightGray);
        float barWidth = std::round(rect.z * 0.6f);
        DrawBuildBar(rect.x + std::round((rect.z - barWidth) * 0.5f), middleY + 6.0f, barWidth, buildFraction);
    }
    BendGUI::DrawPanel(rect.x, rect.y, rect.z, rect.w, glm::vec4(0.0f), radius, 1.0f, Theme::Border);
}

void EditorUIProjectScene::TakeFlowGamePicture(const glm::vec4& rect)
{
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    GameHost* gameHost = Contexts::Get<GameHost>();
    WindowService* windowService = Contexts::Get<WindowService>();
    int framebufferWidth = 0;
    int framebufferHeight = 0;
    int windowWidth = 0;
    int windowHeight = 0;
    windowService->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
    windowService->GetBridge()->GetWindowSize(&windowWidth, &windowHeight);
    if (framebufferWidth <= 0 || framebufferHeight <= 0 || windowWidth <= 0 || windowHeight <= 0)
    {
        return;
    }
    // The game drawn into the card, as DrawGamePanel draws it into the view,
    // then read back: the window's own picture is the texture's from the
    // next frame on.
    float scaleX = (float)framebufferWidth / (float)windowWidth;
    float scaleY = (float)framebufferHeight / (float)windowHeight;
    GameViewport viewport;
    viewport.framebufferX = (int)std::lround(rect.x * scaleX);
    viewport.framebufferWidth = (int)std::lround(rect.z * scaleX);
    viewport.framebufferHeight = (int)std::lround(rect.w * scaleY);
    viewport.framebufferY = (int)std::lround(framebufferHeight - (rect.y + rect.w) * scaleY);
    viewport.panelX = rect.x;
    viewport.panelY = rect.y;
    viewport.panelWidth = rect.z;
    viewport.panelHeight = rect.w;
    // Where the game was presented: the framebuffer bound for drawing then,
    // which is the window's or its tab's.
    GLint presentedFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    gameHost->RenderActiveGame(viewport, Theme::SceneBackground);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &presentedFramebuffer);
    GLint samples = 0;
    glGetIntegerv(GL_SAMPLES, &samples);

    // Copied out on the GPU, rows turned top down as BendGUI draws an
    // image: nothing waits for the game's frame to finish, as a read back
    // to memory would (a frame and more, measured).
    int width = viewport.framebufferWidth;
    int height = viewport.framebufferHeight;
    if (width <= 0 || height <= 0)
    {
        return;
    }
    auto ensureTarget = [width, height](unsigned int& texture, unsigned int& framebuffer, bool isSized)
    {
        GLuint textureName = texture;
        if (textureName == 0)
        {
            glGenTextures(1, &textureName);
        }
        glBindTexture(GL_TEXTURE_2D, textureName);
        if (!isSized || texture == 0)
        {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        GLuint framebufferName = framebuffer;
        if (framebufferName == 0)
        {
            glGenFramebuffers(1, &framebufferName);
        }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebufferName);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textureName, 0);
        texture = textureName;
        framebuffer = framebufferName;
    };
    bool isSized = flow.pictureTexture != 0 && flow.pictureWidth == width && flow.pictureHeight == height;
    int x = viewport.framebufferX;
    int y = viewport.framebufferY;
    GLint source = presentedFramebuffer;
    if (samples > 0)
    {
        // A multisampled picture is resolved at its own size before it can
        // be turned over.
        ensureTarget(flow.resolveTexture, flow.resolveFramebuffer, isSized);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, presentedFramebuffer);
        glBlitFramebuffer(x, y, x + width, y + height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        source = flow.resolveFramebuffer;
        x = 0;
        y = 0;
    }
    ensureTarget(flow.pictureTexture, flow.pictureFramebuffer, isSized);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
    glBlitFramebuffer(x, y, x + width, y + height, 0, height, width, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, readFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, presentedFramebuffer);
    flow.pictureWidth = width;
    flow.pictureHeight = height;
    flow.pictureTakes++;
    flow.pictureTakenAt = std::chrono::steady_clock::now();
    flow.isPictureWanted = false;
    flow.pictureMilliseconds = std::chrono::duration<double, std::milli>(flow.pictureTakenAt - started).count();
}

namespace
{
    // The flow's mark, 14 points square: three nodes, two above one, and the
    // edges joining them, drawn as the mockup's (project-flow-mockup).
    void DrawFlowGlyph(float x, float y, const glm::vec4& color)
    {
        const float stroke = 1.2f;
        BendGUI::DrawPanel(x + 1.0f, y + 2.0f, 4.0f, 3.4f, glm::vec4(0.0f), 1.0f, stroke, color);
        BendGUI::DrawPanel(x + 9.0f, y + 2.0f, 4.0f, 3.4f, glm::vec4(0.0f), 1.0f, stroke, color);
        BendGUI::DrawPanel(x + 5.0f, y + 8.6f, 4.0f, 3.4f, glm::vec4(0.0f), 1.0f, stroke, color);
        auto line = [&](float x0, float y0, float x1, float y1)
        {
            glm::vec2 start(x + x0, y + y0);
            glm::vec2 end(x + x1, y + y1);
            BendGUI::DrawCurve(start, start, end, end, stroke, color);
        };
        line(3.0f, 5.4f, 3.0f, 7.4f);
        line(3.0f, 7.4f, 11.0f, 7.4f);
        line(11.0f, 7.4f, 11.0f, 5.4f);
        line(7.0f, 7.4f, 7.0f, 8.6f);
    }

}

float EditorUIProjectScene::DrawMapBarCrumb(float startX, float buttonY, float buttonHeight, float maxRight)
{
    const float scale = kTopBarTextScale;
    const float padding = 8.0f;
    const float glyphSize = 14.0f;
    const float glyphGap = 6.0f;
    float centreY = buttonY + buttonHeight * 0.5f;
    std::string title;
    {
        ProjectService* projectService = Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService->projectMutex);
        title = projectService->activeProjectTitle;
    }
    if (title.empty())
    {
        title = "Project";
    }
    float titleRoom = std::max(maxRight - startX - padding * 2.0f - glyphSize - glyphGap, 48.0f);
    std::string shownTitle = Fitted(title, titleRoom, scale);
    flow.barName = title;
    DrawFlowGlyph(startX + padding, centreY - glyphSize * 0.5f, Theme::TextLightGray);
    float textX = startX + padding + glyphSize + glyphGap;
    BendGUI::DrawText(shownTitle, textX, BendGUI::GetCenteredTextBaseline(centreY, scale), scale,
                      Theme::TextLightGray);
    return textX + BendGUI::GetTextWidth(shownTitle, scale) + padding;
}

float EditorUIProjectScene::DrawFlowBarCrumb(float startX, float buttonY, float buttonHeight, float maxRight)
{
    const float scale = kTopBarTextScale;
    const float padding = 8.0f;
    const float glyphSize = 14.0f;
    const float glyphGap = 6.0f;
    float centreY = buttonY + buttonHeight * 0.5f;
    float baseline = BendGUI::GetCenteredTextBaseline(centreY, scale);

    std::string title;
    {
        ProjectService* projectService = Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService->projectMutex);
        title = projectService->activeProjectTitle;
    }
    if (title.empty())
    {
        title = "Project";
    }
    bool isModelling = flow.workspace == "modelling";
    // The Modelling node shown by its own name (D18).
    std::string name = isModelling ? "Modelling" : "Game";
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (isModelling && node.id == ModellingFlowNode() && !node.name.empty())
        {
            name = node.name;
        }
    }
    // In the Game's viewport its name is the way back to its own map (D16).
    bool isGameViewport = !isModelling && !IsGameMapDrawn();
    // The chosen object by its title, as the panel names it, its id until
    // its detail is read.
    std::string object = isModelling ? modelling.chosenObject : std::string();
    std::string objectTitle = TextOf(modelling.detail, "title");
    if (!object.empty() && !objectTitle.empty())
    {
        object = objectTitle;
    }
    // A part's set between them, a click on it choosing the set (M5 d).
    std::string setName;
    std::string setTitle;
    if (!object.empty() && TextOf(modelling.detail, "name") == modelling.chosenObject)
    {
        setName = TextOf(modelling.detail, "parent");
        setTitle = setName;
        for (const nlohmann::json& row : modelling.objects)
        {
            if (TextOf(row, "name") == setName && !TextOf(row, "title").empty())
            {
                setTitle = TextOf(row, "title");
            }
        }
    }
    // The object's build graph shown (combined-modelling.md G10): the object
    // is the way back to its steps' map, the build step after it the way back
    // to that step's card, and the graph is where the path ends.
    bool isGraph = isModelling && modelling.isGraphShown && !object.empty();
    flow.barName = name + (setTitle.empty() ? std::string() : " / " + setTitle) +
                   (object.empty() ? std::string() : " / " + object) + (isGraph ? " / build / graph" : "");
    flow.barButtons.erase("object");
    flow.barButtons.erase("step");
    flow.barButtons.erase("set");
    flow.barButtons.erase("modelling");
    flow.barButtons.erase("game");

    // The way back first, its title given what the name leaves, at least a
    // few characters' worth: the name is never cut, the object last.
    const std::string slash = "/";
    float slashWidth = BendGUI::GetTextWidth(slash, scale);
    float nameWidth = BendGUI::GetTextWidth(name, scale);
    float fixedWidth = padding + glyphSize + glyphGap + padding + 4.0f + slashWidth + padding + nameWidth + padding;
    float titleRoom = std::clamp(maxRight - startX - fixedWidth, 48.0f, 280.0f);
    std::string shownTitle = Fitted(title, titleRoom, scale);
    float backWidth = padding + glyphSize + glyphGap + BendGUI::GetTextWidth(shownTitle, scale) + padding;

    bool isHovered = false;
    bool isClicked = BendGUI::DrawButton(startX, buttonY, backWidth, buttonHeight, Theme::Background, Theme::Button,
                                         Theme::RadiusButton, 0.0f, Theme::Border, &isHovered);
    glm::vec4 backColor = isHovered ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray);
    DrawFlowGlyph(startX + padding, centreY - glyphSize * 0.5f, backColor);
    BendGUI::DrawText(shownTitle, startX + padding + glyphSize + glyphGap, baseline, scale, backColor);
    flow.barButtons["map"] = {startX, buttonY, backWidth, buttonHeight};
    isFlowBarHovered = isFlowBarHovered || isHovered;

    float x = startX + backWidth + 4.0f;
    glm::vec4 slashColor = WithAlpha(Theme::TextGray, 0.6f);
    BendGUI::DrawText(slash, x, baseline, scale, slashColor);
    x += slashWidth + padding;
    // An object chosen, Modelling is the way back to the objects' map
    // (project-flow.md M6 a).
    bool isModellingClicked = false;
    bool isGameClicked = false;
    if (isGameViewport)
    {
        bool isNameHovered = false;
        isGameClicked = BendGUI::DrawButton(x - padding * 0.5f, buttonY, nameWidth + padding, buttonHeight,
                                            Theme::Background, Theme::Button, Theme::RadiusButton, 0.0f, Theme::Border,
                                            &isNameHovered);
        BendGUI::DrawText(name, x, baseline, scale,
                          isNameHovered ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray));
        flow.barButtons["game"] = {x - padding * 0.5f, buttonY, nameWidth + padding, buttonHeight};
        isFlowBarHovered = isFlowBarHovered || isNameHovered;
    }
    else if (isModelling && !modelling.chosenObject.empty())
    {
        bool isNameHovered = false;
        isModellingClicked = BendGUI::DrawButton(x - padding * 0.5f, buttonY, nameWidth + padding, buttonHeight,
                                                 Theme::Background, Theme::Button, Theme::RadiusButton, 0.0f,
                                                 Theme::Border, &isNameHovered);
        BendGUI::DrawText(name, x, baseline, scale,
                          isNameHovered ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray));
        flow.barButtons["modelling"] = {x - padding * 0.5f, buttonY, nameWidth + padding, buttonHeight};
        isFlowBarHovered = isFlowBarHovered || isNameHovered;
    }
    else
    {
        BendGUI::DrawText(name, x, baseline, scale, Theme::TextLightGray);
    }
    x += nameWidth;
    bool isSetClicked = false;
    if (!setTitle.empty())
    {
        float setX = x + padding + slashWidth + padding * 0.5f;
        std::string shownSet = Fitted(setTitle, std::max((maxRight - setX) * 0.45f, 40.0f), scale);
        float setWidth = BendGUI::GetTextWidth(shownSet, scale) + padding;
        bool isSetHovered = false;
        BendGUI::DrawText(slash, x + padding, baseline, scale, slashColor);
        isSetClicked = BendGUI::DrawButton(setX, buttonY, setWidth, buttonHeight, Theme::Background, Theme::Button,
                                           Theme::RadiusButton, 0.0f, Theme::Border, &isSetHovered);
        BendGUI::DrawText(shownSet, setX + padding * 0.5f, baseline, scale,
                          isSetHovered ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray));
        flow.barButtons["set"] = {setX, buttonY, setWidth, buttonHeight};
        isFlowBarHovered = isFlowBarHovered || isSetHovered;
        x = setX + setWidth - padding * 0.5f;
    }
    bool isObjectClicked = false;
    bool isStepClicked = false;
    if (!object.empty())
    {
        float objectX = x + padding + slashWidth + padding;
        // The graph's two after it: the build step, in the word of its
        // state, and the graph. The object's title is cut before they are.
        const std::string graphSaid = "graph";
        std::string stepSaid;
        bool isStepDown = false;
        float afterWidth = 0.0f;
        if (isGraph)
        {
            std::string stepWord = "...";
            for (const nlohmann::json& step : modelling.detail.value("steps", nlohmann::json::array()))
            {
                if (TextOf(step, "step") == "build")
                {
                    std::string condition = TextOf(step, "condition");
                    isStepDown = condition == "failed" || condition == "rejected";
                    stepWord = condition == "rejected" ? "to mend" : condition;
                }
            }
            stepSaid = "build: " + stepWord;
            afterWidth = (padding + slashWidth + padding) * 2.0f + BendGUI::GetTextWidth(stepSaid, scale) +
                         BendGUI::GetTextWidth(graphSaid, scale);
        }
        std::string shownObject = Fitted(object, maxRight - objectX - afterWidth, scale);
        if (!shownObject.empty())
        {
            float objectWidth = BendGUI::GetTextWidth(shownObject, scale);
            BendGUI::DrawText(slash, x + padding, baseline, scale, slashColor);
            if (isGraph)
            {
                bool isObjectHovered = false;
                isObjectClicked = BendGUI::DrawButton(objectX - padding * 0.5f, buttonY, objectWidth + padding, buttonHeight,
                                                      Theme::Background, Theme::Button, Theme::RadiusButton, 0.0f,
                                                      Theme::Border, &isObjectHovered);
                BendGUI::DrawText(shownObject, objectX, baseline, scale,
                                  isObjectHovered ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray));
                flow.barButtons["object"] = {objectX - padding * 0.5f, buttonY, objectWidth + padding, buttonHeight};
                isFlowBarHovered = isFlowBarHovered || isObjectHovered;
                x = objectX + objectWidth;

                float stepX = x + padding + slashWidth + padding;
                float stepWidth = BendGUI::GetTextWidth(stepSaid, scale);
                bool isStepHovered = false;
                BendGUI::DrawText(slash, x + padding, baseline, scale, slashColor);
                isStepClicked = BendGUI::DrawButton(stepX - padding * 0.5f, buttonY, stepWidth + padding, buttonHeight,
                                                    Theme::Background, Theme::Button, Theme::RadiusButton, 0.0f,
                                                    Theme::Border, &isStepHovered);
                glm::vec4 stepColor = isStepHovered ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray);
                BendGUI::DrawText(stepSaid, stepX, baseline, scale, isStepDown ? glm::vec4(Theme::StatusDown) : stepColor);
                flow.barButtons["step"] = {stepX - padding * 0.5f, buttonY, stepWidth + padding, buttonHeight};
                isFlowBarHovered = isFlowBarHovered || isStepHovered;
                x = stepX + stepWidth;

                float graphX = x + padding + slashWidth + padding;
                BendGUI::DrawText(slash, x + padding, baseline, scale, slashColor);
                BendGUI::DrawText(graphSaid, graphX, baseline, scale, Theme::TextLightGray);
                x = graphX + BendGUI::GetTextWidth(graphSaid, scale);
            }
            else
            {
                BendGUI::DrawText(shownObject, objectX, baseline, scale, Theme::TextLightGray);
                x = objectX + objectWidth;
            }
        }
    }

    if (isClicked)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_flow", nlohmann::json::object(), "button");
    }
    if (isSetClicked)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"object", setName}}, "button");
    }
    if (isModellingClicked)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"object", ""}}, "button");
    }
    if (isGameClicked)
    {
        Contexts::Get<CommandRegistry>()->Execute("open_node", {{"node", "game"}}, "button");
    }
    if (isObjectClicked)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"graph", false}}, "button");
    }
    if (isStepClicked)
    {
        Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", {{"graph", false}, {"step", "build"}},
                                                  "button");
    }
    return x;
}

void EditorUIProjectScene::SendFlowArchitectWords()
{
    std::string words = flow.architectWords;
    words.erase(0, words.find_first_not_of(" \t\r\n"));
    words.erase(words.find_last_not_of(" \t\r\n") + 1);
    // The chat opens either way: on the words sent, or on the turn running
    // that keeps them waiting in the field.
    OpenFlowNode("architect");
    if (words.empty() || Contexts::Get<AIService>()->isAIGenerating.load())
    {
        return;
    }
    SendChatPrompt(words);
    flow.architectWords.clear();
}

namespace
{
    const float NodeCardWidth = 300.0f;
    // As narrow as a card goes to find a side where it covers no other.
    const float NarrowNodeCardWidth = 240.0f;
    const float NodeCardGap = 12.0f;
    const float WindowEdge = 16.0f;

    void DrawProgress(float x, float y, float width, float fraction)
    {
        BendGUI::DrawPanel(x, y, width, 4.0f, WithAlpha(Theme::TextGray, 0.18f), 2.0f);
        float filled = std::clamp(fraction, 0.0f, 1.0f) * width;
        if (filled > 0.5f)
        {
            BendGUI::DrawPanel(x, y, std::max(filled, 4.0f), 4.0f, Theme::AppSign, 2.0f);
        }
    }
}

void EditorUIProjectScene::DrawFlowNodeCard(int win_w, int win_h)
{
    flow.cardRect = glm::vec4(0.0f);
    flow.cardAction = glm::vec4(0.0f);
    flow.cardActionLabel.clear();
    const ProjectFlow::Node* found = nullptr;
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (node.id == flow.card)
        {
            found = &node;
        }
    }
    if (found == nullptr)
    {
        return;
    }
    const ProjectFlow::Node& node = *found;
    const nlohmann::json& facts = node.facts;
    float width = (float)win_w;
    float height = (float)win_h;
    float w = std::min(NodeCardWidth, width - WindowEdge * 2.0f);

    // What it holds, laid out first: the card is as tall as that.
    std::vector<std::string> lastLines;
    for (const nlohmann::json& line : facts.value("lastLines", nlohmann::json::array()))
    {
        if (line.is_string())
        {
            lastLines.push_back(line.get<std::string>());
        }
    }
    float body = 0.0f;
    if (node.id == "build")
    {
        body = LineHeight * 2.0f + (facts.contains("needed") ? 14.0f : 0.0f) +
               (lastLines.empty() ? 0.0f : 10.0f + 12.0f + (float)lastLines.size() * 15.0f);
    }
    else if (node.id == "export")
    {
        // Its state's line, then the last exports, a line each (M4 a).
        size_t pastRows = facts.contains("history") ? std::max<size_t>(1, facts["history"].size()) : 1;
        body = 30.0f + LineHeight * (1.0f + (float)pastRows) + 4.0f + (facts.value("exporting", false) ? 14.0f : 0.0f);
    }
    else if (node.id == "codes")
    {
        // Its kinds, a line each, then its behaviours and the file written
        // last (D17).
        size_t kindRows = facts.contains("kinds") ? std::max<size_t>(1, facts["kinds"].size()) : 1;
        body = 30.0f + 4.0f + LineHeight * (float)(kindRows + 2);
    }
    else if (!OwnKind(facts).empty())
    {
        // Two lines, then a run's last lines in a well (M4 d).
        size_t shown = facts.contains("last") ? facts["last"].value("lines", nlohmann::json::array()).size() : 0;
        body = LineHeight * 2.0f + (shown == 0 ? 0.0f : 10.0f + 12.0f + (float)shown * 15.0f);
    }
    else
    {
        // Its kinds, a line each, then what the modelling pipeline placed (M4 b).
        size_t kindRows = facts.contains("kinds") ? std::max<size_t>(1, facts["kinds"].size()) : 1;
        body = 30.0f + 4.0f + LineHeight * (float)(kindRows + 1);
    }
    float h = Padding + HeadHeight + HeadGap + body + 12.0f + ActionHeight + Padding;

    // Where: beside its card on the map, on the first side of right, below,
    // left and above where it covers no other card (else the side where it
    // covers least); under the bar's middle in a workspace. Inside the
    // window either way.
    float topLimit = BarBottom() + 8.0f;
    if (IsGameMapDrawn())
    {
        topLimit = std::max(topLimit, flow.gameMapHeadingBottom);
    }
    auto keptInside = [&](float left, float top, float across)
    {
        return glm::vec4(std::clamp(left, WindowEdge, std::max(WindowEdge, width - WindowEdge - across)),
                         std::clamp(top, topLimit, std::max(topLimit, height - WindowEdge - h)), across, h);
    };
    glm::vec4 anchor(width * 0.5f, BarBottom(), 0.0f, 0.0f);
    glm::vec4 placed(0.0f);
    const std::map<std::string, glm::vec4>* shownCards = ShownFlowCards();
    if (shownCards != nullptr && shownCards->count(node.id) > 0)
    {
        anchor = shownCards->at(node.id);
        // Each side at the card's width, then narrower.
        std::vector<glm::vec4> sides;
        for (float across : {w, std::min(w, NarrowNodeCardWidth)})
        {
            sides.push_back(keptInside(anchor.x + anchor.z + NodeCardGap, anchor.y, across));
            sides.push_back(keptInside(anchor.x, anchor.y + anchor.w + NodeCardGap, across));
            sides.push_back(keptInside(anchor.x - NodeCardGap - across, anchor.y, across));
            sides.push_back(keptInside(anchor.x, anchor.y - NodeCardGap - h, across));
        }
        float leastCovered = -1.0f;
        for (const glm::vec4& side : sides)
        {
            // What it covers of the cards, its own node's counted as well:
            // a side the window pushed it back over is no side.
            float covered = 0.0f;
            for (const auto& [id, rect] : *shownCards)
            {
                float across = std::min(side.x + side.z, rect.x + rect.z) - std::max(side.x, rect.x);
                float down = std::min(side.y + side.w, rect.y + rect.w) - std::max(side.y, rect.y);
                covered += std::max(across, 0.0f) * std::max(down, 0.0f);
            }
            if (leastCovered < 0.0f || covered < leastCovered)
            {
                leastCovered = covered;
                placed = side;
            }
        }
    }
    else
    {
        placed = keptInside(anchor.x + anchor.z * 0.5f - w * 0.5f, anchor.y + anchor.w + 10.0f, w);
    }
    float x = placed.x;
    float y = placed.y;
    w = placed.z;
    float bodyWidth = w - Padding * 2.0f;
    flow.cardRect = {x, y, w, h};

    BendGUI::BeginLayer("editor.flow-card");
    BendGUI::OccupyRect(x, y, w, h);

    // Escape, or a press anywhere else in the window that nothing above has,
    // closes it; a press on its node is the node's, which closes it itself.
    const int escapeKey = 256;
    bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    bool pressedEscape = isEscapeDown && !flow.wasEscapeDown && !BendGUI::IsAnyInputActive();
    flow.wasEscapeDown = isEscapeDown;
    bool isPressedOutside = BendGUI::WasLeftMousePressed() && !BendGUI::IsPointerOver(x, y, w, h) &&
                            !BendGUI::IsPointerOver(anchor.x, anchor.y, anchor.z, anchor.w) &&
                            BendGUI::IsPointerOver(0.0f, 0.0f, width, height);

    BendGUI::DrawDropShadow(x, y, w, h, Theme::MenuShadow, 18.0f, 6.0f, Theme::RadiusPanel);
    BendGUI::DrawPanel(x, y, w, h, Theme::Background, Theme::RadiusPanel, 1.0f, Theme::BorderLight);

    // The title row, as the node's card has it.
    float headY = y + Padding + HeadHeight * 0.5f;
    BendGUI::DrawIcon(IconFor(node.id, OwnKind(node.facts)), x + Padding, headY - 7.0f, 14.0f, 14.0f, Theme::TextGray);
    float wordWidth = std::min(BendGUI::GetTextWidth(node.word, WordScale), w * 0.55f);
    float wordX = x + w - Padding - wordWidth;
    DrawFlowText(node.word, wordX, headY, WordScale, Theme::TextGray, wordWidth + 0.5f);
    DrawDot(wordX - 10.0f, headY, 7.0f, StateColor(node.state));
    float nameX = x + Padding + 21.0f;
    DrawFlowText(node.name, nameX, headY, NameScale, Theme::TextLightGray, wordX - 18.0f - nameX);

    float bodyX = x + Padding;
    float lineY = y + Padding + HeadHeight + HeadGap;
    std::string label;
    std::string command;
    nlohmann::json arguments = nlohmann::json::object();
    if (node.id == "build")
    {
        bool isBusy = facts.value("busy", false);
        bool isTrustPending = facts.value("trustPending", false);
        std::string module = TextOf(facts, "module");
        std::string loaded = facts.value("moduleLoaded", false) ? "loaded" : "not loaded";
        DrawFlowText("module " + (module.empty() ? std::string("-") : module) + ", " + loaded, bodyX,
                     lineY + LineHeight * 0.5f, FactScale, Theme::TextLightGray, bodyWidth);
        std::string failedWhere = TextOf(facts, "failedFile").empty()
                                      ? TextOf(facts, "failure")
                                      : "failed in " + TextOf(facts, "failedFile") +
                                            (facts.value("failedLine", 0) > 0
                                                 ? ", line " + std::to_string(facts.value("failedLine", 0))
                                                 : std::string());
        std::string state = isTrustPending          ? "its code waits for your trust"
                          : isBusy                  ? node.word
                          : !TextOf(facts, "failure").empty() ? failedWhere
                          : facts.value("declined", false)    ? "its code was declined"
                          : facts.value("moduleLoaded", false) ? "built, nothing to report"
                                                               : "nothing built yet";
        DrawFlowText(state, bodyX, lineY + LineHeight * 1.5f, FactScale,
                     node.state == "failed" ? glm::vec4(Theme::StatusDown) : glm::vec4(Theme::TextGray), bodyWidth);
        lineY += LineHeight * 2.0f;
        if (facts.contains("needed"))
        {
            size_t needed = facts.value("needed", (size_t)0);
            size_t compiled = facts.value("compiled", (size_t)0);
            DrawProgress(bodyX, lineY + 6.0f, bodyWidth, needed == 0 ? 1.0f : (float)compiled / (float)needed);
            lineY += 14.0f;
        }
        if (!lastLines.empty())
        {
            // The failure's last lines, in a well of their own.
            float wellHeight = 12.0f + (float)lastLines.size() * 15.0f;
            BendGUI::DrawPanel(bodyX, lineY + 10.0f, bodyWidth, wellHeight, Theme::SceneBackground, 8.0f);
            for (size_t index = 0; index < lastLines.size(); index++)
            {
                DrawFlowText(lastLines[index], bodyX + 8.0f, lineY + 10.0f + 6.0f + 7.5f + (float)index * 15.0f,
                             SmallScale, Theme::TextGray, bodyWidth - 16.0f);
            }
        }
        label = isTrustPending ? "Trust and build" : isBusy ? "Stop" : "Build";
        command = isTrustPending ? "trust_code" : isBusy ? "stop_build" : "build";
    }
    else if (node.id == "export")
    {
        const nlohmann::json& history = facts.contains("history") ? facts["history"] : nlohmann::json::array();
        bool hasExport = history.is_array() && !history.empty();
        std::string big = hasExport ? TextOf(history[0], "label") : "-";
        float bigY = lineY + 15.0f;
        BendGUI::DrawText(big, bodyX, BendGUI::GetCenteredTextBaseline(bigY, BigScale), BigScale, Theme::TextLightGray);
        float bigWidth = BendGUI::GetTextWidth(big, BigScale);
        DrawFlowText(hasExport ? TextOf(history[0], "kind") : "not exported yet", bodyX + bigWidth + 7.0f,
                     bigY + 3.0f, FactScale, Theme::TextGray, bodyWidth - bigWidth - 7.0f);
        lineY += 30.0f;
        bool isExporting = facts.value("exporting", false);
        // Its state: what changed since the last export, or that it is
        // current; a failure or a running export over either.
        std::string first = !hasExport                       ? "Export opens its settings"
                          : facts.value("changed", false)   ? "changed since: " + TextOf(facts, "changedFile")
                                                            : "nothing changed since";
        glm::vec4 firstColor = Theme::TextLightGray;
        if (facts.contains("last"))
        {
            const nlohmann::json& last = facts["last"];
            if (last.value("cancelled", false))
            {
                first = "the last export was stopped";
            }
            else if (last.value("over", true) && !last.value("succeeded", false))
            {
                first = "the last export failed: " + TextOf(last, "message");
                firstColor = Theme::StatusDown;
            }
        }
        if (isExporting)
        {
            first = node.word + ", the editor stays yours meanwhile";
            firstColor = Theme::TextLightGray;
        }
        DrawFlowText(first, bodyX, lineY + LineHeight * 0.5f, FactScale, firstColor, bodyWidth);
        lineY += LineHeight + 4.0f;
        // The last exports, newest first: its version and kind, and when.
        for (size_t index = 0; hasExport && index < history.size(); index++)
        {
            float rowY = lineY + LineHeight * ((float)index + 0.5f);
            std::string when = TextOf(history[index], "ago") + " \xC2\xB7 " + TextOf(history[index], "size");
            float whenWidth = std::min(BendGUI::GetTextWidth(when, FactScale), bodyWidth * 0.5f);
            DrawDot(bodyX + 3.0f, rowY, 5.0f, WithAlpha(Theme::TextGray, index == 0 ? 1.0f : 0.5f));
            DrawFlowText(TextOf(history[index], "label") + " \xC2\xB7 " + TextOf(history[index], "kind"), bodyX + 13.0f,
                         rowY, FactScale, index == 0 ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray),
                         bodyWidth - 13.0f - whenWidth - 8.0f);
            DrawFlowText(when, bodyX + bodyWidth - whenWidth, rowY, FactScale, Theme::TextGray, whenWidth + 0.5f);
        }
        if (!hasExport)
        {
            DrawFlowText("each export is kept in export/history.json", bodyX, lineY + LineHeight * 0.5f, FactScale,
                         Theme::TextGray, bodyWidth);
        }
        lineY += LineHeight * (float)std::max<size_t>(1, hasExport ? history.size() : 1);
        if (isExporting)
        {
            DrawProgress(bodyX, lineY + 6.0f, bodyWidth, facts.value("progress", 0.0f));
        }
        label = isExporting ? "Stop" : "Export...";
        command = isExporting ? "cancel_export" : "show_export_popup";
    }
    else if (node.id == "codes")
    {
        // How many files src/ holds and their lines, then each kind with its
        // count and lines, the behaviours, and the file written last (D17).
        bool isCounted = facts.value("counted", false);
        const nlohmann::json& kinds = facts.contains("kinds") ? facts["kinds"] : nlohmann::json::array();
        unsigned long long files = facts.value("files", 0ULL);
        unsigned long long lines = facts.value("lines", 0ULL);
        std::string count = isCounted ? std::to_string(files) : "-";
        float bigY = lineY + 15.0f;
        BendGUI::DrawText(count, bodyX, BendGUI::GetCenteredTextBaseline(bigY, BigScale), BigScale,
                          Theme::TextLightGray);
        float countWidth = BendGUI::GetTextWidth(count, BigScale);
        DrawFlowText(!isCounted ? "not counted yet"
                                : std::string(files == 1 ? "file" : "files") + " in src/ \xC2\xB7 " +
                                      std::to_string(lines) + (lines == 1 ? " line" : " lines"),
                     bodyX + countWidth + 7.0f, bigY + 3.0f, FactScale, Theme::TextGray, bodyWidth - countWidth - 7.0f);
        lineY += 30.0f + 4.0f;
        if (kinds.empty())
        {
            DrawFlowText(!isCounted                       ? "src/ is being counted"
                         : facts.value("folder", false) ? "src/ is empty"
                                                        : "no src/ folder yet",
                         bodyX, lineY + LineHeight * 0.5f, FactScale, Theme::TextGray, bodyWidth);
        }
        for (size_t index = 0; index < kinds.size(); index++)
        {
            std::string kind = TextOf(kinds[index], "kind");
            if (!kind.empty())
            {
                kind[0] = (char)std::toupper((unsigned char)kind[0]);
            }
            unsigned long long kindLines = kinds[index].value("lines", 0ULL);
            std::string amount = std::to_string(kinds[index].value("count", 0ULL)) + " \xC2\xB7 " +
                                 (TextOf(kinds[index], "kind") == "others"
                                      ? TextOf(kinds[index], "size")
                                      : std::to_string(kindLines) + (kindLines == 1 ? " line" : " lines"));
            float rowY = lineY + LineHeight * ((float)index + 0.5f);
            float amountWidth = std::min(BendGUI::GetTextWidth(amount, FactScale), bodyWidth * 0.5f);
            DrawDot(bodyX + 3.0f, rowY, 5.0f, WithAlpha(Theme::TextGray, 0.7f));
            DrawFlowText(kind, bodyX + 13.0f, rowY, FactScale, Theme::TextLightGray, bodyWidth - 13.0f - amountWidth - 8.0f);
            DrawFlowText(amount, bodyX + bodyWidth - amountWidth, rowY, FactScale, Theme::TextGray, amountWidth + 0.5f);
        }
        lineY += LineHeight * (float)std::max<size_t>(1, kinds.size());
        unsigned long long behaviours = facts.value("behaviours", 0ULL);
        DrawFlowText(behaviours == 1 ? "1 behaviour in src/behaviours/"
                                     : std::to_string(behaviours) + " behaviours in src/behaviours/",
                     bodyX, lineY + LineHeight * 0.5f, FactScale, Theme::TextGray, bodyWidth);
        lineY += LineHeight;
        std::string newest = facts.contains("newest")
                                 ? "written last: " + TextOf(facts["newest"], "file") + ", " +
                                       TextOf(facts["newest"], "ago")
                                 : std::string("nothing written yet");
        DrawFlowText(newest, bodyX, lineY + LineHeight * 0.5f, FactScale, Theme::TextGray, bodyWidth);
        label = "Show the folder";
        command = "show_code_folder";
    }
    else if (!OwnKind(facts).empty())
    {
        // A project's own node (M4 d): what it runs or opens, where its last
        // run stands, the last lines that run printed; Run or Stop, or Open.
        bool isRun = OwnKind(facts) == "run";
        std::pair<std::string, std::string> lines = OwnLines(facts);
        std::string what = isRun ? facts.value("command", std::string()) : facts.value("open", std::string());
        BendGUI::DrawText(Fitted(what, bodyWidth, FactScale), bodyX,
                          BendGUI::GetCenteredTextBaseline(lineY + LineHeight * 0.5f, FactScale), FactScale,
                          Theme::TextLightGray);
        DrawFlowText(isRun ? lines.first : lines.second, bodyX, lineY + LineHeight * 1.5f, FactScale,
                     node.state == "failed" ? glm::vec4(Theme::StatusDown) : glm::vec4(Theme::TextGray), bodyWidth);
        lineY += LineHeight * 2.0f;
        const nlohmann::json& printed =
            facts.contains("last") ? facts["last"].value("lines", nlohmann::json::array()) : nlohmann::json::array();
        if (!printed.empty())
        {
            float wellHeight = 12.0f + (float)printed.size() * 15.0f;
            BendGUI::DrawPanel(bodyX, lineY + 10.0f, bodyWidth, wellHeight, Theme::SceneBackground, 8.0f);
            for (size_t index = 0; index < printed.size(); index++)
            {
                std::string text = printed[index].is_string() ? printed[index].get<std::string>() : std::string();
                BendGUI::DrawText(Fitted(text, bodyWidth - 16.0f, SmallScale), bodyX + 8.0f,
                                  BendGUI::GetCenteredTextBaseline(lineY + 10.0f + 6.0f + 7.5f + (float)index * 15.0f,
                                                                   SmallScale),
                                  SmallScale, Theme::TextGray);
            }
        }
        bool isRunning = facts.value("running", false);
        label = !isRun ? "Open" : isRunning ? "Stop" : "Run";
        command = "run_project_node";
        arguments = {{"node", node.id}};
        if (isRunning)
        {
            arguments["stop"] = true;
        }
    }
    else
    {
        // How many files assets/ holds and how large, then each kind with
        // its count and size, then what the modelling pipeline placed (M4 b).
        bool isCounted = facts.value("counted", false);
        const nlohmann::json& kinds = facts.contains("kinds") ? facts["kinds"] : nlohmann::json::array();
        unsigned long long files = facts.value("files", 0ULL);
        std::string count = isCounted ? std::to_string(files) : "-";
        float bigY = lineY + 15.0f;
        BendGUI::DrawText(count, bodyX, BendGUI::GetCenteredTextBaseline(bigY, BigScale), BigScale,
                          Theme::TextLightGray);
        float countWidth = BendGUI::GetTextWidth(count, BigScale);
        DrawFlowText(!isCounted ? "not counted yet"
                                : std::string(files == 1 ? "file" : "files") + " in assets/ \xC2\xB7 " + TextOf(facts, "size"),
                     bodyX + countWidth + 7.0f, bigY + 3.0f, FactScale, Theme::TextGray, bodyWidth - countWidth - 7.0f);
        lineY += 30.0f + 4.0f;
        if (kinds.empty())
        {
            DrawFlowText(!isCounted                       ? "assets/ is being counted"
                         : facts.value("folder", false) ? "assets/ is empty"
                                                        : "no assets/ folder yet",
                         bodyX, lineY + LineHeight * 0.5f, FactScale, Theme::TextGray, bodyWidth);
        }
        for (size_t index = 0; index < kinds.size(); index++)
        {
            std::string kind = TextOf(kinds[index], "kind");
            if (!kind.empty())
            {
                kind[0] = (char)std::toupper((unsigned char)kind[0]);
            }
            std::string amount = std::to_string(kinds[index].value("count", 0ULL)) + " \xC2\xB7 " +
                                 TextOf(kinds[index], "size");
            float rowY = lineY + LineHeight * ((float)index + 0.5f);
            float amountWidth = std::min(BendGUI::GetTextWidth(amount, FactScale), bodyWidth * 0.5f);
            DrawDot(bodyX + 3.0f, rowY, 5.0f, WithAlpha(Theme::TextGray, 0.7f));
            DrawFlowText(kind, bodyX + 13.0f, rowY, FactScale, Theme::TextLightGray, bodyWidth - 13.0f - amountWidth - 8.0f);
            DrawFlowText(amount, bodyX + bodyWidth - amountWidth, rowY, FactScale, Theme::TextGray, amountWidth + 0.5f);
        }
        lineY += LineHeight * (float)std::max<size_t>(1, kinds.size());
        int placed = facts.value("modelsPlaced", 0);
        DrawFlowText(!facts.value("read", false) ? "the modelling list is not read yet"
                     : placed == 1               ? "1 model placed from the modelling pipeline"
                                                 : std::to_string(placed) + " models placed from the modelling pipeline",
                     bodyX, lineY + LineHeight * 0.5f, FactScale, Theme::TextGray, bodyWidth);
        label = "Show the folder";
        command = "show_assets_folder";
    }

    // Its one action, bottom right; Escape's word, bottom left.
    float buttonWidth = BendGUI::GetTextWidth(label, FactScale) + 26.0f;
    float buttonX = x + w - Padding - buttonWidth;
    float buttonY = y + h - Padding - ActionHeight;
    flow.cardAction = {buttonX, buttonY, buttonWidth, ActionHeight};
    flow.cardActionLabel = label;
    bool isActionClicked = BendGUI::DrawButtonWithText(buttonX, buttonY, buttonWidth, ActionHeight, label,
                                                       Theme::Button, Theme::ButtonHover, Theme::TextLightGray,
                                                       FactScale, Theme::RadiusButtonSmall, 1.0f, Theme::Border);
    DrawFlowText("Esc closes", bodyX, buttonY + ActionHeight * 0.5f, WordScale, WithAlpha(Theme::TextGray, 0.6f),
                 buttonX - bodyX - 8.0f);
    BendGUI::EndLayer();

    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    if (isActionClicked)
    {
        // Export gives its card up for today's popup, which stays in front.
        if (node.id == "export" && command == "show_export_popup")
        {
            flow.card.clear();
        }
        registry->Execute(command, arguments, "card");
    }
    else if (pressedEscape || isPressedOutside)
    {
        registry->Execute("open_node", {{"node", node.id}, {"open", false}}, pressedEscape ? "key Escape" : "map");
    }
}

void EditorUIProjectScene::StartFlowTransition(const std::string& node, bool isOpening, const std::string& map,
                                               bool hasPicture)
{
    ProjectFlow::Transition& transition = flow.transition;
    transition.node = node;
    transition.map = map;
    transition.hasPicture = hasPicture;
    transition.isOpening = isOpening;
    transition.isRunning = true;
    transition.run++;
    transition.startedAt = std::chrono::steady_clock::now();
    transition.frames.clear();
    transition.mapFramesAtEnd = 0;
    // Going back, the Game's card is shrunk into with the game as it is now.
    if (!isOpening)
    {
        flow.isPictureWanted = true;
    }
}

void EditorUIProjectScene::DrawFlowTransition(int win_w, int win_h)
{
    ProjectFlow::Transition& transition = flow.transition;
    if (!transition.isRunning)
    {
        return;
    }
    const std::map<std::string, glm::vec4>& cards = transition.map == "game" ? flow.gameCards : flow.cards;
    auto found = cards.find(transition.node);
    if (found == cards.end())
    {
        transition.isRunning = false;
        transition.mapFramesAtEnd = flow.drawnFrames;
        return;
    }

    // Where it is on its curve: from the node's card to the whole window
    // opening, back closing, the card where the map has it this frame.
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - transition.startedAt).count();
    float progress = std::clamp((float)(seconds / Theme::WorkspaceOpeningSeconds), 0.0f, 1.0f);
    float eased = Theme::WorkspaceOpeningEase(progress);
    glm::vec4 card = found->second;
    glm::vec4 window(0.0f, 0.0f, (float)win_w, (float)win_h);
    glm::vec4 from = transition.isOpening ? card : window;
    glm::vec4 to = transition.isOpening ? window : card;
    glm::vec4 rect = from + (to - from) * eased;
    // How far it has grown: 0 the card, 1 the window.
    float grown = transition.isOpening ? eased : 1.0f - eased;
    if (transition.frames.size() < 240)
    {
        ProjectFlow::Transition::Frame frame;
        frame.seconds = seconds;
        frame.progress = progress;
        frame.eased = eased;
        frame.from = from;
        frame.to = to;
        frame.rect = rect;
        transition.frames.push_back(frame);
    }

    // It moves with no hand behind it: the next frame comes at once
    // (editor-performance.md M4 (2)), and the one after it, which ends it.
    WindowService::KeepDrawing();
    BendGUI::BeginLayer("editor.flow-transition");
    BendGUI::OccupyRect(rect.x, rect.y, rect.z, rect.w);
    float radius = Theme::RadiusPanel * (1.0f - grown);
    float shown = 1.0f - grown;
    BendGUI::DrawDropShadow(rect.x, rect.y, rect.z, rect.w, WithAlpha(Theme::MenuShadow, 0.6f * shown), 14.0f, 5.0f,
                            radius);
    if (transition.hasPicture)
    {
        // The card's picture grows into the viewport: its insets in the
        // card (the title row above, the line under it) go to nothing. The
        // Game's card and the Scene's hold it alike.
        BendGUI::DrawPanel(rect.x, rect.y, rect.z, rect.w, Mixed(Theme::Background, Theme::SceneBackground, grown),
                           radius, 1.0f, WithAlpha(Theme::Border, shown));
        float side = Padding * shown;
        float top = (Padding + HeadHeight + 9.0f) * shown;
        float bottom = (8.0f + LineHeight + Padding) * shown;
        glm::vec4 picture(rect.x + side, rect.y + top, rect.z - side * 2.0f, rect.w - top - bottom);
        float pictureRadius = 8.0f * shown;
        BendGUI::DrawPanel(picture.x, picture.y, picture.z, picture.w, Theme::SceneBackground, pictureRadius);
        if (flow.pictureTexture != 0 && picture.z > 0.0f && picture.w > 0.0f)
        {
            BendGUI::BeginRoundedClip(picture.x, picture.y, picture.z, picture.w, BendGUI::Corner(pictureRadius));
            BendGUI::DrawImage(flow.pictureTexture, picture.x, picture.y, picture.z, picture.w);
            BendGUI::EndRoundedClip();
        }
    }
    else
    {
        // Modelling, and the Game opening its own map, show no picture:
        // the card's ground turns into the workspace's.
        BendGUI::DrawPanel(rect.x, rect.y, rect.z, rect.w, Mixed(Theme::Background, Theme::SceneBackground, grown),
                           radius, 1.0f, WithAlpha(Theme::Border, shown));
    }
    // The card's title row, fading as it grows.
    float headY = rect.y + Padding + HeadHeight * 0.5f;
    BendGUI::DrawIcon(IconFor(transition.node), rect.x + Padding, headY - 7.0f, 14.0f, 14.0f,
                      WithAlpha(Theme::TextGray, shown));
    std::string name = transition.node;
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (node.id == transition.node)
        {
            name = node.name;
        }
    }
    BendGUI::DrawText(name, rect.x + Padding + 21.0f, BendGUI::GetCenteredTextBaseline(headY, NameScale), NameScale,
                      WithAlpha(Theme::TextLightGray, shown));
    BendGUI::EndLayer();

    if (progress >= 1.0f)
    {
        transition.isRunning = false;
        transition.mapFramesAtEnd = flow.drawnFrames;
    }
}
