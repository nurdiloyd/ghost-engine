#include "Contexts/Editor/UI/Scenes/HomeScene/EditorUIHomeScene.h"
#include "Contexts/Editor/Tabs/TabService.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include "BendGUI.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/Services/LocalDataService.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Editor/Services/UpdateService.h"
#include "Contexts/Editor/UI/EditorUI.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/GameLoader.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/Input.h"
#include "Infrastructure/Time.h"

namespace
{
    // How far the list's edge shadows reach past the shape that casts them,
    // and how far the list scrolls under an edge before its shadow is whole.
    const float ListShadowDepth = 10.0f;
    const float ListShadowFadeDistance = 24.0f;

    // The soft shadow of a row-shaped rect at one edge of the project list,
    // kept to the list's own rounded rect, so its falloff bends round the
    // shape's rounded corners and stays inside the column. `hiddenPastEdge` is how
    // far the list runs under that edge; none draws nothing.
    void DrawListEdgeShadow(float columnX, float columnWidth, float shapeY, float shapeHeight, float listTop,
                            float listHeight, float listCornerRadius, float hiddenPastEdge)
    {
        if (hiddenPastEdge <= 0.0f)
        {
            return;
        }
        glm::vec4 shadowColor = Theme::MenuShadow;
        shadowColor.a *= std::min(hiddenPastEdge / ListShadowFadeDistance, 1.0f);
        // Run past the list's bottom by the corner, as the list's own clip does.
        BendGUI::BeginRoundedClip(columnX, listTop, columnWidth, listHeight + listCornerRadius, listCornerRadius);
        BendGUI::DrawDropShadow(columnX, shapeY, columnWidth, shapeHeight, shadowColor, ListShadowDepth, 0.0f,
                                Theme::RadiusButtonBig);
        BendGUI::EndRoundedClip();
    }
}

EditorUIHomeScene::EditorUIHomeScene(EditorUI& in_ui) : AEditorUIScene(in_ui)
{
    WindowService* windowService = Contexts::Get<WindowService>();
    window = windowService->GetNativeWindow();
    uiSvc = Contexts::Get<UIService>();
}

float EditorUIHomeScene::ContentTop()
{
    // In a window's shell Home is drawn under the tab strip (editor-tabs-shell.md
    // D10); in a tab or an editor of its own, from the top of what it draws.
    float stripHeight = EditorUIProjectScene::TabStripHeight();
    return stripHeight > 0.0f ? EditorUIProjectScene::TabStripTop() + stripHeight : 0.0f;
}

bool EditorUIHomeScene::IsOverWindowDragArea(double pointerX, double pointerY, int windowWidth, float stripHeight)
{
    // Under a shell's strip the strip is what drags the window, as it does
    // over a tab's picture.
    if (ContentTop() > 0.0f)
    {
        return pointerY >= 0.0 && pointerY <= ContentTop();
    }
    return AEditorUIScene::IsOverWindowDragArea(pointerX, pointerY, windowWidth, stripHeight);
}

void EditorUIHomeScene::DrawScene(int windowWidth, int windowHeight)
{
    // GLFW's K. Input.h keeps GLFW out of the headers, as the editor's keys do.
    const int kKey = 75;
    // Taken once, because the settings button below can open the popup
    // halfway through the frame, and it is drawn from the next one: the
    // release that clicked the button would otherwise also be a click on the
    // dim outside the popup, and close it as it opened.
    // The delete card likewise, opened by a row's button halfway down the list.
    bool isSettingsShown = isSettingsOpen;
    bool isDeleteCardShown = IsDeleteCardOpen() && !isSettingsShown;
    bool isPaletteShown = ui.commandPalette.IsOpen() && !isSettingsShown && !isDeleteCardShown;
    bool isPaletteKeyDown = Input::Editor::IsCommandKeyDown() && Input::Editor::IsKeyDown(kKey);
    if (!isPaletteShown && !isSettingsShown && !isDeleteCardShown && isPaletteKeyDown && !wasPaletteKeyDown && !BendGUI::IsAnyInputActive())
    {
        ui.commandPalette.Open();
    }
    wasPaletteKeyDown = isPaletteKeyDown;

    // Behind a popup Home is drawn as it is but answers to nothing: the
    // popup's layer covers the window.
    DrawHome(windowWidth, windowHeight);
    // In a shell's window the Settings button is the tab strip's
    // (EditorUI::DrawTabStrip, show_tab_settings): Home draws none, whether
    // the shell draws it or a tab does. An editor with a window of its own
    // keeps it here.
    if (EditorUIProjectScene::IsUnderStrip() || ContentTop() > 0.0f)
    {
        isSettingsButtonHovered = false;
    }
    else
    {
        DrawSettingsButton(windowWidth);
    }
    if (isSettingsShown)
    {
        BendGUI::BeginLayer("home.settings");
        BendGUI::OccupyRect(0.0f, ContentTop(), (float)windowWidth, (float)windowHeight - ContentTop());
        DrawSettingsPopup(windowWidth, windowHeight);
        BendGUI::EndLayer();
    }
    else if (isDeleteCardShown)
    {
        BendGUI::BeginLayer("home.delete");
        BendGUI::OccupyRect(0.0f, ContentTop(), (float)windowWidth, (float)windowHeight - ContentTop());
        DrawDeleteCard(windowWidth, windowHeight);
        BendGUI::EndLayer();
    }
    else if (isPaletteShown)
    {
        ui.commandPalette.Draw(windowWidth, windowHeight);
    }
}

bool EditorUIHomeScene::CanDragWindow(int windowWidth)
{
    // The popup starts below the drag strip, and the Settings button it dims
    // there takes no press, so the whole strip drags the window while it is up.
    return isSettingsOpen || !isSettingsButtonHovered;
}

bool EditorUIHomeScene::IsModalOpen() const
{
    return isSettingsOpen || IsDeleteCardOpen() || ui.commandPalette.IsOpen();
}

bool EditorUIHomeScene::AskToDeleteProject(const std::string& projectDirectory)
{
    ProjectService& projectService = *Contexts::Get<ProjectService>();
    for (const ProjectService::SavedProject& project : projectService.savedProjects)
    {
        if (project.directory == projectDirectory)
        {
            projectDirectoryToDelete = project.directory;
            deleteAnchorLeft = -1.0f;
            deleteAnchorCenterY = -1.0f;
            // Escape held from before the card opened is not a request to close it.
            wasEscapeDown = true;
            return true;
        }
    }
    return false;
}

