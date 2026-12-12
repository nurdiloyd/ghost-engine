// BendGUI's curve test (project-flow.md M1 a): a black card of white curves,
// straight, diagonal and bent, in three widths, and two dashed ones, drawn
// over the project by show_curve_test so their pixels can be measured. The
// command answers every curve's points in window points: a measure reads the
// card from a screenshot and checks each stroke's width, its joints and its
// dashes against them.

#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"
#include "BendGUI.h"

#include <nlohmann/json.hpp>

#include <vector>

namespace
{
    struct TestCurve
    {
        std::string name;
        glm::vec2 start;
        glm::vec2 startHandle;
        glm::vec2 endHandle;
        glm::vec2 end;
        float width;
        float dashLength;
        float gapLength;
    };

    // The card, in window points from its top left: under the top bar, left
    // of the side panel at the editor's smallest window (1280 x 720).
    constexpr float kCardX = 40.0f;
    constexpr float kCardY = 80.0f;
    constexpr float kCardWidth = 760.0f;
    constexpr float kCardHeight = 520.0f;

    // A straight line is a cubic whose handles lie on it, a third of the way
    // from each end.
    TestCurve Straight(const std::string& name, glm::vec2 from, glm::vec2 to, float width, float dashLength = 0.0f,
                       float gapLength = 0.0f)
    {
        glm::vec2 step = (to - from) / 3.0f;
        return {name, from, from + step, to - step, to, width, dashLength, gapLength};
    }

    // A node's edge: leaving `from` level, arriving at `to` level, the handles
    // half the run out, as the map draws them.
    TestCurve Bent(const std::string& name, glm::vec2 from, glm::vec2 to, float width, float dashLength = 0.0f,
                   float gapLength = 0.0f)
    {
        float reach = (to.x - from.x) * 0.5f;
        return {name, from, from + glm::vec2(reach, 0.0f), to - glm::vec2(reach, 0.0f), to, width, dashLength, gapLength};
    }

    std::vector<TestCurve> TestCurves()
    {
        glm::vec2 origin(kCardX, kCardY);
        std::vector<TestCurve> curves;
        const float widths[3] = {1.0f, 1.4f, 3.0f};
        const char* widthNames[3] = {"1", "1.4", "3"};
        for (int index = 0; index < 3; ++index)
        {
            float offset = (float)index;
            curves.push_back(Straight(std::string("level ") + widthNames[index], origin + glm::vec2(30.0f, 40.0f + offset * 40.0f),
                                      origin + glm::vec2(330.0f, 40.0f + offset * 40.0f), widths[index]));
            curves.push_back(Straight(std::string("diagonal ") + widthNames[index],
                                      origin + glm::vec2(400.0f + offset * 110.0f, 30.0f),
                                      origin + glm::vec2(500.0f + offset * 110.0f, 130.0f), widths[index]));
            curves.push_back(Bent(std::string("bent ") + widthNames[index], origin + glm::vec2(30.0f + offset * 240.0f, 200.0f),
                                  origin + glm::vec2(230.0f + offset * 240.0f, 320.0f), widths[index]));
        }
        curves.push_back(Straight("dashed level", origin + glm::vec2(30.0f, 400.0f), origin + glm::vec2(730.0f, 400.0f), 2.0f,
                                  5.0f, 6.0f));
        curves.push_back(Bent("dashed bent", origin + glm::vec2(30.0f, 440.0f), origin + glm::vec2(730.0f, 490.0f), 1.4f, 5.0f,
                              6.0f));
        return curves;
    }

    nlohmann::json PointJson(glm::vec2 point)
    {
        return nlohmann::json::array({point.x, point.y});
    }
}

nlohmann::json EditorUIProjectScene::CurveTestJson() const
{
    nlohmann::json curves = nlohmann::json::array();
    for (const TestCurve& curve : TestCurves())
    {
        curves.push_back({{"name", curve.name},
                          {"start", PointJson(curve.start)},
                          {"startHandle", PointJson(curve.startHandle)},
                          {"endHandle", PointJson(curve.endHandle)},
                          {"end", PointJson(curve.end)},
                          {"width", curve.width},
                          {"dashLength", curve.dashLength},
                          {"gapLength", curve.gapLength}});
    }
    return {{"shown", isCurveTestShown},
            {"card", {kCardX, kCardY, kCardWidth, kCardHeight}},
            {"background", "#000000"},
            {"color", "#ffffff"},
            {"curves", curves}};
}

void EditorUIProjectScene::DrawCurveTest()
{
    if (!isCurveTestShown)
    {
        return;
    }
    BendGUI::BeginLayer("editor.curve-test");
    BendGUI::OccupyRect(kCardX, kCardY, kCardWidth, kCardHeight);
    BendGUI::DrawPanel(kCardX, kCardY, kCardWidth, kCardHeight, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f), 0.0f);
    for (const TestCurve& curve : TestCurves())
    {
        BendGUI::DrawCurve(curve.start, curve.startHandle, curve.endHandle, curve.end, curve.width, glm::vec4(1.0f),
                           curve.dashLength, curve.gapLength, 0.0f);
    }
    BendGUI::EndLayer();
}