void EditorUIHomeScene::DrawDeleteCard(int windowWidth, int windowHeight)
{
    // GLFW's Escape.
    const int escapeKey = 256;
    bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    bool pressedEscape = isEscapeDown && !wasEscapeDown;
    wasEscapeDown = isEscapeDown;

    // One line: the question, then Delete. There is no Cancel: a click
    // anywhere else, or Escape, is one. The card is HeightButtonBig tall, as
    // a project's row is, and Delete is centred in it, as far from its right
    // edge as from its top and bottom.
    float textInset = Theme::TextInset;
    float textScale = 0.4f;
    float cardHeight = Theme::HeightButtonBig;
    float buttonHeight = Theme::HeightButtonSmall;
    float padding = (cardHeight - buttonHeight) / 2.0f;
    float buttonGap = 12.0f;
    const char* deleteLabel = "Delete";
    float buttonWidth = BendGUI::GetTextWidth(deleteLabel, textScale) + 24.0f;
    std::string question = "Move to the Trash?";
    float questionWidth = BendGUI::GetTextWidth(question, textScale);
    float cardWidth = textInset + questionWidth + buttonGap + buttonWidth + padding;

    // Just left of the button, a gap from it, centred on it, and kept inside
    // the window.
    float anchorGap = 3.0f;
    float cardX = deleteAnchorLeft - anchorGap - cardWidth;
    float cardY = deleteAnchorCenterY - cardHeight / 2.0f;
    if (deleteAnchorLeft < 0.0f)
    {
        cardX = ((float)windowWidth - cardWidth) / 2.0f;
        cardY = ((float)windowHeight - cardHeight) / 2.0f;
    }
    cardX = std::clamp(cardX, 8.0f, std::max((float)windowWidth - cardWidth - 8.0f, 8.0f));
    float lowestTop = ContentTop() + 8.0f;
    cardY = std::clamp(cardY, lowestTop, std::max((float)windowHeight - cardHeight - 8.0f, lowestTop));

    // An invisible button over the window: a click outside the card is a
    // Cancel, and Home under it takes none.
    glm::vec4 clearColor(0.0f);
    bool clickedOutside = BendGUI::DrawButton(0.0f, ContentTop(), (float)windowWidth, (float)windowHeight - ContentTop(), clearColor,
                                              clearColor, 0.0f, 0.0f, clearColor, nullptr, false);
    bool isPointerInCard = (uiSvc->currentMouseX >= cardX && uiSvc->currentMouseX <= cardX + cardWidth &&
                            uiSvc->currentMouseY >= cardY && uiSvc->currentMouseY <= cardY + cardHeight);

    // Rounded around Delete: its radius and the padding between them, so the
    // two corners share a centre.
    float deleteRadius = Theme::RadiusButtonSmall;
    float cardRadius = deleteRadius + padding;
    BendGUI::DrawPanel(cardX, cardY, cardWidth, cardHeight, Theme::Background, cardRadius, Theme::StrokeRegular,
                       Theme::Border);
    float buttonY = cardY + padding;
    float buttonBaseline = BendGUI::GetCenteredTextBaseline(buttonY + buttonHeight / 2.0f, textScale);
    BendGUI::DrawText(question, cardX + textInset, buttonBaseline, textScale, Theme::TextLightGray);

    float deleteX = cardX + cardWidth - padding - buttonWidth;
    bool deleteClicked = BendGUI::DrawButtonWithText(deleteX, buttonY, buttonWidth, buttonHeight, deleteLabel, Theme::Button,
                                                     Theme::ButtonHover, Theme::AppSign, textScale, deleteRadius,
                                                     Theme::StrokeRegular, Theme::Border);

    if (deleteClicked)
    {
        std::string directory = projectDirectoryToDelete;
        projectDirectoryToDelete.clear();
        Contexts::Get<ProjectService>()->DeleteProject(directory);
    }
    else if (pressedEscape || (clickedOutside && !isPointerInCard))
    {
        projectDirectoryToDelete.clear();
    }
}

void EditorUIHomeScene::OpenSettings()
{
    isSettingsOpen = true;
    settingsScrollY = 0.0f;
    // Escape held from before the popup opened is not a request to close it.
    wasEscapeDown = true;
}

bool EditorUIHomeScene::OpenColorPicker(const std::string& colorName)
{
    for (const Theme::NamedColor& namedColor : Theme::AllColors())
    {
        if (colorName == namedColor.name)
        {
            if (!isSettingsOpen)
            {
                OpenSettings();
            }
            isScrollingToPickedColor = true;
            colorField.Open(colorName, *namedColor.color, true);
            return true;
        }
    }
    return false;
}

bool EditorUIHomeScene::OpenCredit(Credit credit, std::string& outReason)
{
    // The notices sit in Resources, which PlatformService made the working
    // directory; the system is handed the whole path.
    (void)credit;
    std::string target = std::filesystem::absolute(Constants::ThirdPartyNoticesFile).string();
    if (!std::filesystem::exists(target))
    {
        outReason = "the notices are not in this build's Resources";
        LogService::Log("[Home] Could not open " + target + ": " + outReason);
        return false;
    }
    if (!LocalDataService::OpenWithSystem(target, outReason))
    {
        LogService::Log("[Home] Could not open " + target + ": " + outReason);
        return false;
    }
    LogService::Log("[Home] Opened " + target);
    return true;
}

void EditorUIHomeScene::DrawSettingsButton(int windowWidth)
{
    // The editor's top bar sizes, so the button is the same one a project's
    // Settings button is.
    float buttonWidth = 40.0f;
    float buttonHeight = Theme::HeightButtonSmall;
    // Left of the window's own buttons where the editor draws them (Windows),
    // where a project's Export is.
    float rightEnd = (float)windowWidth - 16.0f;
    if (EditorUIProjectScene::WindowControlsWidth() > 0.0f)
    {
        rightEnd = EditorUIProjectScene::TopBarRightEnd((float)windowWidth);
    }
    float buttonX = rightEnd - buttonWidth;
    float buttonY = EditorUIProjectScene::TopBarCentre() - buttonHeight / 2.0f;
    float iconWidth = 14.0f;
    float iconHeight = 14.0f;

    bool clicked = BendGUI::DrawButton(buttonX, buttonY, buttonWidth, buttonHeight, Theme::Background, Theme::Button,
                                       Theme::RadiusButton, 0.0f, Theme::Border, &isSettingsButtonHovered);
    static unsigned int settingsIcon = 0;
    if (settingsIcon == 0)
    {
        settingsIcon = BendGUI::LoadIcon(Constants::IconSettings);
    }
    BendGUI::DrawIcon(settingsIcon, buttonX + (buttonWidth - iconWidth) / 2.0f, buttonY + (buttonHeight - iconHeight) / 2.0f,
                      iconWidth, iconHeight, Theme::TextLightGray);
    if (clicked)
    {
        OpenSettings();
    }
}

void EditorUIHomeScene::SaveThemeColors()
{
    if (!Theme::SaveTheme(Constants::ThemeFile()))
    {
        LogService::Log("[Home] Could not write the colours to " + Constants::ThemeFile());
    }
}

void EditorUIHomeScene::DrawSettingsPopup(int windowWidth, int windowHeight)
{
    // GLFW's Escape. Input.h keeps GLFW out of the headers, as the shortcuts do.
    const int escapeKey = 256;
    bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    bool pressedEscape = isEscapeDown && !wasEscapeDown;
    wasEscapeDown = isEscapeDown;

    float popupWidth = Theme::PopupWidth;
    float popupHeight = EditorUIProjectScene::PopupHeight((float)windowHeight);
    float popupX = ((float)windowWidth - popupWidth) / 2.0f;
    float popupY = EditorUIProjectScene::PopupTop();
    float padding = 24.0f;
    float popupRadius = Theme::RadiusPanel;

    // The dim over the whole window is itself a button: a click that lands on
    // it outside the popup closes it, as the editor's settings popup does.
    glm::vec4 dimColor = Theme::Dim;
    bool clickedDim = BendGUI::DrawButton(0.0f, ContentTop(), (float)windowWidth, (float)windowHeight - ContentTop(), dimColor, dimColor, 0.0f,
                                          0.0f, glm::vec4(0.0f), nullptr, false);
    bool isPointerInPopup = (uiSvc->currentMouseX >= popupX && uiSvc->currentMouseX <= popupX + popupWidth &&
                             uiSvc->currentMouseY >= popupY && uiSvc->currentMouseY <= popupY + popupHeight);

    BendGUI::DrawPanel(popupX, popupY, popupWidth, popupHeight, Theme::Background, popupRadius, Theme::StrokeRegular, Theme::Border);

    float titleScale = Theme::LabelScale;
    float titleBaseline = BendGUI::GetCenteredTextBaseline(popupY + padding + 12.0f, titleScale);
    BendGUI::DrawText("Settings", popupX + padding, titleBaseline, titleScale, Theme::TextLightGray);

    float separatorY = popupY + padding + 36.0f;

    // The colours, a group heading above each run of one group, scrolled
    // from the separator down to the popup's bottom stroke; the list ends a
    // padding past its last row. Right to left on a row: its swatch where a
    // field is, against the list's right edge, then Default while the colour
    // is not its own any more.
    float bodyScale = Theme::LabelScale;
    float groupScale = Theme::LabelScale;
    float groupHeight = 34.0f;
    float fieldHeight = Theme::HeightButtonSmall;
    // A row is its field and Theme::PanelGap, so one row's boxes stand that
    // far from the next's.
    float rowHeight = fieldHeight + Theme::PanelGap;
    float fieldWidth = 120.0f;
    const char* defaultLabel = "Default";
    float defaultWidth = BendGUI::GetTextWidth(defaultLabel, bodyScale) + 24.0f;
    float listX = popupX + padding;
    float listWidth = popupWidth - padding * 2.0f;
    // Right under the separator's stroke, so a row scrolled up is cut at the
    // line with no gap between them.
    float listY = separatorY + Theme::StrokeRegular;
    float listBottom = popupY + popupHeight - Theme::StrokeRegular;
    float listHeight = std::max(listBottom - listY, 0.0f);
    float fieldX = listX + listWidth - fieldWidth;
    float defaultX = fieldX - 8.0f - defaultWidth;

    const std::vector<Theme::NamedColor>& colors = Theme::AllColors();
    // The appearance's heading and its row, above the colours.
    float contentHeight = groupHeight + rowHeight;
    const char* previousGroup = nullptr;
    for (const Theme::NamedColor& namedColor : colors)
    {
        if (previousGroup == nullptr || std::string(previousGroup) != namedColor.group)
        {
            contentHeight += groupHeight;
            previousGroup = namedColor.group;
        }
        contentHeight += rowHeight;
    }
    const std::vector<Theme::NamedStroke>& strokes = Theme::AllStrokes();
    contentHeight += groupHeight + rowHeight * (float)strokes.size();
    const std::vector<Theme::NamedRadius>& radii = Theme::AllRadii();
    // The radii and, last under them, the corners' smoothing.
    contentHeight += groupHeight + rowHeight * (float)(radii.size() + 1);
    const std::vector<Theme::NamedHeight>& heights = Theme::AllHeights();
    contentHeight += groupHeight + rowHeight * (float)heights.size();
    const std::vector<Theme::NamedSpacing>& spacings = Theme::AllSpacings();
    contentHeight += groupHeight + rowHeight * (float)spacings.size();
    const std::vector<Theme::NamedDerivedSpacing>& derivedSpacings = Theme::AllDerivedSpacings();
    contentHeight += rowHeight * (float)derivedSpacings.size();
    // Updates, two rows (the version, then the check), and the credits, last:
    // the icons' and the licenses'.
    contentHeight += groupHeight + rowHeight * 2.0f;
    contentHeight += groupHeight + rowHeight * 2.0f;
    contentHeight += padding;

    std::string editedColorName;
    BendGUI::BeginScrollView(listX, listY, listWidth, listHeight, settingsScrollY, contentHeight);
    float rowY = listY + settingsScrollY;

    // The appearance first, because it is what every colour below starts at:
    // Dark, Light and System against the list's right edge, as the editor's
    // Scene/Game toggle is drawn, the chosen one lit. System is whichever of
    // the two the system is in, and turns with it. The chosen one's label is
    // TextGray, the others' TextLightGray.
    BendGUI::DrawText("Appearance", listX,
                      BendGUI::GetCenteredTextBaseline(rowY + groupHeight - rowHeight * 0.5f, groupScale), groupScale,
                      Theme::TextGray);
    rowY += groupHeight;
    {
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        BendGUI::DrawText("Theme", listX, baseline, bodyScale, Theme::TextLightGray);

        const Theme::AppearanceSetting settings[] = {Theme::AppearanceSetting::Dark, Theme::AppearanceSetting::Light,
                                                     Theme::AppearanceSetting::System};
        const char* settingLabels[] = {"Dark", "Light", "System"};
        const int settingCount = 3;
        float spacing = 4.0f;
        float segmentWidth = (fieldWidth - spacing) / 2.0f;
        float segmentsX = listX + listWidth - (segmentWidth * settingCount + spacing * (settingCount - 1));
        float fieldY = rowY + (rowHeight - fieldHeight) / 2.0f;
        for (int settingIndex = 0; settingIndex < settingCount; ++settingIndex)
        {
            bool isActive = Theme::CurrentAppearanceSetting() == settings[settingIndex];
            float segmentX = segmentsX + (segmentWidth + spacing) * (float)settingIndex;
            glm::vec4 restColor = isActive ? Theme::Button : Theme::Background;
            bool clicked = BendGUI::DrawButtonWithText(segmentX, fieldY, segmentWidth, fieldHeight, settingLabels[settingIndex],
                                                       restColor, Theme::Button,
                                                       isActive ? Theme::TextGray : Theme::TextLightGray, bodyScale,
                                                       Theme::RadiusButtonSmall, 0.0f, Theme::Border);
            if (clicked && !isActive)
            {
                Theme::SetAppearanceSetting(settings[settingIndex]);
                SaveThemeColors();
            }
        }
    }
    rowY += rowHeight;

    previousGroup = nullptr;
    for (const Theme::NamedColor& namedColor : colors)
    {
        if (previousGroup == nullptr || std::string(previousGroup) != namedColor.group)
        {
            BendGUI::DrawText(namedColor.group, listX,
                              BendGUI::GetCenteredTextBaseline(rowY + groupHeight - rowHeight * 0.5f, groupScale),
                              groupScale, Theme::TextGray);
            rowY += groupHeight;
            previousGroup = namedColor.group;
        }

        // Opened by name: the row is brought a third of the way down the
        // list, from the next frame on (the scroll view clamps it).
        if (isScrollingToPickedColor && colorField.OpenId() == namedColor.name)
        {
            float rowTopInList = rowY - listY - settingsScrollY;
            settingsScrollY = std::min(0.0f, listHeight / 3.0f - rowTopInList);
        }

        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        BendGUI::DrawText(namedColor.name, listX, baseline, bodyScale, Theme::TextLightGray);

        // The colour where a field would be, as every colour is drawn: its
        // swatch, which opens the picker card that holds its hex.
        float fieldY = rowY + (rowHeight - fieldHeight) / 2.0f;
        colorField.DrawSwatch(namedColor.name, fieldX, fieldY, fieldWidth, fieldHeight, *namedColor.color, true);

        if (Theme::IsChanged(namedColor))
        {
            if (BendGUI::DrawButtonWithText(defaultX, fieldY, defaultWidth, fieldHeight, defaultLabel, Theme::Button,
                                            Theme::ButtonHover, Theme::TextLightGray, bodyScale, Theme::RadiusButtonSmall,
                                            Theme::StrokeRegular, Theme::Border))
            {
                Theme::ResetColor(namedColor.name);
                SaveThemeColors();
            }
        }

        rowY += rowHeight;
    }

    // The stroke widths, under the colours: each by its name, its width in
    // points typed in its field, as a colour's hex is: drawn so as it is
    // typed, written when the field lets go.
    BendGUI::DrawText("Strokes", listX,
                      BendGUI::GetCenteredTextBaseline(rowY + groupHeight - rowHeight * 0.5f, groupScale), groupScale,
                      Theme::TextGray);
    rowY += groupHeight;
    for (const Theme::NamedStroke& namedStroke : strokes)
    {
        float width = *namedStroke.width;
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        BendGUI::DrawText(namedStroke.name, listX, baseline, bodyScale, Theme::TextLightGray);

        float fieldY = rowY + (rowHeight - fieldHeight) / 2.0f;
        std::string& buffer = strokeBuffers[namedStroke.name];
        bool isBeingEdited = BendGUI::IsInputActive(buffer);
        if (!isBeingEdited)
        {
            char widthText[16];
            std::snprintf(widthText, sizeof(widthText), "%g", width);
            buffer = widthText;
        }
        BendGUI::DrawInput(fieldX, fieldY, fieldWidth, fieldHeight, buffer, Theme::Button, Theme::TextLightGray, Theme::RadiusButtonSmall,
                           Theme::StrokeRegular, Theme::Border, "points", bodyScale);
        float typedWidth = 0.0f;
        if (isBeingEdited)
        {
            editedColorName = std::string("stroke:") + namedStroke.name;
            if (Theme::TryParsePoints(buffer, typedWidth))
            {
                Theme::SetStroke(namedStroke.name, typedWidth);
            }
        }

        if (Theme::IsChanged(namedStroke))
        {
            if (BendGUI::DrawButtonWithText(defaultX, fieldY, defaultWidth, fieldHeight, defaultLabel, Theme::Button,
                                            Theme::ButtonHover, Theme::TextLightGray, bodyScale, Theme::RadiusButtonSmall,
                                            Theme::StrokeRegular, Theme::Border))
            {
                Theme::ResetStroke(namedStroke.name);
                SaveThemeColors();
            }
        }

        rowY += rowHeight;
    }

    // The corner radii, under the strokes: each by its name, its radius in
    // points typed in its field.
    BendGUI::DrawText("Radii", listX,
                      BendGUI::GetCenteredTextBaseline(rowY + groupHeight - rowHeight * 0.5f, groupScale), groupScale,
                      Theme::TextGray);
    rowY += groupHeight;
    for (const Theme::NamedRadius& namedRadius : radii)
    {
        float radius = *namedRadius.radius;
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        BendGUI::DrawText(namedRadius.name, listX, baseline, bodyScale, Theme::TextLightGray);

        float fieldY = rowY + (rowHeight - fieldHeight) / 2.0f;
        std::string& buffer = radiusBuffers[namedRadius.name];
        bool isBeingEdited = BendGUI::IsInputActive(buffer);
        if (!isBeingEdited)
        {
            char radiusText[16];
            std::snprintf(radiusText, sizeof(radiusText), "%g", radius);
            buffer = radiusText;
        }
        BendGUI::DrawInput(fieldX, fieldY, fieldWidth, fieldHeight, buffer, Theme::Button, Theme::TextLightGray, Theme::RadiusButtonSmall,
                           Theme::StrokeRegular, Theme::Border, "points", bodyScale);
        float typedRadius = 0.0f;
        if (isBeingEdited)
        {
            editedColorName = std::string("radius:") + namedRadius.name;
            if (Theme::TryParsePoints(buffer, typedRadius))
            {
                Theme::SetRadius(namedRadius.name, typedRadius);
            }
        }

        if (Theme::IsChanged(namedRadius))
        {
            if (BendGUI::DrawButtonWithText(defaultX, fieldY, defaultWidth, fieldHeight, defaultLabel, Theme::Button,
                                            Theme::ButtonHover, Theme::TextLightGray, bodyScale, Theme::RadiusButtonSmall,
                                            Theme::StrokeRegular, Theme::Border))
            {
                Theme::ResetRadius(namedRadius.name);
                SaveThemeColors();
            }
        }

        rowY += rowHeight;
    }

    // The corners' smoothing, last under the radii it shapes: a number from
    // 0 to 1 typed in its field, as a radius is.
    {
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        BendGUI::DrawText("CornerSmoothing", listX, baseline, bodyScale, Theme::TextLightGray);

        float fieldY = rowY + (rowHeight - fieldHeight) / 2.0f;
        bool isBeingEdited = BendGUI::IsInputActive(cornerSmoothingBuffer);
        if (!isBeingEdited)
        {
            char smoothingText[16];
            std::snprintf(smoothingText, sizeof(smoothingText), "%g", Theme::CornerSmoothing);
            cornerSmoothingBuffer = smoothingText;
        }
        BendGUI::DrawInput(fieldX, fieldY, fieldWidth, fieldHeight, cornerSmoothingBuffer, Theme::Button, Theme::TextLightGray,
                           Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border, "0 to 1", bodyScale);
        float typedSmoothing = 0.0f;
        if (isBeingEdited)
        {
            editedColorName = "cornerSmoothing";
            if (Theme::TryParsePoints(cornerSmoothingBuffer, typedSmoothing))
            {
                Theme::SetCornerSmoothing(typedSmoothing);
            }
        }

        if (Theme::IsCornerSmoothingChanged())
        {
            if (BendGUI::DrawButtonWithText(defaultX, fieldY, defaultWidth, fieldHeight, defaultLabel, Theme::Button,
                                            Theme::ButtonHover, Theme::TextLightGray, bodyScale, Theme::RadiusButtonSmall,
                                            Theme::StrokeRegular, Theme::Border))
            {
                Theme::ResetCornerSmoothing();
                SaveThemeColors();
            }
        }

        rowY += rowHeight;
    }

    // The button heights, under the radii, as the radii are: each by its
    // name, its height in points typed in its field.
    BendGUI::DrawText("Heights", listX,
                      BendGUI::GetCenteredTextBaseline(rowY + groupHeight - rowHeight * 0.5f, groupScale), groupScale,
                      Theme::TextGray);
    rowY += groupHeight;
    for (const Theme::NamedHeight& namedHeight : heights)
    {
        float height = *namedHeight.height;
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        BendGUI::DrawText(namedHeight.name, listX, baseline, bodyScale, Theme::TextLightGray);

        float fieldY = rowY + (rowHeight - fieldHeight) / 2.0f;
        std::string& buffer = heightBuffers[namedHeight.name];
        bool isBeingEdited = BendGUI::IsInputActive(buffer);
        if (!isBeingEdited)
        {
            char heightText[16];
            std::snprintf(heightText, sizeof(heightText), "%g", height);
            buffer = heightText;
        }
        BendGUI::DrawInput(fieldX, fieldY, fieldWidth, fieldHeight, buffer, Theme::Button, Theme::TextLightGray,
                           Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border, "points", bodyScale);
        float typedHeight = 0.0f;
        if (isBeingEdited)
        {
            editedColorName = std::string("height:") + namedHeight.name;
            if (Theme::TryParsePoints(buffer, typedHeight))
            {
                Theme::SetHeight(namedHeight.name, typedHeight);
            }
        }

        if (Theme::IsChanged(namedHeight))
        {
            if (BendGUI::DrawButtonWithText(defaultX, fieldY, defaultWidth, fieldHeight, defaultLabel, Theme::Button,
                                            Theme::ButtonHover, Theme::TextLightGray, bodyScale, Theme::RadiusButtonSmall,
                                            Theme::StrokeRegular, Theme::Border))
            {
                Theme::ResetHeight(namedHeight.name);
                SaveThemeColors();
            }
        }

        rowY += rowHeight;
    }

    // The spacings, under the heights, as the heights are: each by its
    // name, its length in points typed in its field.
    BendGUI::DrawText("Spacing", listX,
                      BendGUI::GetCenteredTextBaseline(rowY + groupHeight - rowHeight * 0.5f, groupScale), groupScale,
                      Theme::TextGray);
    rowY += groupHeight;
    for (const Theme::NamedSpacing& namedSpacing : spacings)
    {
        float spacing = *namedSpacing.spacing;
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        BendGUI::DrawText(namedSpacing.name, listX, baseline, bodyScale, Theme::TextLightGray);

        float fieldY = rowY + (rowHeight - fieldHeight) / 2.0f;
        std::string& buffer = spacingBuffers[namedSpacing.name];
        bool isBeingEdited = BendGUI::IsInputActive(buffer);
        if (!isBeingEdited)
        {
            char spacingText[16];
            std::snprintf(spacingText, sizeof(spacingText), "%g", spacing);
            buffer = spacingText;
        }
        BendGUI::DrawInput(fieldX, fieldY, fieldWidth, fieldHeight, buffer, Theme::Button, Theme::TextLightGray,
                           Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border, "points", bodyScale);
        float typedSpacing = 0.0f;
        if (isBeingEdited)
        {
            editedColorName = std::string("spacing:") + namedSpacing.name;
            if (Theme::TryParsePoints(buffer, typedSpacing))
            {
                Theme::SetSpacing(namedSpacing.name, typedSpacing);
            }
        }

        if (Theme::IsChanged(namedSpacing))
        {
            if (BendGUI::DrawButtonWithText(defaultX, fieldY, defaultWidth, fieldHeight, defaultLabel, Theme::Button,
                                            Theme::ButtonHover, Theme::TextLightGray, bodyScale, Theme::RadiusButtonSmall,
                                            Theme::StrokeRegular, Theme::Border))
            {
                Theme::ResetSpacing(namedSpacing.name);
                SaveThemeColors();
            }
        }

        rowY += rowHeight;
    }

    // The spacings made of the ones above, under them: each by the name the
    // editor calls it by, how it is made in grey, and its length in a box
    // where a field would be, with nothing to type in, following what it is
    // made of as that is typed. One that takes a count of gaps shows its
    // length for any: what each gap adds, times n, and what it starts at.
    for (const Theme::NamedDerivedSpacing& derivedSpacing : derivedSpacings)
    {
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        float nameWidth = BendGUI::GetTextWidth(derivedSpacing.name, bodyScale);
        BendGUI::DrawText(derivedSpacing.name, listX, baseline, bodyScale, Theme::TextLightGray);
        BendGUI::DrawText(derivedSpacing.formula, listX + nameWidth + Theme::TextInset, baseline, bodyScale,
                          Theme::TextGray);

        float fieldY = rowY + (rowHeight - fieldHeight) / 2.0f;
        BendGUI::DrawPanel(fieldX, fieldY, fieldWidth, fieldHeight, Theme::Background, Theme::RadiusButtonSmall,
                           Theme::StrokeRegular, Theme::Border);
        char spacingText[32];
        if (derivedSpacing.takesCount)
        {
            float start = derivedSpacing.spacing(0.0f);
            float perCount = derivedSpacing.spacing(1.0f) - start;
            std::snprintf(spacingText, sizeof(spacingText), "%gn + %g", perCount, start);
        }
        else
        {
            std::snprintf(spacingText, sizeof(spacingText), "%g", derivedSpacing.spacing(1.0f));
        }
        BendGUI::DrawText(spacingText, fieldX + Theme::TextInset, baseline, bodyScale, Theme::TextGray);

        rowY += rowHeight;
    }

    // Updates: first the version this editor is, its build number in grey
    // against the list's right edge (Constants::BuildVersion, the number its
    // folder's name carries), then Check for Updates against that edge in a
    // build that has a feed (UpdateService), and in grey that it is not in one
    // that has none; check_for_updates says why.
    BendGUI::DrawText("Updates", listX,
                      BendGUI::GetCenteredTextBaseline(rowY + groupHeight - rowHeight * 0.5f, groupScale), groupScale,
                      Theme::TextGray);
    rowY += groupHeight;
    {
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        BendGUI::DrawText("Version", listX, baseline, bodyScale, Theme::TextLightGray);

        std::string buildVersion = Constants::BuildVersion();
        std::string versionLabel = buildVersion.empty() ? std::string("Unknown") : buildVersion;
        float versionWidth = BendGUI::GetTextWidth(versionLabel, bodyScale);
        BendGUI::DrawText(versionLabel, listX + listWidth - versionWidth, baseline, bodyScale, Theme::TextGray);
        rowY += rowHeight;
    }
    {
        UpdateService& updates = *Contexts::Get<UpdateService>();
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        BendGUI::DrawText("Ghost Engine", listX, baseline, bodyScale, Theme::TextLightGray);

        if (updates.Unavailability().empty())
        {
            const char* checkLabel = "Check for Updates";
            float fieldY = rowY + (rowHeight - fieldHeight) / 2.0f;
            float buttonWidth = BendGUI::GetTextWidth(checkLabel, bodyScale) + 24.0f;
            if (BendGUI::DrawButtonWithText(listX + listWidth - buttonWidth, fieldY, buttonWidth, fieldHeight, checkLabel,
                                            Theme::Button, Theme::ButtonHover, Theme::TextLightGray, bodyScale,
                                            Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border))
            {
                std::string reason;
                updates.CheckNow(reason);
            }
        }
        else
        {
            const char* offLabel = "Not in this build";
            float offWidth = BendGUI::GetTextWidth(offLabel, bodyScale);
            BendGUI::DrawText(offLabel, listX + listWidth - offWidth, baseline, bodyScale, Theme::TextGray);
        }
        rowY += rowHeight;
    }

    // The credits, each a button against the list's right edge that opens
    // what it names: the licenses of everything that ships.
    BendGUI::DrawText("Credits", listX,
                      BendGUI::GetCenteredTextBaseline(rowY + groupHeight - rowHeight * 0.5f, groupScale), groupScale,
                      Theme::TextGray);
    rowY += groupHeight;
    struct CreditRow
    {
        const char* name;
        const char* label;
        Credit credit;
    };
    const CreditRow creditRows[] = {{"Licenses", "Third-party notices", Credit::Notices}};
    for (const CreditRow& creditRow : creditRows)
    {
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, bodyScale);
        BendGUI::DrawText(creditRow.name, listX, baseline, bodyScale, Theme::TextLightGray);

        float fieldY = rowY + (rowHeight - fieldHeight) / 2.0f;
        float buttonWidth = BendGUI::GetTextWidth(creditRow.label, bodyScale) + 24.0f;
        if (BendGUI::DrawButtonWithText(listX + listWidth - buttonWidth, fieldY, buttonWidth, fieldHeight, creditRow.label,
                                        Theme::Button, Theme::ButtonHover, Theme::TextLightGray, bodyScale,
                                        Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border))
        {
            std::string reason;
            OpenCredit(creditRow.credit, reason);
        }

        rowY += rowHeight;
    }
    BendGUI::EndScrollView();

    // The separator over the list's top, so a row scrolled under it is cut
    // at the line and never drawn across it.
    BendGUI::DrawSeparatorHorizontal(popupX, separatorY, popupWidth, Theme::StrokeRegular, Theme::Border);

    // The picker card, just left of its colour's swatch, inside the list.
    isScrollingToPickedColor = false;
    std::string pickedColorName = colorField.OpenId();
    Vector4 pickedColor;
    if (colorField.DrawCard(listX, listY, listBottom, pickedColor))
    {
        Theme::SetColor(pickedColorName, pickedColor);
    }
    if (colorField.FinishedEditing())
    {
        SaveThemeColors();
    }

    // A field let go of, or another one taken up: what it was typed to is kept.
    if (!lastEditedColorName.empty() && editedColorName != lastEditedColorName)
    {
        SaveThemeColors();
    }
    lastEditedColorName = editedColorName;

    if (pressedEscape && colorField.IsOpen())
    {
        colorField.Close();
        SaveThemeColors();
    }
    else if (pressedEscape || (clickedDim && !isPointerInPopup))
    {
        isSettingsOpen = false;
        colorField.Close();
        lastEditedColorName.clear();
        SaveThemeColors();
    }
}

void EditorUIHomeScene::DrawHome(int windowWidth, int windowHeight)
{
    BendGUI::DrawPanel(0, 0, windowWidth, windowHeight, Theme::Background);

    ProjectService& projectService = *Contexts::Get<ProjectService>();

    float columnWidth = std::min(460.0f, (float)windowWidth - 80.0f);
    float columnX = ((float)windowWidth - columnWidth) / 2.0f;
    float titleY = ContentTop() + 130.0f; // Clear the 52px window drag strip

    // While the shell's tab on Home starts the project it opens, that tab's
    // own process, Home says so (editor-tabs-shell.md D10).
    std::string openingTitle = Contexts::Get<TabService>()->HomeOpeningTitle();
    std::string title = openingTitle.empty() ? std::string("Ghost Engine") : "Opening " + openingTitle + "\xE2\x80\xA6";
    float titleWidth = BendGUI::GetTextWidth(title, 0.8f);
    BendGUI::DrawText(title, columnX + (columnWidth - titleWidth) / 2.0f, titleY, 0.8f, Theme::TextLightGray);

    float rowHeight = Theme::HeightButtonBig;
    float rowGap = 4.0f;
    float iconWidth = 14.0f;
    float iconHeight = 14.0f;

    static unsigned int newProjectIcon = 0;
    if (newProjectIcon == 0)
    {
        newProjectIcon = BendGUI::LoadIcon(Constants::IconNewProject);
    }
    static unsigned int openProjectIcon = 0;
    if (openProjectIcon == 0)
    {
        openProjectIcon = BendGUI::LoadIcon(Constants::IconOpenProject);
    }

    // A folder chosen with Open Project on an earlier frame: entered before
    // anything is drawn, as a clicked row is.
    if (OpenChosenFolder())
    {
        return;
    }

    // Two ways in, side by side: make a project here, or open one that is a
    // folder anywhere on disk — a game kept in a repository of its own — with
    // the system's folder picker. Either way it is listed below from then on.
    float createY = titleY + 40.0f;
    float rowY = createY + rowHeight + rowGap;
    // As far apart as the rows below them are from them and from each other.
    float buttonGap = rowGap;
    float buttonWidth = (columnWidth - buttonGap) / 2.0f;
    float openX = columnX + buttonWidth + buttonGap;

    // Saved projects, newest first, one row gap below New Project like between rows
    // The list runs to the window's bottom edge; scrolled to its end, the last
    // row stops listBottomPadding above it. Scrolled up, its rows go on behind
    // the two buttons, which are drawn over them, and are cut at their middle, so none
    // shows above it. The cut's corners are round, half a row high, so a row's
    // sides end where the button's bottom edge does rather than running up
    // beside the button's curve to a sharp point.
    float listY = rowY;
    float scrollTop = createY + rowHeight / 2.0f;
    float listCornerRadius = rowHeight / 2.0f;
    float scrollHeight = std::max((float)windowHeight - scrollTop, 0.0f);
    float listBottomPadding = 40.0f;
    int projectToOpen = -1;

    if (projectService.savedProjects.empty())
    {
        std::string emptyText = "No projects yet";
        float emptyWidth = BendGUI::GetTextWidth(emptyText, 0.45f);
        BendGUI::DrawText(emptyText, columnX + (columnWidth - emptyWidth) / 2.0f, listY + 30.0f, 0.45f, Theme::TextGray);
    }
    else
    {
        DrawProjectList(columnX, columnWidth, listY, scrollTop, scrollHeight, rowHeight, rowGap, listBottomPadding,
                        projectToOpen);
    }

    // Once a row starts under New Project, the top of the list darkens: the
    // button's soft shadow, below where the list is cut.
    DrawListEdgeShadow(columnX, columnWidth, createY, rowHeight, scrollTop, scrollHeight, listCornerRadius,
                       -projectListScrollY - rowGap);

    // A button of the pair: its icon and label centred in it together.
    auto drawHomeButton = [&](float buttonX, unsigned int icon, const std::string& label, Vector4 labelColor)
    {
        bool clicked = BendGUI::DrawButton(buttonX, createY, buttonWidth, rowHeight, Theme::Button, Theme::ButtonHover,
                                           Theme::RadiusButtonBig, Theme::StrokeRegular, Theme::Border);
        float labelWidth = BendGUI::GetTextWidth(label, Theme::LabelScale);
        float spacing = 8.0f;
        float layoutStartX = buttonX + (buttonWidth - (iconWidth + spacing + labelWidth)) / 2.0f;
        BendGUI::DrawIcon(icon, layoutStartX, createY + (rowHeight - iconHeight) / 2.0f, iconWidth, iconHeight,
                          labelColor);
        BendGUI::DrawText(label, layoutStartX + iconWidth + spacing,
                          BendGUI::GetCenteredTextBaseline(createY + rowHeight / 2.0f, Theme::LabelScale),
                          Theme::LabelScale, labelColor);
        return clicked;
    };

    std::string createLabel = "New Project";
    bool createClicked = drawHomeButton(columnX, newProjectIcon, createLabel, Theme::TextLightGray);

    // The Open Project button says what it is waiting for, or why the folder
    // chosen last did not open.
    std::string openLabel = "Open Project";
    Vector4 openLabelColor = Theme::TextLightGray;
    if (Contexts::Get<TabService>()->IsChoosingFolder())
    {
        openLabel = "Choosing…";
        openLabelColor = Theme::TextGray;
    }
    else if (!openFailure.empty() && Time::TotalTime() < openFailureUntil)
    {
        openLabel = openFailure;
        openLabelColor = Theme::AppSign;
    }
    bool openClicked = drawHomeButton(openX, openProjectIcon, openLabel, openLabelColor);

    TabService* tabs = Contexts::Get<TabService>();
    if (createClicked && tabs->IsShell())
    {
        // In the shell a tab on Home is no process: the project is made, and
        // opened in that tab's own process, started in its place (D10).
        long started = 0;
        std::string error;
        if (!tabs->OpenFromHome(std::string(), createLabel, started, error))
        {
            LogService::Log("[Home] New Project: " + error);
        }
        return;
    }
    if (createClicked)
    {
        projectService.CreateProject(createLabel);
        EnterProject();
        return;
    }

    if (openClicked && !Contexts::Get<TabService>()->IsChoosingFolder())
    {
        std::string reason;
        if (!ChooseProjectToOpen(reason))
        {
            LogService::Log("[Home] Could not show the folder picker: " + reason);
        }
    }

    // Act only after the list is drawn: opening mutates savedProjects. A
    // delete waits for the card, drawn over the list from the next frame. A
    // project open in another tab of this window is shown there instead, and
    // one open in another window is not opened twice (editor-tabs.md D6).
    if (projectToOpen >= 0 && (size_t)projectToOpen < projectService.savedProjects.size() &&
        IsOpenElsewhere(projectService.savedProjects[(size_t)projectToOpen].directory))
    {
        projectToOpen = -1;
    }
    if (projectToOpen >= 0 && tabs->IsShell() && (size_t)projectToOpen < projectService.savedProjects.size())
    {
        long started = 0;
        std::string error;
        if (!tabs->OpenFromHome(projectService.savedProjects[(size_t)projectToOpen].directory, std::string(), started, error))
        {
            LogService::Log("[Home] " + error);
        }
        return;
    }
    if (projectToOpen >= 0 && projectService.OpenProject((size_t)projectToOpen))
    {
        EnterProject();
    }
}

void EditorUIHomeScene::DrawProjectList(float columnX, float columnWidth, float listY, float scrollTop, float scrollHeight,
                                        float rowHeight, float rowGap, float listBottomPadding, int& outProjectToOpen)
{
    ProjectService& projectService = *Contexts::Get<ProjectService>();
    float iconWidth = 14.0f;
    float iconHeight = 14.0f;

    // The content starts where the first row does, the gap under New Project
    // included, so a list scrolled to its top looks as it always did.
    float contentHeight = (listY - scrollTop) + projectService.savedProjects.size() * (rowHeight + rowGap) + listBottomPadding;
    BendGUI::BeginScrollView(columnX, scrollTop, columnWidth, scrollHeight, projectListScrollY, contentHeight);
    // Cut with corners half a row high, as DrawHome explains. Only the top is
    // cut round: the clip runs past the window's bottom by its corner, so rows
    // leave through the window's edge whole and the scroll view cuts them flat.
    float listCornerRadius = rowHeight / 2.0f;
    BendGUI::BeginRoundedClip(columnX, scrollTop, columnWidth, scrollHeight + listCornerRadius, listCornerRadius);

    // A row under New Project is seen, not touched: the button takes the pointer there.
    bool isPointerBelowCreate = uiSvc->currentMouseY >= listY;
    float rowY = listY + projectListScrollY;
    drawnRows = nlohmann::json::array();

    auto now = std::chrono::steady_clock::now();
    for (int index = (int)projectService.savedProjects.size() - 1; index >= 0; --index)
    {
        const ProjectService::SavedProject& project = projectService.savedProjects[index];

        // A row the list does not show is only listed: nothing of it is
        // asked or drawn (M4 (4), C6).
        if (rowY + rowHeight < scrollTop || rowY > scrollTop + scrollHeight)
        {
            drawnRows.push_back({{"title", project.title},
                                 {"directory", project.directory},
                                 {"rect", {columnX, rowY, columnWidth, rowHeight}},
                                 {"flow", Contexts::Get<TabService>()->FlowOfProject(project.directory)},
                                 {"shown", false}});
            rowY += rowHeight + rowGap;
            continue;
        }

        // A project whose game cannot be opened — a module that was moved, or
        // one built against another engine — is listed but not offered. Hiding
        // someone's project because its game is missing is worse than showing it
        // and letting them delete it, which is the only thing left to do with it.
        //
        // A project the editor builds itself is always offered: its module is
        // built on the way in, and why it could not be is said there.
        OpenableRow& openable = openableRows[project.directory];
        if (openable.askedAt == std::chrono::steady_clock::time_point() ||
            now - openable.askedAt >= std::chrono::seconds(2))
        {
            ProjectBuilder::Project buildable{project.directory, project.module, project.build};
            openable.canOpen = ProjectBuilder::IsBuiltByEditor(buildable) ||
                               GameLoader::CanOpen(ProjectService::ModulePathOf(project));
            openable.askedAt = now;
        }
        bool canOpen = openable.canOpen;
        bool rowClicked = false;
        if (canOpen)
        {
            rowClicked = BendGUI::DrawButton(columnX, rowY, columnWidth, rowHeight, Theme::Background, Theme::Button, Theme::RadiusButtonBig, Theme::StrokeRegular, Theme::Border);
        }
        else
        {
            BendGUI::DrawPanel(columnX, rowY, columnWidth, rowHeight, Theme::Background, 16.0f, Theme::StrokeRegular, Theme::Border);
        }

        BendGUI::DrawText(project.title, columnX + Theme::TextInset, BendGUI::GetCenteredTextBaseline(rowY + rowHeight / 2.0f, Theme::LabelScale), Theme::LabelScale, canOpen ? Theme::TextLightGray : Theme::TextGray);

        // A project open in a tab of this window, with something waiting or
        // failed on its map, says so here as its tab does (project-flow.md
        // M3 b): the ring's dot and the map's line, at the row's right, left
        // of where its delete button comes on hover.
        nlohmann::json flow = Contexts::Get<TabService>()->FlowOfProject(project.directory);
        std::string ring = flow.value("ring", std::string());
        if (!ring.empty())
        {
            const float flowWordScale = 0.36f;
            std::string summary = flow.value("summary", std::string());
            float summaryWidth = BendGUI::GetTextWidth(summary, flowWordScale);
            float summaryX = columnX + columnWidth - rowHeight - summaryWidth;
            float centreY = rowY + rowHeight / 2.0f;
            BendGUI::DrawText(summary, summaryX, BendGUI::GetCenteredTextBaseline(centreY, flowWordScale), flowWordScale,
                              Theme::TextGray);
            BendGUI::DrawPanel(summaryX - 13.0f, centreY - 3.5f, 7.0f, 7.0f,
                               ring == "failed" ? Theme::StatusDown : Theme::StatusWaiting, 3.5f);
        }
        drawnRows.push_back({{"title", project.title},
                             {"directory", project.directory},
                             {"rect", {columnX, rowY, columnWidth, rowHeight}},
                             {"flow", flow},
                             {"shown", true}});

        // Asked of BendGUI, so a popup over the row hides the delete button.
        bool isRowHovered = BendGUI::IsPointerOver(columnX, rowY, columnWidth, rowHeight) && isPointerBelowCreate;
        // The row the delete card asks about keeps its button up under the
        // card, and tells the card where it is.
        bool isAskedAbout = !projectDirectoryToDelete.empty() && project.directory == projectDirectoryToDelete;
        if (isRowHovered || isAskedAbout)
        {
            float deleteButtonHeight = Theme::HeightButtonSmall;
            float deleteButtonWidth = deleteButtonHeight;
            // As far in from the row's right edge as from its top and bottom.
            float deleteButtonInset = (rowHeight - deleteButtonHeight) / 2.0f;
            float deleteButtonX = columnX + columnWidth - deleteButtonWidth - deleteButtonInset;
            float deleteButtonY = rowY + deleteButtonInset;

            bool deleteClicked = BendGUI::DrawButton(deleteButtonX, deleteButtonY, deleteButtonWidth, deleteButtonHeight, isAskedAbout ? Theme::ButtonHover : Theme::Button, Theme::ButtonHover, Theme::RadiusButton, 0.0f, Theme::Background);

            static unsigned int deleteIcon = 0;
            if (deleteIcon == 0)
            {
                deleteIcon = BendGUI::LoadIcon(Constants::IconDeleteProject);
            }

            BendGUI::DrawIcon(deleteIcon, deleteButtonX + (deleteButtonWidth - iconWidth) / 2.0f, deleteButtonY + (deleteButtonHeight - iconHeight) / 2.0f, iconWidth, iconHeight, Theme::TextLightGray);

            if (isAskedAbout)
            {
                deleteAnchorLeft = deleteButtonX;
                deleteAnchorCenterY = deleteButtonY + deleteButtonHeight / 2.0f;
            }

            if (deleteClicked)
            {
                // Deleting sits on top of the row, so it wins over opening.
                rowClicked = false;
                AskToDeleteProject(project.directory);
            }
        }

        if (rowClicked && isPointerBelowCreate)
        {
            outProjectToOpen = index;
        }

        rowY += rowHeight + rowGap;
    }

    BendGUI::EndRoundedClip();
    BendGUI::EndScrollView();

    // Once a row runs past the window's bottom, the bottom of the list darkens
    // as its top does under New Project: the shadow of a row just below it.
    float listBottom = scrollTop + scrollHeight;
    float hiddenBelow = (contentHeight - listBottomPadding) + projectListScrollY - scrollHeight;
    DrawListEdgeShadow(columnX, columnWidth, listBottom, rowHeight, scrollTop, scrollHeight, listCornerRadius,
                       hiddenBelow);
}

bool EditorUIHomeScene::IsOpenElsewhere(const std::string& directory)
{
    TabService* tabs = Contexts::Get<TabService>();
    int holderPort = 0;
    bool isHolderInWindow = false;
    long holder = tabs->ProjectOpenElsewhere(directory, holderPort, isHolderInWindow);
    if (holder == 0)
    {
        return false;
    }
    std::string error;
    if (isHolderInWindow && tabs->SelectTab(holder, error))
    {
        LogService::Log("[Home] " + directory + " is open in another tab; that tab is shown.");
        return true;
    }
    LogService::Log("[Home] " + directory + " is open in another editor (pid " + std::to_string(holder) + ").");
    tabs->ShowNotice("That project is open in another editor window.");
    return true;
}

bool EditorUIHomeScene::ChooseProjectToOpen(std::string& outReason)
{
    openFailure.clear();
    return Contexts::Get<TabService>()->BeginChoosingFolder("Choose a project's folder: the one holding its project.json.",
                                                 outReason);
}

bool EditorUIHomeScene::OpenChosenFolder()
{
    std::string folder;
    if (Contexts::Get<TabService>()->TakeFolderChoice(folder) != LocalDataService::FolderChoice::Chosen)
    {
        return false;
    }

    if (IsOpenElsewhere(folder))
    {
        return false;
    }
    TabService* tabs = Contexts::Get<TabService>();
    if (tabs->IsShell())
    {
        // Opened in the tab on Home's own process (D10).
        long started = 0;
        std::string error;
        if (!std::filesystem::exists(std::filesystem::u8path(folder) / "project.json"))
        {
            LogService::Log("[Home] Open Project: " + folder + " holds no project.json, so it is not a project.");
            openFailure = "No project.json there";
            openFailureUntil = Time::TotalTime() + 4.0f;
            return false;
        }
        if (!tabs->OpenFromHome(folder, std::string(), started, error))
        {
            LogService::Log("[Home] Open Project: " + error);
            return false;
        }
        LogService::Log("[Home] Open Project: " + folder + ", in a tab of its own.");
        return true;
    }
    if (!Contexts::Get<ProjectService>()->OpenProjectAt(folder))
    {
        LogService::Log("[Home] Open Project: " + folder + " holds no project.json, so it is not a project.");
        openFailure = "No project.json there";
        openFailureUntil = Time::TotalTime() + 4.0f;
        return false;
    }

    LogService::Log("[Home] Open Project: " + folder);
    EnterProject();
    return true;
}

void EditorUIHomeScene::EnterProject()
{
    // The picker's answer is Home's: a project entered another way closes it.
    Contexts::Get<TabService>()->StopChoosingFolder();

    // Never carry a running simulation across a project switch.
    ui.GetProjectScene().StopPlayMode();

    ui.GetProjectScene().OpenProjectGame();

    ui.SetScene(EditorScene::Project);
}
