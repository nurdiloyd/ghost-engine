#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"
#include "BendGUI.h"
#include "Contexts/Editor/UI/EditorUI.h"
#include "Contexts/Editor/UI/Scenes/ExportScene/EditorUIExportScene.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Services/FrameTiming.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Rotation.h"
#include <algorithm>
#include <functional>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <stdexcept>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include "Contexts/Contexts.h"
#include "Contexts/Editor/AI/AIService.h"
#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/Builder/UnbuiltGame.h"
#include "Contexts/Services/WindowService.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/PhysicsWorld.h"
#include "Contexts/Game/GameLoader.h"
#include "Contexts/Game/RenderTiming.h"
#include "Contexts/Game/SceneParser.h"
#include "Contexts/Services/AgentServer.h"
#include "Contexts/Services/RayTracingService.h"
#include "Infrastructure/Audio/AudioService.h"
#include <nlohmann/json.hpp>
#include "Infrastructure/Time.h"
#include "Infrastructure/Input.h"
#include "Infrastructure/Bridges/IGLBridge.h"

#include "Contexts/Editor/Services/LocalDataService.h"
#include "Contexts/Services/ScreenRecorder.h"
#include "Infrastructure/Constants.h"
using json = nlohmann::json;

static json g_backupState;

// What a build under way says: how many of its files have compiled while it
// compiles (parallel-project-builds.md M3), and only that it is building while
// it hashes, links or runs a project's own build.
static std::string BuildingLabel(ProjectBuilder* builder)
{
    size_t finished = 0;
    size_t needed = 0;
    if (builder->CompileProgress(finished, needed) && finished < needed)
    {
        return "Building " + std::to_string(finished) + "/" + std::to_string(needed) + "...";
    }
    return "Building...";
}

// How long a build runs before the build popup says so: a module the cache
// already has is found in a frame or two, and a popup for that would only
// flash. Wall-clock time, not the frame clock, which counts a long frame as a
// short one.
static const auto kBuildPopupDelay = std::chrono::milliseconds(300);

EditorUIProjectScene::EditorUIProjectScene(EditorUI& in_ui) : AEditorUIScene(in_ui) 
{ 
    WindowService* winSvc = Contexts::Get<WindowService>();
    window = winSvc->GetNativeWindow();
    uiSvc = Contexts::Get<UIService>();

    RegisterCommands();
    BindKeys();
}

void EditorUIProjectScene::DrawScene(int win_w, int win_h)
{
    int topPanelHeight = (int)std::round(TopPanelHeight());

    // The Scene view is worked in, so it gets the side panel, floating over the
    // right of the viewport rather than taking a column from it. The Game view
    // is looked at, and keeps the whole window until the chat column comes back
    // to claim it.
    int sidePanelWidth = 0;
    if (Contexts::Get<GameHost>()->ActiveView() == GameView::Scene)
    {
        sidePanelWidth = std::min(320, win_w / 3);
    }

    int gamePanelWidth = GamePanelWidth(win_w);

    UpdateBuildPopup();

    // Taken once, because the Adjust button below can open the popup halfway
    // through the frame, and it is drawn from the next one. The build popup
    // gives way to the Adjust one, which the user asked for.
    bool isAdjustPopupShown = isAdjustPopupOpen;
    bool isExportPopupShown = isExportPopupOpen && !isAdjustPopupShown;
    bool isPaletteShown = ui.commandPalette.IsOpen() && !isAdjustPopupShown && !isExportPopupShown;
    bool isBuildPopupShown = isBuildPopupOpen && !isAdjustPopupShown && !isExportPopupShown && !isPaletteShown;

    // Behind the popup the editor is drawn as it is but answers to nothing: no
    // widget — each popup is drawn in a layer covering the window, at the end
    // of this function — and no shortcut either, since a W typed at the popup
    // is not the gizmo's.
    if (isAdjustPopupShown || isExportPopupShown || isBuildPopupShown || isPaletteShown)
    {
        ReadEditorShortcuts(false);
    }
    else
    {
        ReadEditorShortcuts();
    }
    // The chat's own keys, the user's alone (EditorUI::TakeChatToggleKey).
    // Cmd+L goes through toggle_chat, so it is logged as any key's command
    // is; Escape closes the chat only when no popup it would close is up.
    bool isChatTogglePressed = ui.TakeChatToggleKey();
    bool isChatClosePressed = ui.TakeChatCloseKey();
    if (isChatTogglePressed && !isChatPanelVisible)
    {
#ifdef __APPLE__
        const char* chatKeyLabel = "key Cmd+L";
#else
        const char* chatKeyLabel = "key Ctrl+L";
#endif
        Contexts::Get<CommandRegistry>()->Execute("toggle_chat", nlohmann::json::object(), chatKeyLabel);
    }
    else if (isChatClosePressed && isChatCardShown && !IsModalOpen())
    {
        Contexts::Get<CommandRegistry>()->Execute("toggle_chat", nlohmann::json{{"show", false}}, "key Escape");
    }

    // A module built since the last frame takes the viewport before anything
    // is drawn of the one it replaces.
    CollectProjectBuild();

    // A gizmo drag that ended since the last frame becomes a step of authoring
    // here, where the history and the saving live.
    std::string draggedObject;
    ObjectTransform draggedBefore;
    ObjectTransform draggedAfter;
    if (Contexts::Get<GameHost>()->TakeCompletedDrag(draggedObject, draggedBefore, draggedAfter))
    {
        CommitTransformEdit(draggedObject, draggedBefore, draggedAfter);
    }

    // A viewport that fills its column reaches the window's top, under the
    // top bar's card, as it reaches under the side panel's; the Game view's
    // frame stays below the bar.
    bool isViewportUnderBar = (ActiveViewportShape() != ViewportShape::Frame);
    if (IsMapDrawn())
    {
        // The project's map in place of the viewport and the column
        // (project-flow.md M1 c), the game drawn only into its card now and
        // then; the whole window is the map's, none of it the game's. A
        // workspace growing out of its node, or going back into it, is
        // drawn over it (M2 c).
        {
            FrameTiming::Section mapSection("project: map");
            DrawProjectFlow(win_w, win_h);
            DrawFlowTransition(win_w, win_h);
        }
        sidePanelCards.push_back({0.0f, 0.0f, (float)win_w, (float)win_h});
    }
    else if (IsGameMapDrawn())
    {
        // The Game's own map in the viewport's place (project-flow.md D16):
        // the game drawn only into its Scene card now and then, the viewport
        // growing out of that card or going back into it over the map.
        BendGUI::DrawPanel(0.0f, 0.0f, (float)win_w, (float)win_h, Theme::Background);
        DrawGameMap(win_w, win_h, TopBarCardBottom());
        DrawFlowTransition(win_w, win_h);
        sidePanelCards.push_back({0.0f, 0.0f, (float)win_w, (float)win_h});
    }
    else if (!isChatPanelVisible && sidePanelWidth > 0 && modelling.isOpen)
    {
        // The Modelling workspace draws the game only on its model stage,
        // at the step card's top or over the map (project-flow.md M5 c, M6 c).
        BendGUI::DrawPanel(0.0f, 0.0f, (float)win_w, (float)win_h, Theme::Background);
    }
    else
    {
        FrameTiming::Section gamePanelSection("project: game picture");
        DrawGamePanel(0, gamePanelWidth, win_h, isViewportUnderBar ? 0 : topPanelHeight);
    }

    if (IsMapDrawn() || IsGameMapDrawn())
    {
    }
    else if (isChatPanelVisible)
    {
        int mainPanelWidth = std::max(win_w - gamePanelWidth, 0); // Chat space
        FrameTiming::Section workspaceSection("project: chat column");
        DrawMainWorkspace(gamePanelWidth, mainPanelWidth, win_h, topPanelHeight);
    }
    else if (sidePanelWidth > 0 && modelling.isOpen)
    {
        // The Modelling workspace takes the window over the model stage: the
        // maps of nodes and the step's card (project-flow.md M6 a to c).
        FrameTiming::Section modellingSection("project: modelling");
        DrawModellingWorkspace(win_w, win_h, (int)TopBarCardBottom());
    }
    else if (sidePanelWidth > 0)
    {
        FrameTiming::Section sidePanelSection("project: side panel");
        DrawSidePanel(win_w - sidePanelWidth, sidePanelWidth, win_h, (int)TopBarCardBottom());
        DrawObjectMenu(win_w, win_h);
    }
    // Its readings come in whether it is drawn or not, so a Game view between
    // finds it current.
    {
        FrameTiming::Section readingsSection("project: modelling readings");
        UpdateModellingReadings();
    }
    // The project's map, from what was read (project-flow.md M1 b), and the
    // game's run measured by this frame (M4 c).
    {
        FrameTiming::Section flowSection("project: map facts");
        MeasureGameRun();
        UpdateProjectFlow();
    }
    // The chat is a popup at the bottom middle of the window, over everything —
    // drawn last, below — and not a modal: the editor around it still
    // answers.
    bool isChatPopupShown = isChatCardShown && !isChatPanelVisible;
    ChatPopupRect chatPopup = PlaceChatPopup(win_w, win_h);
    // With no Hierarchy there is no row for the menu to be about, and a popup
    // or the palette over the window takes the keys and the pointer from it.
    if (isChatPanelVisible || sidePanelWidth == 0 || modelling.isOpen || IsModalOpen() || IsFlowShown())
    {
        isObjectMenuOpen = false;
    }
    // Every frame, drawn or not, so a press is told from a button held since
    // the Hierarchy was last on screen.
    wasRightDownForObjectMenu = Input::Editor::IsMouseDown(MouseButton::Right);
    wasLeftDownForObjectMenu = Input::Editor::IsMouseDown(MouseButton::Left);

    // Over the viewport, beside the side panel rather than under it; not
    // over a modelling picture opened there.
    bool isModellingPictureOpen = modelling.isOpen && modelling.hasOpenPicture && !isChatPanelVisible;
    // Not in the Modelling workspace either, whose cards cover the stage
    // (project-flow.md M5 a).
    bool isModellingWorkspace = modelling.isOpen && sidePanelWidth > 0 && !isChatPanelVisible;
    if (dynamic_cast<UnbuiltGame*>(Contexts::Get<GameHost>()->ActiveGame()) != nullptr && !isModellingPictureOpen &&
        !IsFlowShown() && !isModellingWorkspace)
    {
        float noticeRight = gameViewport.panelX + gameViewport.panelWidth;
        if (!isChatPanelVisible && sidePanelWidth > 0)
        {
            noticeRight = std::min(noticeRight, static_cast<float>(win_w - sidePanelWidth));
        }
        DrawUnbuiltNotice(gameViewport.panelX, noticeRight, gameViewport.panelY, gameViewport.panelHeight);
    }

    // What the cards cover of the viewport is theirs: GameHost reads the
    // pointer after this frame's drawing, against the list as it stands now.
    // So is the agent status dot's square, which a click opens the palette
    // from (EditorUI::DrawAgentStatusButton) rather than picks or orbits.
    sidePanelCards.push_back({0.0f, (float)win_h - EditorUI::AgentStatusSize(), EditorUI::AgentStatusSize(),
                              EditorUI::AgentStatusSize()});
    // The top bar's card too, drawn below but over the viewport all the same.
    // The window drag strip takes the band around it (EditorUI::OperateDrag).
    sidePanelCards.push_back({Theme::WindowPadding(), TopBarCardTop(), TopBarCardRight((float)win_w) - Theme::WindowPadding(),
                              TopBarCardHeight()});
    // And the window's own buttons in its corner, where the editor draws them.
    if (WindowControlsWidth() > 0.0f)
    {
        sidePanelCards.push_back({(float)win_w - WindowControlsWidth(), 0.0f, WindowControlsWidth(), WindowControlsHeight()});
    }
    // And the chat's, drawn last but over the viewport like the rest.
    if (isChatPopupShown)
    {
        sidePanelCards.push_back({chatPopup.x, chatPopup.y, chatPopup.width, chatPopup.height});
    }
    // And a small node's card where it stood last frame (project-flow.md M2 b).
    bool isFlowCardShown = !flow.card.empty() && !IsModalOpen() && !flow.transition.isRunning;
    if (isFlowCardShown && flow.cardRect.z > 0.0f)
    {
        sidePanelCards.push_back({flow.cardRect.x, flow.cardRect.y, flow.cardRect.z, flow.cardRect.w});
    }
    Contexts::Get<GameHost>()->SetViewportCovers(sidePanelCards);
    sidePanelCards.clear();

    {
        FrameTiming::Section topBarSection("project: top bar");
        DrawTopToolbar(win_w, topPanelHeight, isViewportUnderBar, gamePanelWidth);
        DrawSeperators(win_w, win_h, topPanelHeight, gamePanelWidth);
    }

    // A small node's card, over the map or the workspace and under its bar's
    // dot, below the popups (project-flow.md M2 b).
    if (isFlowCardShown)
    {
        FrameTiming::Section flowCardSection("project: node card");
        DrawFlowNodeCard(win_w, win_h);
    }
    else
    {
        flow.cardRect = glm::vec4(0.0f);
        flow.cardAction = glm::vec4(0.0f);
    }

    // From the next frame on, not this one: the release that clicked the
    // Adjust button would otherwise also be a click on the dim outside the
    // popup, and close it as it opened.
    // Each in a layer of its own that covers the whole window.
    FrameTiming::BeginSection("project: popups");
    if (isAdjustPopupShown)
    {
        BendGUI::BeginLayer("editor.adjust");
        BendGUI::OccupyRect(0.0f, 0.0f, (float)win_w, (float)win_h);
        DrawAdjustPopup(win_w, win_h);
        BendGUI::EndLayer();
    }
    else if (isExportPopupShown)
    {
        BendGUI::BeginLayer("editor.export-popup");
        BendGUI::OccupyRect(0.0f, 0.0f, (float)win_w, (float)win_h);
        DrawExportPopup(win_w, win_h);
        BendGUI::EndLayer();
    }
    else if (isPaletteShown)
    {
        ui.commandPalette.Draw(win_w, win_h);
    }
    else if (isBuildPopupShown)
    {
        BendGUI::BeginLayer("editor.build-popup");
        BendGUI::OccupyRect(0.0f, 0.0f, (float)win_w, (float)win_h);
        DrawBuildPopup(win_w, win_h);
        BendGUI::EndLayer();
    }
    FrameTiming::EndSection();

    // Last, so it is above everything, a build's popup and the palette
    // included: the chat is where the developer watches the Architect's turn,
    // and its turn builds. Its own layer covers only its rectangle. Inside it,
    // the chat layer's input: the user's pointer and keys, whoever drives the
    // rest (input-layers.md), and no agent's.
    if (isChatPopupShown)
    {
        FrameTiming::Section chatSection("project: chat");
        BendGUI::BeginLayer("editor.chat");
        BendGUI::OccupyRect(chatPopup.x, chatPopup.y, chatPopup.width, chatPopup.height);
        BendGUI::BeginInputSource(BendGUI::SecondInputSource);
        DrawChatCard(chatPopup.x, chatPopup.y, chatPopup.width, chatPopup.y + chatPopup.height);
        BendGUI::EndInputSource();
        BendGUI::EndLayer();
        // Its card is already among the covers above; not again next frame.
        sidePanelCards.clear();
    }

    // A debug card over everything, while show_curve_test has it shown.
    DrawCurveTest();
}

EditorUIProjectScene::ChatPopupRect EditorUIProjectScene::PlaceChatPopup(int win_w, int win_h) const
{
    // Wide enough to read, never wider or taller than the window leaves,
    // centred across it and resting on its bottom edge, a margin above it —
    // and below the top bar.
    ChatPopupRect rect;
    float margin = Theme::WindowPadding();
    rect.width = std::min(560.0f, std::max((float)win_w - margin * 2.0f, 0.0f));
    float lowestTop = TopBarCardBottom() + Theme::PanelGap;
    rect.height = std::min(std::max(420.0f, (float)win_h * 0.7f), (float)win_h - lowestTop - margin);
    rect.height = std::max(rect.height, 0.0f);
    rect.x = ((float)win_w - rect.width) * 0.5f;
    rect.y = std::max((float)win_h - margin - rect.height, lowestTop);
    return rect;
}

bool EditorUIProjectScene::IsModalOpen() const
{
    return isAdjustPopupOpen || isExportPopupOpen || isBuildPopupOpen || ui.commandPalette.IsOpen();
}

int EditorUIProjectScene::GamePanelWidth(int win_w) const
{
    // With the chat column hidden the viewport is the whole window, the side
    // panel's cards over it. With it shown the chat keeps a column of its own
    // and the viewport takes the rest; the 16:9 frame fits itself into
    // whatever that is.
    if (!isChatPanelVisible)
    {
        return win_w;
    }
    int chatColumnWidth = std::min(360, win_w / 2);
    return std::max(win_w - chatColumnWidth, 0);
}

ViewportShape EditorUIProjectScene::ActiveViewportShape() const
{
    // What shape the viewport takes does not depend on which project is
    // open: the Game view is a 16:9 screen, inset on a rounded surface with
    // a frame around it, and the Scene view is the whole column, square to
    // the edges, with the side panel's cards over it. The game is
    // asked because IGame::Shape is where a game that cannot live in the
    // frame would say so, and it answers the editor's own default
    // (DefaultViewportShape) until one does.
    GameHost* gameHost = Contexts::Get<GameHost>();
    IGame* activeGame = gameHost->ActiveGame();
    GameView activeView = gameHost->ActiveView();
    return (activeGame != nullptr) ? activeGame->Shape(activeView) : DefaultViewportShape(activeView);
}

float EditorUIProjectScene::FrameBottomMargin()
{
    // The dot's square stands where it does on every screen, so it does not
    // move as the views are switched; the frame ends where the square begins.
    if (Contexts::Get<AgentServer>()->GetListenState() == AgentServer::ListenState::NotBuilt)
    {
        return Theme::WindowPadding();
    }
    return std::max(Theme::WindowPadding(), EditorUI::AgentStatusSize());
}

void EditorUIProjectScene::SnapWindowSize(float& width, float& height, bool widthMoved, bool heightMoved) const
{
    if (ActiveViewportShape() != ViewportShape::Frame)
    {
        return;
    }

    // The frame fills its column when what is left of the column inside the
    // margins is 16:9: (column - 2 margins) : (height - top bar - the bottom
    // margin), the frame having no margin of its own under the top bar.
    float frameInset = Theme::WindowPadding() * 2.0f;
    float bottomMargin = FrameBottomMargin();
    float snappedWidth = width;
    float snappedHeight = height;
    if (heightMoved)
    {
        float columnWidth = static_cast<float>(GamePanelWidth(static_cast<int>(std::lround(width))));
        float frameHeight = (columnWidth - frameInset) * GameViewAspectHeight / GameViewAspectWidth;
        snappedHeight = std::round(frameHeight + TopPanelHeight() + bottomMargin);
    }
    else if (widthMoved)
    {
        float frameWidth = (height - TopPanelHeight() - bottomMargin) * GameViewAspectWidth / GameViewAspectHeight;
        int columnWidth = static_cast<int>(std::lround(frameWidth + frameInset));
        // GamePanelWidth turned back: the chat column is half a window
        // narrower than 720 points and 360 points of a wider one, so a column
        // under 360 is half its window and one over it is 360 short of it.
        int windowWidth = columnWidth;
        if (isChatPanelVisible)
        {
            windowWidth = (columnWidth < 360) ? columnWidth * 2 : columnWidth + 360;
        }
        snappedWidth = static_cast<float>(windowWidth);
    }

    if (std::fabs(snappedWidth - width) <= kWindowSnapDistance && std::fabs(snappedHeight - height) <= kWindowSnapDistance)
    {
        width = snappedWidth;
        height = snappedHeight;
    }
}

bool EditorUIProjectScene::IsOverWindowDragArea(double pointerX, double pointerY, int windowWidth, float stripHeight)
{
    float cardLeft = Theme::WindowPadding();
    float cardRight = TopBarCardRight((float)windowWidth);
    return pointerX >= cardLeft && pointerX <= cardRight && pointerY >= TopBarCardTop() && pointerY <= TopBarCardBottom();
}

bool EditorUIProjectScene::CanDragWindow(int win_w)
{
    // A popup starts below the top bar, and what it dims there takes no press,
    // so the whole bar drags the window while one is up.
    if (isAdjustPopupOpen || isExportPopupOpen || isBuildPopupOpen)
    {
        return true;
    }

    return !(isHomeBtnHovered || isAdjustButtonHovered || isViewToggleHovered ||
             isGizmosToggleHovered || isPhysicsToggleHovered || isModellingButtonHovered || isPlayBtnHovered || isMuteButtonHovered || isExportBtnHovered || isTitleHovered || isTrustPromptHovered ||
             isFlowBarHovered);
}

void EditorUIProjectScene::StopPlayMode()
{
    // What the Stop half of the button does, for the button and for the places
    // that have to stop a run without one being clicked: leaving the project,
    // and opening another.
    GameHost* gameHost = Contexts::Get<GameHost>();
    if (!gameHost->IsRunning())
    {
        return;
    }

    // A field still open was typed into the run's world, which Stop is about to
    // replace; closing it afterwards would record a step from the run's world
    // to the restored one.
    isEditSessionOpen = false;

    gameHost->StopRun();

    undoStack = std::move(undoStackAtPlay);
    redoStack = std::move(redoStackAtPlay);
    undoStackAtPlay.clear();
    redoStackAtPlay.clear();

    BendGUI::UpdateToolbarItemIcon(window, "play-button", "play.fill");
}

    void EditorUIProjectScene::DrawGamePanel(int offsetX, int width, int win_h, int topOffset)
{
    if (width > 0)
    {
        float gamePanelWidth = width;
        float gamePanelHeight = win_h - topOffset;
        BendGUI::DrawPanel(offsetX, topOffset, gamePanelWidth, gamePanelHeight, Theme::Background);

        GameHost* gameHost = Contexts::Get<GameHost>();
        bool fillsColumn = (ActiveViewportShape() != ViewportShape::Frame);
        float margin = fillsColumn ? 0.0f : Theme::WindowPadding();
        float cornerRadius = fillsColumn ? 0.0f : Theme::RadiusPanel;
        // A recording's frame round the panel follows its corners.
        Contexts::Get<ScreenRecorder>()->NoteGamePanelCornerRadius(cornerRadius);
        // The frame starts right at its column's top: the top bar already
        // leaves Theme::PanelGap under its card.
        float gamePanelInnerX = offsetX + margin;
        float gamePanelInnerY = topOffset;
        float gamePanelInnerWidth = gamePanelWidth - (margin * 2);
        // Below the frame, the status dot's strip (FrameBottomMargin).
        float bottomMargin = fillsColumn ? 0.0f : FrameBottomMargin();
        float gamePanelInnerHeight = gamePanelHeight - bottomMargin;

        // The frame keeps its 16:9 shape and centres itself in whatever column
        // it is given: as wide as the column where the column is tall enough,
        // as tall as it otherwise. Without this it would stretch to the column,
        // and the AI scene's fixed camera would frame the stage for an aspect it
        // was never meant for.
        if (!fillsColumn)
        {
            float frameWidth = gamePanelInnerHeight * GameViewAspectWidth / GameViewAspectHeight;
            if (frameWidth < gamePanelInnerWidth)
            {
                gamePanelInnerX += (gamePanelInnerWidth - frameWidth) / 2.0f;
                gamePanelInnerWidth = frameWidth;
            }
            else
            {
                float frameHeight = gamePanelInnerWidth * GameViewAspectHeight / GameViewAspectWidth;
                gamePanelInnerY += (gamePanelInnerHeight - frameHeight) / 2.0f;
                gamePanelInnerHeight = frameHeight;
            }
        }
        
        glm::vec4 borderColor = Theme::Border;
        static float timeAccum = 0.0f;
        static float fadeAccum = 0.0f;
        
        if (gameHost->IsRunning()) {
            timeAccum += Time::DeltaTime();
            fadeAccum = std::min(fadeAccum + Time::DeltaTime() * 8.0f, 1.0f);
        } else {
            timeAccum = 0.0f;
            fadeAccum = std::max(fadeAccum - Time::DeltaTime() * 8.0f, 0.0f);
        }

        if (fadeAccum > 0.0f) {
            float alpha = 0.6f + 0.4f * std::sin(timeAccum * 2.0f);
            glm::vec4 targetColor = Theme::AppSign;
            targetColor.a = alpha;
            
            borderColor.r = Theme::Border.r + (targetColor.r - Theme::Border.r) * fadeAccum;
            borderColor.g = Theme::Border.g + (targetColor.g - Theme::Border.g) * fadeAccum;
            borderColor.b = Theme::Border.b + (targetColor.b - Theme::Border.b) * fadeAccum;
            borderColor.a = Theme::Border.a + (targetColor.a - Theme::Border.a) * fadeAccum;
        }

        BendGUI::DrawPanel(gamePanelInnerX, gamePanelInnerY, gamePanelInnerWidth, gamePanelInnerHeight, Theme::SceneBackground, cornerRadius);

        // 3D scene pass. Map the inner-panel rect (BendGUI top-left window
        // points) into framebuffer pixels with a bottom-left origin, as
        // glViewport/glScissor expect. scaleX/scaleY mirror BendGUI's own DPI
        // scaling (BendGUI.cpp:382-383); the Y-flip mirrors its scissor math.
        // The scene fills the PLAIN rect; the DrawPanelHole overlay below masks
        // it back into the panel's rounded shape. GameHost clears its own target
        // to the scene background, so wherever a game draws nothing — a scene
        // with no sky, the Scene view around the grid — that colour shows.
        WindowService* winSvc = Contexts::Get<WindowService>();
        int fbW = 0, fbH = 0, winW = 0, winH = 0;
        winSvc->GetFramebufferSize(&fbW, &fbH);
        winSvc->GetBridge()->GetWindowSize(&winW, &winH);
        if (fbW > 0 && fbH > 0 && winW > 0 && winH > 0)
        {
            float scaleX = (float)fbW / (float)winW;
            float scaleY = (float)fbH / (float)winH;
            float innerX = gamePanelInnerX;
            float innerY = gamePanelInnerY;
            // Rounded, not truncated: at a fractional display scale (125 %,
            // 150 % on Windows) truncating loses a pixel at an edge.
            int rectX = static_cast<int>(std::lround(innerX * scaleX));
            int rectW = static_cast<int>(std::lround(gamePanelInnerWidth * scaleX));
            int rectH = static_cast<int>(std::lround(gamePanelInnerHeight * scaleY));
            int rectY = static_cast<int>(std::lround(fbH - (innerY + gamePanelInnerHeight) * scaleY));

            GameViewport viewport;
            viewport.framebufferX = rectX;
            viewport.framebufferY = rectY;
            viewport.framebufferWidth = rectW;
            viewport.framebufferHeight = rectH;
            viewport.panelX = gamePanelInnerX;
            viewport.panelY = gamePanelInnerY;
            viewport.panelWidth = gamePanelInnerWidth;
            viewport.panelHeight = gamePanelInnerHeight;
            gameHost->RenderActiveGame(viewport, Theme::SceneBackground);
            gameViewport = viewport;
        }

        // Mask the scene into the panel shape: fills the square-corner overshoot
        // with the surrounding panel color and re-draws the border on top of the
        // scene, using the exact same corner SDF as DrawPanel. The Scene view
        // has neither corners to mask nor a frame to redraw, and the scissor
        // already holds the pass inside the column, so it skips the overlay.
        if (!fillsColumn)
        {
            BendGUI::DrawPanelHole(gamePanelInnerX, gamePanelInnerY, gamePanelInnerWidth, gamePanelInnerHeight, Theme::Background, cornerRadius, Theme::StrokeRegular, borderColor);
        }

        // What the Game view says where it has no picture ("No camera",
        // IGame::GameViewNotice), in the editor's words and face over the
        // empty view. A game draws nothing over its own picture: its screens
        // are objects of its world (game-ui.md D1).
        std::string notice = gameHost->ActiveGameViewNotice();
        if (!notice.empty())
        {
            constexpr float kNoticeScale = 0.6f;
            float noticeWidth = BendGUI::GetTextWidth(notice, kNoticeScale);
            BendGUI::DrawText(notice, gameViewport.panelX + (gameViewport.panelWidth - noticeWidth) * 0.5f,
                              BendGUI::GetCenteredTextBaseline(gameViewport.panelY + gameViewport.panelHeight * 0.5f,
                                                               kNoticeScale),
                              kNoticeScale, Theme::TextGray);
        }
        else if (gameHost->ActiveView() == GameView::Game)
        {
            DrawGameFramesPerSecond();
        }
    }
}

void EditorUIProjectScene::DrawGameFramesPerSecond()
{
    // How fast the game's picture is drawn: the last second of frames
    // (RenderTiming::FramesPerSecond), written again four times a second so
    // the number can be read rather than flicker. Outside the picture, in the
    // strip under the Game view's frame, as the agent status dot stands in
    // its bottom-left corner (EditorUI::AgentStatusDotCentre): the mirror of
    // it, its right edge as far from the window's right edge as the dot's
    // left edge is from the left, centred on the dot's height, in the branch
    // label's size and colour beside it. The editor's, so it is in no Game
    // view capture (/screenshot?view=game, the Architect's look).
    constexpr double kRefreshSeconds = 0.25;
    using Clock = std::chrono::steady_clock;
    Clock::time_point now = Clock::now();
    if (framesPerSecondText.empty() ||
        std::chrono::duration<double>(now - framesPerSecondWritten).count() >= kRefreshSeconds)
    {
        double framesPerSecond = RenderTiming::FramesPerSecond();
        if (framesPerSecond <= 0.0)
        {
            return;
        }
        framesPerSecondText = std::to_string(static_cast<int>(std::lround(framesPerSecond))) + " FPS";
        framesPerSecondWritten = now;
    }

    int windowWidth = 0;
    int windowHeight = 0;
    Contexts::Get<WindowService>()->GetBridge()->GetWindowSize(&windowWidth, &windowHeight);
    if (windowWidth <= 0 || windowHeight <= 0)
    {
        return;
    }

    constexpr float kTextScale = 0.36f;
    float textWidth = BendGUI::GetTextWidth(framesPerSecondText, kTextScale);
    float textX = static_cast<float>(windowWidth) - Theme::WindowPadding() - textWidth;
    float centreY = static_cast<float>(windowHeight) - EditorUI::AgentStatusDotCentre();
    // Drawn with the scene, so a popup's dim falls over it as over the rest
    // of the window (the dot, drawn over everything, dims itself).
    BendGUI::DrawText(framesPerSecondText, textX, BendGUI::GetCenteredTextBaseline(centreY, kTextScale), kTextScale,
                      Theme::TextGray);

    // A screenshot just saved (Alt+S) says so to the frame rate's left, in
    // the same strip, for a few seconds.
    if (!savedScreenshotText.empty() && now < savedScreenshotShownUntil)
    {
        constexpr float kGapToFramesPerSecond = 16.0f;
        float savedWidth = BendGUI::GetTextWidth(savedScreenshotText, kTextScale);
        BendGUI::DrawText(savedScreenshotText, textX - kGapToFramesPerSecond - savedWidth,
                          BendGUI::GetCenteredTextBaseline(centreY, kTextScale), kTextScale, Theme::TextLightGray);
    }
}

bool EditorUIProjectScene::SaveGameScreenshot(const std::string& requestedPath, bool copiesToClipboard,
                                              GameScreenshot& outScreenshot, std::string& outFailure)
{
    GameHost* gameHost = Contexts::Get<GameHost>();
    if (gameHost->ActiveGame() == nullptr || gameHost->ActiveView() != GameView::Game)
    {
        outFailure = "The Game view is not shown.";
        return false;
    }

    // At the target's own pixels: as wide as any target can be, so nothing
    // is shrunk (what /screenshot?view=game asks for too).
    constexpr int kUnshrunkWidth = 1 << 16;
    std::vector<unsigned char> png;
    if (!gameHost->CaptureGameImage(kUnshrunkWidth, png, outScreenshot.width, outScreenshot.height))
    {
        outFailure = "The game has drawn no picture yet.";
        return false;
    }

    std::filesystem::path path = std::filesystem::u8path(requestedPath);
    if (requestedPath.empty())
    {
        std::time_t nowTime = std::time(nullptr);
        std::tm local = {};
#ifdef _WIN32
        localtime_s(&local, &nowTime);
#else
        localtime_r(&nowTime, &local);
#endif
        char stamp[32];
        std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
        // The Desktop's screenshots folder, where the user finds it; the data
        // folder's when the system names no Desktop.
        std::string desktop = LocalDataService::DesktopDirectory();
        std::filesystem::path folder = desktop.empty()
                                           ? std::filesystem::path(Constants::WorkDir()) / "screenshots"
                                           : std::filesystem::u8path(desktop) / "screenshots";
        path = folder / ("game-" + std::string(stamp) + ".png");
        // Two in one second are two files.
        for (int copy = 2; std::filesystem::exists(path); ++copy)
        {
            path = folder / ("game-" + std::string(stamp) + "-" + std::to_string(copy) + ".png");
        }
    }

    std::error_code folderError;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), folderError);
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    file.close();
    if (!file)
    {
        outFailure = "Could not write " + path.u8string() + ".";
        return false;
    }

    outScreenshot.path = path.u8string();
    if (copiesToClipboard)
    {
        outScreenshot.isOnClipboard = LocalDataService::CopyPngToClipboard(png, outScreenshot.clipboardFailure);
    }
    savedScreenshotText = (outScreenshot.isOnClipboard ? "Saved and copied " : "Saved ") +
                          path.filename().u8string();
    savedScreenshotShownUntil = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    LogService::Log("[Editor] Saved the Game view as " + outScreenshot.path +
                    (outScreenshot.isOnClipboard ? ", and put it on the clipboard" : "") +
                    (!copiesToClipboard || outScreenshot.isOnClipboard
                         ? std::string()
                         : ", but not on the clipboard: " + outScreenshot.clipboardFailure));
    return true;
}

std::string EditorUIProjectScene::RangeText(const ComponentField& field)
{
    if (!field.HasRange())
    {
        return "";
    }
    auto number = [](float value)
    {
        char formatted[32];
        std::snprintf(formatted, sizeof(formatted), "%g", static_cast<double>(value));
        return std::string(formatted);
    };
    bool hasLeast = std::isfinite(field.least);
    bool hasMost = std::isfinite(field.most);
    if (field.isAboveLeast)
    {
        return hasMost ? "over " + number(field.least) + ", " + number(field.most) + " at most"
                       : "over " + number(field.least);
    }
    if (hasLeast && hasMost)
    {
        return number(field.least) + " to " + number(field.most);
    }
    return hasLeast ? number(field.least) + " or more" : number(field.most) + " at most";
}

namespace
{
    // Short enough to read at a glance, exact enough to type back in: three
    // decimals with the trailing zeros taken off, so 5 reads as "5" and not as
    // "5.000".
    std::string FormatNumber(float value)
    {
        char formatted[32];
        std::snprintf(formatted, sizeof(formatted), "%.3f", value);
        std::string text = formatted;
        if (text.find('.') != std::string::npos)
        {
            while (!text.empty() && text.back() == '0')
            {
                text.pop_back();
            }

            if (!text.empty() && text.back() == '.')
            {
                text.pop_back();
            }
        }

        // A negative zero, or a small negative that rounds to nothing, is
        // nothing: "-0" reads as a value that is not quite zero, and the Euler
        // angles of no turn come back with a -0 pitch.
        if (text == "-0")
        {
            text = "0";
        }

        return text;
    }

    // What the field says, when it says a number at all. A half-typed "-" or an
    // emptied field parses as nothing, and the caller keeps the value it had.
    bool TryParseNumber(const std::string& text, float& outValue)
    {
        try
        {
            size_t consumed = 0;
            float parsed = std::stof(text, &consumed);
            if (consumed != text.size())
            {
                return false;
            }

            outValue = parsed;
            return true;
        }
        catch (const std::exception&)
        {
            return false;
        }
    }

    // "#RRGGBB", the '#' optional, as the colour a swatch is drawn in: the
    // test the game holds a typed colour to. False for anything else, and the
    // swatch keeps the colour it was given.
    bool TryParseHexColor(const std::string& text, glm::vec4& outColor)
    {
        size_t digitsStart = (!text.empty() && text[0] == '#') ? 1 : 0;
        if (text.size() - digitsStart != 6)
        {
            return false;
        }
        for (size_t index = digitsStart; index < text.size(); ++index)
        {
            if (std::isxdigit(static_cast<unsigned char>(text[index])) == 0)
            {
                return false;
            }
        }

        unsigned long packed = std::stoul(text.substr(digitsStart), nullptr, 16);
        outColor = glm::vec4(static_cast<float>((packed >> 16) & 0xFF) / 255.0f,
                             static_cast<float>((packed >> 8) & 0xFF) / 255.0f,
                             static_cast<float>(packed & 0xFF) / 255.0f, 1.0f);
        return true;
    }

    // Whether two readings of an object's components say the same thing, so
    // that an edit typed back to where it started is not a step.
    bool SameComponents(const std::vector<ObjectComponent>& first, const std::vector<ObjectComponent>& second)
    {
        if (first.size() != second.size())
        {
            return false;
        }
        for (size_t componentIndex = 0; componentIndex < first.size(); ++componentIndex)
        {
            const ObjectComponent& left = first[componentIndex];
            const ObjectComponent& right = second[componentIndex];
            if (left.type != right.type || left.fields.size() != right.fields.size())
            {
                return false;
            }
            for (size_t fieldIndex = 0; fieldIndex < left.fields.size(); ++fieldIndex)
            {
                const ComponentField& leftField = left.fields[fieldIndex];
                const ComponentField& rightField = right.fields[fieldIndex];
                if (leftField.name != rightField.name || leftField.number != rightField.number ||
                    leftField.text != rightField.text || leftField.toggle != rightField.toggle)
                {
                    return false;
                }
            }
        }
        return true;
    }

    // What a read-only field shows: a behaviour field holding a list or an
    // object as how many it holds, since it would not fit the column.
    std::string ReadOnlySummary(const ComponentField& field)
    {
        if (!field.text.empty() && (field.text[0] == '[' || field.text[0] == '{'))
        {
            nlohmann::json value = nlohmann::json::parse(field.text, nullptr, false);
            if (value.is_array())
            {
                return std::to_string(value.size()) + (value.size() == 1 ? " item" : " items");
            }
            if (value.is_object())
            {
                return std::to_string(value.size()) + (value.size() == 1 ? " field" : " fields");
            }
        }
        return field.text;
    }
}

void EditorUIProjectScene::RefreshHierarchy(IGame* activeGame)
{
    if (activeGame == nullptr)
    {
        if (hierarchyGame != nullptr || !hierarchyObjects.empty())
        {
            hierarchyGame = nullptr;
            hierarchyObjects.clear();
            hierarchyRoots.clear();
            hierarchyChildren.clear();
            hierarchyParents.clear();
            hierarchyRunObjects.clear();
            hierarchyRows.clear();
        }
        return;
    }

    // The objects, as a tree: each under its parent and in the game's order
    // among its siblings. A parent the list does not hold leaves its child a
    // root.
    unsigned long long version = activeGame->ObjectsVersion();
    if (activeGame != hierarchyGame || version == 0 || version != hierarchyVersion)
    {
        hierarchyGame = activeGame;
        hierarchyVersion = version;
        hierarchyObjects.clear();
        activeGame->ListObjects(hierarchyObjects);
        std::set<std::string> listed(hierarchyObjects.begin(), hierarchyObjects.end());
        hierarchyRoots.clear();
        hierarchyChildren.clear();
        hierarchyParents.clear();
        hierarchyRunObjects.clear();
        for (const std::string& name : hierarchyObjects)
        {
            std::string parent;
            if (activeGame->ReadParent(name, parent) && parent != name && listed.count(parent) != 0)
            {
                hierarchyChildren[parent].push_back(name);
                hierarchyParents[name] = parent;
            }
            else
            {
                hierarchyRoots.push_back(name);
            }
            if (activeGame->IsRunObject(name))
            {
                hierarchyRunObjects.insert(name);
            }
        }
        areHierarchyRowsStale = true;
    }

    // A selection made anywhere — the viewport, a command, a new object — is
    // shown: every row above it opens.
    const std::string& selectedObject = Contexts::Get<GameHost>()->SelectedObject();
    if (selectedObject != hierarchyRevealedSelection || areHierarchyRowsStale)
    {
        if (selectedObject != hierarchyRevealedSelection)
        {
            std::set<std::string> passed;
            std::map<std::string, std::string>::const_iterator above = hierarchyParents.find(selectedObject);
            while (above != hierarchyParents.end() && passed.insert(above->second).second)
            {
                if (expandedObjects.insert(above->second).second)
                {
                    areHierarchyRowsStale = true;
                }
                above = hierarchyParents.find(above->second);
            }
            hierarchyRevealedSelection = selectedObject;
            shouldScrollToSelection = !selectedObject.empty();
        }
    }

    if (!areHierarchyRowsStale)
    {
        return;
    }
    areHierarchyRowsStale = false;
    hierarchyRows.clear();
    std::set<std::string> drawn;
    std::function<void(const std::string&, int)> add = [&](const std::string& name, int depth)
    {
        // Each object once, whatever names lead to it.
        if (!drawn.insert(name).second)
        {
            return;
        }
        std::map<std::string, std::vector<std::string>>::const_iterator children = hierarchyChildren.find(name);
        HierarchyRow row;
        row.name = name;
        row.depth = depth;
        row.hasChildren = children != hierarchyChildren.end() && !children->second.empty();
        row.isRunObject = hierarchyRunObjects.count(name) != 0;
        hierarchyRows.push_back(row);
        if (row.hasChildren && expandedObjects.count(name) != 0)
        {
            for (const std::string& child : children->second)
            {
                add(child, depth + 1);
            }
        }
    };
    for (const std::string& root : hierarchyRoots)
    {
        add(root, 0);
    }
}

float EditorUIProjectScene::DrawHierarchy(int offsetX, int width, float top, float maxHeight)
{
    std::chrono::steady_clock::time_point drawStart = std::chrono::steady_clock::now();
    GameHost* gameHost = Contexts::Get<GameHost>();
    IGame* activeGame = gameHost->ActiveGame();

    float labelScale = Theme::LabelScale;
    float rowHeight = Theme::HeightButtonSmall;
    float rowGap = 2.0f;
    float rowInset = Theme::CardPadding();
    float listTop = top + rowInset;
    // How far a child's row is in from its parent's, and the fold arrow's box
    // at a row's left, as wide as the row is tall.
    float depthIndent = rowHeight * 0.6f;
    float arrowBox = rowHeight;
    float arrowSize = std::round(rowHeight * 0.5f);

    if (chevronRightIcon == 0)
    {
        chevronRightIcon = BendGUI::LoadIcon(Constants::IconChevronRight);
        chevronDownIcon = BendGUI::LoadIcon(Constants::IconChevronDown);
    }

    RefreshHierarchy(activeGame);
    const std::vector<HierarchyRow>& rows = hierarchyRows;

    // The card is as tall as its rows, the gaps between them and the same
    // inset above the first as below the last, up to `maxHeight`; past that
    // they scroll the whole card, to its edge. Empty, it keeps one row for the
    // line that says so.
    float rowCount = std::max((float)rows.size(), 1.0f);
    float contentHeight = (rowCount * rowHeight) + ((rowCount - 1.0f) * rowGap) + (rowInset * 2.0f);
    float cardHeight = std::min(contentHeight, maxHeight);
    BeginSidePanelCard((float)offsetX, top, (float)width, cardHeight);

    // A selection made since the last frame is scrolled into the card: just
    // far enough that its row is whole inside it, and not at all when it is.
    if (shouldScrollToSelection)
    {
        shouldScrollToSelection = false;
        const std::string& selectedObject = gameHost->SelectedObject();
        for (size_t index = 0; index < rows.size(); ++index)
        {
            if (rows[index].name != selectedObject)
            {
                continue;
            }
            float rowOffset = (rowHeight + rowGap) * (float)index;
            float rowTop = listTop + hierarchyScroll + rowOffset;
            if (rowTop < top + rowInset)
            {
                hierarchyScroll = -rowOffset;
            }
            else if (rowTop + rowHeight > top + cardHeight - rowInset)
            {
                hierarchyScroll = (top + cardHeight - rowInset - rowHeight) - (listTop + rowOffset);
            }
            hierarchyScroll = std::min(0.0f, std::max(hierarchyScroll, cardHeight - contentHeight));
            break;
        }
    }

    // A left press, held and let go, read here for the drag: the rows' own
    // buttons take a click, which ends where it began.
    bool isLeftDown = Input::Editor::IsMouseDown(MouseButton::Left);
    bool isLeftPressed = isLeftDown && !wasLeftDownForHierarchy;
    bool isLeftReleased = !isLeftDown && wasLeftDownForHierarchy;
    wasLeftDownForHierarchy = isLeftDown;
    float pointerX = (float)uiSvc->currentMouseX;
    float pointerY = (float)uiSvc->currentMouseY;
    bool isPointerOverCard = BendGUI::IsPointerOver((float)offsetX, top, (float)width, cardHeight);
    if (isLeftDown && !hierarchyPressedObject.empty() && !isHierarchyDragging &&
        (std::abs(pointerX - hierarchyPressX) > 4.0f || std::abs(pointerY - hierarchyPressY) > 4.0f))
    {
        isHierarchyDragging = true;
    }
    std::string dropTarget;
    bool isOverRow = false;
    hierarchyDrawnRows = 0;

    if (rows.empty())
    {
        BendGUI::DrawText("No objects", offsetX + rowInset + Theme::TextInset,
                          BendGUI::GetCenteredTextBaseline(listTop + rowHeight * 0.5f, labelScale),
                          labelScale, Theme::TextGray);
    }
    else
    {
        BendGUI::BeginScrollView(offsetX, top, (float)width, cardHeight, hierarchyScroll, contentHeight);

        // A small button's corner, as every box in the Inspector is: a row
        // does not follow its card. A radius past half a row's height is cut
        // to it (BendGUI::Corner), which makes the row a pill.
        float rowRadius = Theme::RadiusButtonSmall;

        // A right press on a row selects it and opens its menu at the pointer,
        // as a right click does in Unity's Hierarchy. Only where the card
        // shows the row: one scrolled past its edge is not there to click.
        bool isRightDown = Input::Editor::IsMouseDown(MouseButton::Right);
        bool isRightPressed = isRightDown && !wasRightDownForObjectMenu && isPointerOverCard;
        std::string rightPressedObject;
        std::string foldToggled;

        // Only the rows the card shows: the first whose bottom is below its
        // top to the last whose top is above its bottom.
        float rowPitch = rowHeight + rowGap;
        float firstShown = std::floor((top - (listTop + hierarchyScroll)) / rowPitch);
        float lastShown = std::ceil((top + cardHeight - (listTop + hierarchyScroll)) / rowPitch);
        size_t firstRow = (size_t)std::max(firstShown, 0.0f);
        size_t endRow = std::min((size_t)std::max(lastShown + 1.0f, 0.0f), rows.size());

        const std::string& selectedObject = gameHost->SelectedObject();
        for (size_t index = firstRow; index < endRow; ++index)
        {
            const HierarchyRow& row = rows[index];
            const std::string& objectName = row.name;
            ++hierarchyDrawnRows;
            float rowX = offsetX + rowInset;
            float rowWidth = width - (rowInset * 2.0f);
            float rowY = listTop + hierarchyScroll + (rowPitch * (float)index);
            bool isSelected = (objectName == selectedObject);
            bool isMenuRow = isObjectMenuOpen && (objectName == objectMenuObject);
            bool isPointerOverRow = isPointerOverCard && BendGUI::IsPointerOver(rowX, rowY, rowWidth, rowHeight);
            float indent = depthIndent * (float)row.depth;
            float arrowX = rowX + indent;
            bool isPointerOverArrow = row.hasChildren && isPointerOverRow &&
                                      BendGUI::IsPointerOver(arrowX, rowY, arrowBox, rowHeight);

            // The row a dragged one would land under, outlined as Unity marks it.
            bool isDropRow = isHierarchyDragging && isPointerOverRow && objectName != hierarchyPressedObject;
            if (isHierarchyDragging && isPointerOverRow)
            {
                isOverRow = true;
                dropTarget = objectName;
            }
            glm::vec4 background = (isSelected || isMenuRow) ? Theme::ButtonHover : glm::vec4(0.0f);

            if (BendGUI::DrawButton(rowX, rowY, rowWidth, rowHeight, background, Theme::Button, rowRadius) &&
                !isHierarchyDragging)
            {
                if (isPointerOverArrow)
                {
                    foldToggled = objectName;
                }
                else
                {
                    gameHost->SelectObject(objectName);
                }
            }
            if (isDropRow)
            {
                BendGUI::DrawPanel(rowX, rowY, rowWidth, rowHeight, glm::vec4(0.0f), rowRadius, Theme::StrokeRegular,
                                   Theme::Selection);
            }
            if (isLeftPressed && isPointerOverRow && !isPointerOverArrow)
            {
                hierarchyPressedObject = objectName;
                hierarchyPressX = pointerX;
                hierarchyPressY = pointerY;
            }
            if (isRightPressed && isPointerOverRow)
            {
                rightPressedObject = objectName;
            }

            if (row.hasChildren)
            {
                bool isOpen = expandedObjects.count(objectName) != 0;
                BendGUI::DrawIcon(isOpen ? chevronDownIcon : chevronRightIcon,
                                  arrowX + (arrowBox - arrowSize) * 0.5f, rowY + (rowHeight - arrowSize) * 0.5f,
                                  arrowSize, arrowSize, isPointerOverArrow ? Theme::TextLightGray : Theme::TextGray);
            }
            // Every name starts past the arrow's box, folding or not, so
            // siblings line up. One the run made is dimmed, and says so at the
            // row's right: no scene names it, and Stop takes it away.
            glm::vec4 nameColor = isSelected ? Theme::TextLightGray : Theme::TextGray;
            if (row.isRunObject)
            {
                nameColor.a *= 0.6f;
                const std::string runLabel = "run";
                float runScale = labelScale * 0.85f;
                float runWidth = BendGUI::GetTextWidth(runLabel, runScale);
                glm::vec4 runColor = Theme::TextGray;
                runColor.a *= 0.5f;
                BendGUI::DrawText(runLabel, rowX + rowWidth - Theme::TextInset - runWidth,
                                  BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, runScale), runScale,
                                  runColor);
            }
            BendGUI::DrawText(objectName, arrowX + arrowBox,
                              BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, labelScale),
                              labelScale, nameColor);
        }

        BendGUI::EndScrollView();

        if (!foldToggled.empty())
        {
            if (expandedObjects.count(foldToggled) != 0)
            {
                expandedObjects.erase(foldToggled);
            }
            else
            {
                expandedObjects.insert(foldToggled);
            }
            areHierarchyRowsStale = true;
        }

        if (!rightPressedObject.empty())
        {
            gameHost->SelectObject(rightPressedObject);
            isObjectMenuOpen = true;
            objectMenuObject = rightPressedObject;
            objectMenuX = (float)uiSvc->currentMouseX;
            objectMenuY = (float)uiSvc->currentMouseY;
            isObjectMenuJustOpened = true;
        }
    }

    // A drag let go: onto another row, the dragged object becomes its child;
    // onto the card below every row, a root. Anywhere else, nothing. Each is
    // set_parent's step, and a parent below the object is refused there.
    if (isLeftReleased && isHierarchyDragging && activeGame != nullptr)
    {
        std::string draggedObject = hierarchyPressedObject;
        std::string currentParent;
        activeGame->ReadParent(draggedObject, currentParent);
        std::string newParent;
        bool isDrop = false;
        if (isOverRow && dropTarget != draggedObject)
        {
            newParent = dropTarget;
            isDrop = true;
        }
        else if (!isOverRow && isPointerOverCard)
        {
            isDrop = true;
        }
        if (isDrop && newParent != currentParent)
        {
            CloseOpenEditSessions();
            std::string problem;
            if (!CommitReparent(draggedObject, newParent, problem))
            {
                LogService::Log("[Editor] " + problem);
            }
            else if (!newParent.empty())
            {
                // Dropped under a row, it is shown there.
                expandedObjects.insert(newParent);
                areHierarchyRowsStale = true;
            }
        }
    }
    if (!isLeftDown)
    {
        hierarchyPressedObject.clear();
        isHierarchyDragging = false;
    }

    // An object that is gone — deleted by a key or a command, undone — takes
    // its menu with it.
    if (isObjectMenuOpen &&
        std::find(hierarchyObjects.begin(), hierarchyObjects.end(), objectMenuObject) == hierarchyObjects.end())
    {
        isObjectMenuOpen = false;
    }

    EndSidePanelCard();

    double milliseconds =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - drawStart).count();
    if (hierarchyMilliseconds.size() < 60)
    {
        hierarchyMilliseconds.push_back(milliseconds);
    }
    else
    {
        hierarchyMilliseconds[hierarchyMillisecondsNext] = milliseconds;
    }
    hierarchyMillisecondsNext = (hierarchyMillisecondsNext + 1) % 60;
    return top + cardHeight;
}

void EditorUIProjectScene::DrawSidePanel(int offsetX, int width, int win_h, int topOffset)
{
    // No background of its own: the scene shows around and between the two
    // cards, which are inset from the column's sides and bottom by
    // Theme::WindowPadding() and stand Theme::PanelGap apart, and as far below
    // the top bar's card.
    float cardX = offsetX + Theme::WindowPadding();
    float cardWidth = width - (Theme::WindowPadding() * 2.0f);

    // The Hierarchy first: it is what the Inspector below is about, and it is
    // taller than the Inspector is worth crowding.
    float hierarchyTop = topOffset + Theme::PanelGap;
    FrameTiming::BeginSection("project: hierarchy");
    float hierarchyBottom = DrawHierarchy((int)cardX, (int)cardWidth, hierarchyTop, (win_h - topOffset) * 0.45f);
    FrameTiming::EndSection();

    float inspectorTop = hierarchyBottom + Theme::PanelGap;
    float inspectorHeight = std::max(win_h - Theme::WindowPadding() - inspectorTop, 0.0f);
    hasAddComponentAnchor = false;
    FrameTiming::Section inspectorSection("project: inspector");
    BeginSidePanelCard(cardX, inspectorTop, cardWidth, inspectorHeight);
    DrawInspector((int)cardX, (int)cardWidth, inspectorTop, inspectorTop + inspectorHeight);
    EndSidePanelCard();

    // After the Inspector's clip has ended, so the popups are no part of it.
    DrawAddComponentMenu(win_h);
    DrawComponentColorCard(inspectorTop, inspectorTop + inspectorHeight);
}

void EditorUIProjectScene::DrawComponentColorCard(float top, float bottom)
{
    // Just left of its swatch, and so over the viewport, which it keeps the
    // pointer from as a menu does. What it picks is written to the world at
    // once, as a typed field's is, and is one undo step when it closes (the
    // Inspector's component session).
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    const std::string& selectedObject = Contexts::Get<GameHost>()->SelectedObject();
    std::string pickedFieldId = componentColorField.OpenId();
    Vector4 pickedColor;
    if (componentColorField.DrawCard(Theme::WindowPadding(), top, bottom, pickedColor) && activeGame != nullptr)
    {
        std::vector<ObjectComponent> components;
        activeGame->ReadComponents(selectedObject, components);
        for (ObjectComponent& component : components)
        {
            for (ComponentField& field : component.fields)
            {
                if (component.type + "." + field.name == pickedFieldId)
                {
                    pickedColor.a = 1.0f;
                    field.text = Theme::ToHex(pickedColor);
                    activeGame->WriteComponent(selectedObject, component);
                }
            }
        }
    }
    float cardX = 0.0f;
    float cardY = 0.0f;
    float cardWidth = 0.0f;
    float cardHeight = 0.0f;
    if (componentColorField.ReadCardRect(cardX, cardY, cardWidth, cardHeight))
    {
        sidePanelCards.push_back({cardX, cardY, cardWidth, cardHeight});
    }
}

void EditorUIProjectScene::BeginSidePanelCard(float cardX, float cardY, float cardWidth, float cardHeight)
{
    // The top bar's colour, so the cards and the bar read as one frame around
    // the scene.
    const float borderWidth = Theme::StrokeRegular;
    BendGUI::DrawPanel(cardX, cardY, cardWidth, cardHeight, Theme::Background, Theme::RadiusPanel, borderWidth,
                       Theme::Border);
    BendGUI::BeginRoundedClip(cardX + borderWidth, cardY + borderWidth, cardWidth - (borderWidth * 2.0f),
                              cardHeight - (borderWidth * 2.0f), Theme::RadiusPanel - borderWidth);
    sidePanelCards.push_back({cardX, cardY, cardWidth, cardHeight});
}

void EditorUIProjectScene::EndSidePanelCard()
{
    BendGUI::EndRoundedClip();
}

void EditorUIProjectScene::DrawInspector(int offsetX, int width, float top, float bottom)
{
    GameHost* gameHost = Contexts::Get<GameHost>();
    IGame* activeGame = gameHost->ActiveGame();
    const std::string& selectedObject = gameHost->SelectedObject();

    float labelScale = Theme::LabelScale;
    float rowHeight = 30.0f;
    // Add Component is a small button, as the top bar's are.
    float addHeight = Theme::HeightButtonSmall;
    // The title's row starts where Add Component, centred on it, stands as
    // far below the card's top as it stands in from the card's right: as far
    // as a component card's boxes stand from its edges.
    float cursorY = top + ComponentCardRowInset() - ((rowHeight - addHeight) * 0.5f);

    // Focus as it stood at the start of the frame: the DrawInput calls below can
    // take focus themselves, and a session opened by the very click that focused
    // a field would start from a value nobody has changed yet anyway.
    bool anyFieldFocused = false;
    for (int fieldIndex = 0; fieldIndex < kInspectorFieldCount; ++fieldIndex)
    {
        if (BendGUI::IsInputActive(inspectorFields[fieldIndex]))
        {
            anyFieldFocused = true;
        }
    }

    if (isEditSessionOpen && (!anyFieldFocused || editSessionObject != selectedObject))
    {
        CloseEditSession();
    }

    // A Color field's open card is one edit, as a focused field is: from the
    // frame it opens to the frame it closes.
    bool anyComponentFieldFocused = componentColorField.IsOpen();
    for (const auto& buffer : componentFieldBuffers)
    {
        if (BendGUI::IsInputActive(buffer.second))
        {
            anyComponentFieldFocused = true;
        }
    }

    if (isComponentSessionOpen && (!anyComponentFieldFocused || componentSessionObject != selectedObject))
    {
        CloseComponentSession();
    }

    // A field focused on the object that was selected lets go of the keyboard
    // when the selection changes by anything but a click (a key, a command,
    // undo, a deletion): its buffer is the same-named field's of the next
    // object, so it would stay focused there, emptied, and take the next keys
    // as an edit of an object the user never clicked into, or of none.
    bool isAnyInspectorFieldFocused = false;
    for (int fieldIndex = 0; fieldIndex < kInspectorFieldCount; ++fieldIndex)
    {
        if (BendGUI::IsInputActive(inspectorFields[fieldIndex]))
        {
            isAnyInspectorFieldFocused = true;
        }
    }
    for (const auto& buffer : componentFieldBuffers)
    {
        if (BendGUI::IsInputActive(buffer.second))
        {
            isAnyInspectorFieldFocused = true;
        }
    }
    if (isAnyInspectorFieldFocused && (inspectorObject != selectedObject || selectedObject.empty()))
    {
        BendGUI::ClearInputFocus();
        anyFieldFocused = false;
        anyComponentFieldFocused = componentColorField.IsOpen();
    }

    // The object's own Transform, in its parent's space when it has one, as
    // Unity's inspector shows it (scene-objects.md M1); the gizmo works in the
    // world's.
    ObjectTransform transform;
    bool hasSelection = (activeGame != nullptr) && !selectedObject.empty() &&
                        activeGame->ReadLocalTransform(selectedObject, transform);
    if (!hasSelection)
    {
        // The panel stays, with nothing in it. A column that came and went with
        // the selection would move the viewport under the pointer that made it.
        // Where the title's name would be.
        BendGUI::DrawText("Nothing selected", offsetX + ComponentCardInset() + Theme::TextInset,
                          BendGUI::GetCenteredTextBaseline(cursorY + rowHeight * 0.5f, labelScale),
                          labelScale, Theme::TextGray);
        inspectorObject.clear();
        return;
    }

    // A changed selection refills every field, whatever is focused: the fields
    // describe whatever is selected now.
    if (inspectorObject != selectedObject)
    {
        inspectorObject = selectedObject;
        for (int fieldIndex = 0; fieldIndex < kInspectorFieldCount; ++fieldIndex)
        {
            inspectorFields[fieldIndex].clear();
        }
        for (auto& buffer : componentFieldBuffers)
        {
            buffer.second.clear();
        }
        isAddComponentMenuOpen = false;
        componentColorField.Close();
        armedRemoveType.clear();
        detailsScroll = 0.0f;
    }

    if (anyComponentFieldFocused && !isComponentSessionOpen)
    {
        isComponentSessionOpen = true;
        componentSessionObject = selectedObject;
        componentSessionStart.clear();
        activeGame->ReadComponents(selectedObject, componentSessionStart);
    }

    // Everything about the selection scrolls inside the card: with its
    // components it is taller than the column.
    float detailsTop = top;
    float detailsBottom = bottom;
    BendGUI::BeginScrollView((float)offsetX, detailsTop, (float)width, detailsBottom - detailsTop, detailsScroll,
                             detailsContentHeight);
    cursorY += detailsScroll;

    if (anyFieldFocused && !isEditSessionOpen)
    {
        isEditSessionOpen = true;
        editSessionObject = selectedObject;
        // In the world's numbers, as every transform step is kept.
        activeGame->ReadTransform(selectedObject, editSessionStart);
    }

    // Add Component on the title's row, at its right, as the mode buttons sit
    // on the Transform's header: their rounding, `addHeight` tall, its label's
    // width and Theme::TextInset either side of it (the label is centred), as
    // far in from the Inspector's edges as they are from their card's. The
    // title takes what is left of it.
    // The kinds it offers open from it in a popup drawn after the Inspector.
    // It is there whether or not anything is left to add, so the row does not
    // change under the pointer; with nothing left, its label is grey and a
    // click opens nothing.
    std::vector<std::string> addable = activeGame->AddableComponents(selectedObject);
    bool canAdd = !addable.empty();
    const std::string addLabel = "Add Component";
    float addLabelWidth = BendGUI::GetTextWidth(addLabel, labelScale);
    float addWidth = addLabelWidth + (Theme::TextInset * 2.0f);
    float addX = (offsetX + width - ComponentCardRowInset()) - addWidth;
    float addY = cursorY + ((rowHeight - addHeight) * 0.5f);
    bool isAddOpen = canAdd && isAddComponentMenuOpen;
    if (BendGUI::DrawButtonWithText(addX, addY, addWidth, addHeight, addLabel,
                                    isAddOpen ? Theme::ButtonHover : Theme::Button, canAdd ? Theme::ButtonHover : Theme::Button,
                                    canAdd ? Theme::TextLightGray : Theme::TextGray, labelScale, ComponentBoxRadius(),
                                    Theme::StrokeRegular, Theme::Border) &&
        canAdd)
    {
        isAddComponentMenuOpen = !isAddComponentMenuOpen;
    }
    if (canAdd)
    {
        hasAddComponentAnchor = true;
        addComponentAnchor = {addX, addY, addWidth, addHeight};
        addComponentTypes = addable;
    }
    // The name's field stands as far in from the Inspector's left as the
    // component cards do, as tall as Add Component and level with it, and
    // ends Theme::PanelGap short of it.
    float titleX = offsetX + ComponentCardInset();
    float titleWidth = (addX - Theme::PanelGap) - titleX;
    DrawObjectName(activeGame, selectedObject, titleX, addY, titleWidth, addHeight, labelScale);
    // The Transform's card Theme::PanelGap under Add Component's bottom,
    // which is the row's middle and half the button down, as the cards stand
    // from each other.
    cursorY += ((rowHeight + addHeight) * 0.5f) + Theme::PanelGap;

    // The Transform's card. Its height is known before its rows are drawn —
    // the header, then three rows of a label over three fields, or the header
    // alone while it is folded — because the card goes down first, underneath
    // them.
    float cardX = offsetX + ComponentCardInset();
    float cardWidth = width - (ComponentCardInset() * 2.0f);
    // Boxes end at the row inset from the right; the rows start from the left
    // at the text inset.
    float cardContentX = cardX + Theme::TextInset;
    float cardContentWidth = (cardX + cardWidth - ComponentCardRowInset()) - cardContentX;
    // A row is one line: its label, then its three axis fields, Theme::PanelGap
    // under the one above it.
    float axisRowHeight = Theme::PanelGap + ComponentBoxHeight();
    const std::string transformType = "Transform";
    bool isTransformCollapsed = IsComponentCollapsed(transformType);
    float transformCardTop = cursorY;
    float transformCardHeight = isTransformCollapsed
        ? (ComponentCardHeaderTop() * 2.0f) + ComponentHeaderHeight()
        : ComponentCardHeaderTop() + ComponentHeaderHeight() + (axisRowHeight * 3.0f) + ComponentCardRowInset();
    DrawComponentCard(cardX, transformCardTop, cardWidth, transformCardHeight);

    cursorY += ComponentCardHeaderTop();

    // What the gizmo's handles do, on the Transform's own header, since it is
    // the Transform they change: a button per mode, each drawn as its icon, as
    // well as the W, E and R keys, because a mode with no picture of itself is
    // a mode the user is in by accident. Right-aligned, and the header's fold
    // stops short of them: widgets of one layer do not hide each other, so a
    // click on a mode would fold the card as well.
    GizmoMode activeMode = gameHost->ActiveGizmoMode();
    const int modeCount = 3;
    const GizmoMode modes[modeCount] = {GizmoMode::Move, GizmoMode::Rotate, GizmoMode::Scale};
    const std::string* modeIconPaths[modeCount] = {&Constants::IconMove, &Constants::IconRotate, &Constants::IconScale};
    static unsigned int modeIcons[modeCount] = {0, 0, 0};
    float modeIconSize = 14.0f;
    float modeButtonHeight = ComponentBoxHeight();
    float modeButtonWidth = ComponentHeaderButtonWidth();
    float modeButtonsWidth = (modeButtonWidth * modeCount) + (Theme::PanelGap * (modeCount - 1));
    float modeButtonsX = cardX + cardWidth - ComponentCardRowInset() - modeButtonsWidth;
    float modeButtonY = cursorY + ((ComponentHeaderHeight() - modeButtonHeight) * 0.5f);

    DrawComponentHeader(transformType, isTransformCollapsed, cardX, transformCardTop,
                        modeButtonsX - Theme::PanelGap - cardX, cursorY, ComponentHeaderHeight());

    for (int modeIndex = 0; modeIndex < modeCount; ++modeIndex)
    {
        float buttonX = modeButtonsX + ((modeButtonWidth + Theme::PanelGap) * modeIndex);
        bool isActive = (modes[modeIndex] == activeMode);
        glm::vec4 background = isActive ? Theme::ButtonHover : Theme::Button;

        if (BendGUI::DrawButton(buttonX, modeButtonY, modeButtonWidth, modeButtonHeight, background,
                                Theme::ButtonHover, ComponentBoxRadius(), Theme::StrokeRegular,
                                isActive ? Theme::BorderLight : Theme::Border))
        {
            gameHost->SetGizmoMode(modes[modeIndex]);
        }

        // Tinted as a label would be: light while it is the mode, grey
        // otherwise.
        if (modeIcons[modeIndex] == 0)
        {
            modeIcons[modeIndex] = BendGUI::LoadIcon(*modeIconPaths[modeIndex]);
        }
        BendGUI::DrawIcon(modeIcons[modeIndex], buttonX + ((modeButtonWidth - modeIconSize) * 0.5f),
                          modeButtonY + ((modeButtonHeight - modeIconSize) * 0.5f), modeIconSize, modeIconSize,
                          isActive ? Theme::TextLightGray : Theme::TextGray);
    }
    cursorY += ComponentHeaderHeight();

    // Each row's label in a column as wide as the widest of them, then three
    // cells across the rest of the card, each an axis letter in its axis's
    // colour in the Scene view and its field.
    float rowLabelWidth = std::max({BendGUI::GetTextWidth("Position", labelScale),
                                    BendGUI::GetTextWidth("Rotation", labelScale),
                                    BendGUI::GetTextWidth("Scale", labelScale)}) + 8.0f;
    float cellsX = cardContentX + rowLabelWidth;
    // An axis letter sits 4 points from its field, and the cells stand
    // Theme::PanelGap from each other.
    float axisLabelWidth = std::max({BendGUI::GetTextWidth("X", labelScale), BendGUI::GetTextWidth("Y", labelScale),
                                     BendGUI::GetTextWidth("Z", labelScale)}) + 4.0f;
    float cellWidth = (cardContentWidth - rowLabelWidth - (Theme::PanelGap * 2.0f)) / 3.0f;
    const char* axisNames[3] = {"X", "Y", "Z"};
    const glm::vec4 axisLetterColors[3] = {Theme::AxisX, Theme::AxisY, Theme::AxisZ};

    // `holdsRowWhileEdited`: while any field of the row is being typed into,
    // none of its three is refilled from the game, and all three are read as
    // typed. The rotation's row needs it — its fields are one of many Euler
    // triples that name the same turn, and refilling the other two from the
    // quaternion would re-choose among them under the cursor.
    auto drawAxisRow = [&](const char* rowLabel, int firstField, glm::vec3 values, bool holdsRowWhileEdited) -> glm::vec3
    {
        cursorY += Theme::PanelGap;
        BendGUI::DrawText(rowLabel, cardContentX,
                          BendGUI::GetCenteredTextBaseline(cursorY + ComponentBoxHeight() * 0.5f, labelScale),
                          labelScale, Theme::TextGray);

        bool isRowBeingEdited = false;
        for (int axis = 0; axis < 3; ++axis)
        {
            if (BendGUI::IsInputActive(inspectorFields[firstField + axis]))
            {
                isRowBeingEdited = true;
            }
        }
        bool isRowHeld = holdsRowWhileEdited && isRowBeingEdited;

        glm::vec3 edited = values;
        for (int axis = 0; axis < 3; ++axis)
        {
            float cellX = cellsX + (cellWidth + Theme::PanelGap) * axis;
            BendGUI::DrawText(axisNames[axis], cellX,
                              BendGUI::GetCenteredTextBaseline(cursorY + ComponentBoxHeight() * 0.5f, labelScale),
                              labelScale, axisLetterColors[axis]);

            std::string& field = inspectorFields[firstField + axis];
            // While it is being typed into, the field is the truth and the world
            // follows it; the rest of the time it follows the world — which is
            // what makes a gizmo drag show up here without the inspector owning
            // a copy of anything.
            bool isBeingEdited = BendGUI::IsInputActive(field);
            if (!isBeingEdited && !isRowHeld)
            {
                field = FormatNumber(values[axis]);
            }

            BendGUI::DrawInput(cellX + axisLabelWidth, cursorY, cellWidth - axisLabelWidth, ComponentBoxHeight(),
                               field, Theme::Button, Theme::TextLightGray, ComponentBoxRadius(), Theme::StrokeRegular, Theme::Border, "",
                               labelScale);

            if (isBeingEdited || isRowHeld)
            {
                TryParseNumber(field, edited[axis]);
            }
        }

        cursorY += ComponentBoxHeight();
        return edited;
    };

    // A folded card draws no fields, and so reads none: what they last held
    // is not an edit.
    if (!isTransformCollapsed)
    {
        ObjectTransform edited = transform;
        edited.position = drawAxisRow("Position", 0, transform.position, false);

        // The turn, in the degrees a person reads and types: the stored
        // quaternion's Euler angles in the order the contract builds them from,
        // R = Ry · Rx · Rz (RotationMath::EulerDegreesFromRotation).
        const int rotationField = 3;
        Rotation storedRotation = RotationMath::FromQuat(transform.rotation);
        glm::vec3 shownDegrees = RotationMath::EulerDegreesFromRotation(storedRotation);
        glm::vec3 typedDegrees = drawAxisRow("Rotation", rotationField, shownDegrees, true);

        // Only what was typed is an edit. Fields still showing the angles they
        // were filled with name the turn there already is, give or take the
        // three decimals they are rounded to, and rebuilding it from them would
        // move nothing but those last bits — enough to count as a step.
        bool typedAnAngle = false;
        for (int axis = 0; axis < 3; ++axis)
        {
            if (inspectorFields[rotationField + axis] != FormatNumber(shownDegrees[axis]))
            {
                typedAnAngle = true;
            }
        }
        if (typedAnAngle)
        {
            edited.rotation = RotationMath::ToQuat(
                RotationMath::FromEulerDegrees(typedDegrees.x, typedDegrees.y, typedDegrees.z));
        }

        edited.scale = drawAxisRow("Scale", 6, transform.scale, false);

        if (edited.position != transform.position || edited.scale != transform.scale ||
            edited.rotation != transform.rotation)
        {
            activeGame->WriteLocalTransform(selectedObject, edited);
        }
    }
    // Component cards stand as far apart as the side panel's cards do.
    cursorY = transformCardTop + transformCardHeight + Theme::PanelGap;

    cursorY = DrawComponentSections(activeGame, selectedObject, offsetX, width, cursorY);

    // Everything above ends Theme::CardPadding() above the bottom already.
    detailsContentHeight = (cursorY - detailsScroll) - detailsTop;
    BendGUI::EndScrollView();

}

void EditorUIProjectScene::DrawComponentCard(float cardX, float cardY, float cardWidth, float cardHeight)
{
    BendGUI::DrawPanel(cardX, cardY, cardWidth, cardHeight, Theme::Background, ComponentCardRadius(), Theme::StrokeRegular,
                       Theme::Border);
}

void EditorUIProjectScene::DrawMenuCard(float cardX, float cardY, float cardWidth, float cardHeight)
{
    const float shadowBlur = 14.0f;
    const float shadowOffsetY = 4.0f;
    BendGUI::DrawDropShadow(cardX, cardY, cardWidth, cardHeight, Theme::MenuShadow, shadowBlur, shadowOffsetY,
                            ComponentCardRadius());
    DrawComponentCard(cardX, cardY, cardWidth, cardHeight);
}

bool EditorUIProjectScene::IsComponentCollapsed(const std::string& type) const
{
    return collapsedComponents.count(type) > 0;
}

bool EditorUIProjectScene::IsComponentGroupOpen(const ObjectComponent& component, const std::string& group) const
{
    bool isFirst = !component.fields.empty() && component.fields.front().group == group;
    bool isTurned = turnedComponentGroups.count(component.type + "." + group) > 0;
    return isFirst != isTurned;
}

size_t EditorUIProjectScene::ShownComponentRows(const ObjectComponent& component) const
{
    size_t rows = 0;
    std::string lastGroup;
    for (const ComponentField& field : component.fields)
    {
        if (field.group.empty())
        {
            rows++;
            continue;
        }
        if (field.group != lastGroup)
        {
            lastGroup = field.group;
            rows++;
        }
        if (IsComponentGroupOpen(component, field.group))
        {
            rows++;
        }
    }
    return rows;
}

void EditorUIProjectScene::DrawComponentHeader(const std::string& type, bool isCollapsed, float cardX, float cardTop,
                                            float clickWidth, float headerY, float rowHeight)
{
    // Clicked, the fold changes from the next frame on: this one's card is
    // already down at the height `isCollapsed` gave it.
    float clickHeight = (headerY - cardTop) + rowHeight;
    if (BendGUI::DrawButton(cardX, cardTop, clickWidth, clickHeight, glm::vec4(0.0f), glm::vec4(0.0f), 0.0f))
    {
        if (isCollapsed)
        {
            collapsedComponents.erase(type);
        }
        else
        {
            collapsedComponents.insert(type);
        }
    }

    BendGUI::DrawText(type, cardX + Theme::TextInset,
                      BendGUI::GetCenteredTextBaseline(headerY + rowHeight * 0.5f, Theme::LabelScale), Theme::LabelScale,
                      Theme::TextLightGray);
}

float EditorUIProjectScene::DrawComponentSections(IGame* activeGame, const std::string& selectedObject, int offsetX,
                                               int width, float cursorY)
{
    std::vector<ObjectComponent> components;
    if (!activeGame->ReadComponents(selectedObject, components))
    {
        return cursorY;
    }

    float labelScale = Theme::LabelScale;
    float rowHeight = 30.0f;
    // Wide enough for every field's name with a gap before its control:
    // 98 points, as every card was before a name ran past it
    // ("emissiveIntensity" does), and wider only then.
    float labelColumnWidth = 98.0f;
    for (const ObjectComponent& component : components)
    {
        for (const ComponentField& field : component.fields)
        {
            labelColumnWidth = std::max(labelColumnWidth, BendGUI::GetTextWidth(field.name, labelScale) + 10.0f);
        }
    }
    float cardX = offsetX + ComponentCardInset();
    float cardWidth = width - (ComponentCardInset() * 2.0f);
    float contentX = cardX + Theme::TextInset;
    float contentWidth = (cardX + cardWidth - ComponentCardRowInset()) - contentX;
    float controlX = contentX + labelColumnWidth;
    float controlWidth = contentWidth - labelColumnWidth;

    // A step made by one click — a switch, a choice, Add, Remove — is done
    // after the sections are drawn, against the components they were drawn from.
    std::string removedType;
    bool hasClickedEdit = false;
    ObjectComponent clickedComponent;

    for (const ObjectComponent& component : components)
    {
        // The card first, underneath its rows: a header, then a row per field,
        // or the header alone while it is folded.
        bool isCollapsed = IsComponentCollapsed(component.type);
        float cardTop = cursorY;
        float cardHeight = isCollapsed
            ? (ComponentCardHeaderTop() * 2.0f) + ComponentHeaderHeight()
            : ComponentCardHeaderTop() + ComponentHeaderHeight() +
                  ((Theme::PanelGap + ComponentBoxHeight()) * (float)ShownComponentRows(component)) +
                  ComponentCardRowInset();
        DrawComponentCard(cardX, cardTop, cardWidth, cardHeight);
        cursorY += ComponentCardHeaderTop();

        // Remove is the Home list's delete icon on a header button shaped as
        // the gizmo's mode buttons are, which is the card's own colour until
        // hovered.
        static unsigned int removeIcon = 0;
        if (removeIcon == 0)
        {
            removeIcon = BendGUI::LoadIcon(Constants::IconDeleteProject);
        }
        float removeHeight = ComponentBoxHeight();
        float removeWidth = ComponentHeaderButtonWidth();
        float removeIconSize = 12.0f;
        float removeX = contentX + contentWidth - removeWidth;

        // The header folds the card from anywhere left of Remove: a click is
        // one button's, and Remove's must not fold it as well.
        DrawComponentHeader(component.type, isCollapsed, cardX, cardTop, (removeX - 8.0f) - cardX, cursorY,
                            ComponentHeaderHeight());

        // Remove shows only while the pointer is on the header row, its own
        // corner included: a cross on every card read as noise. BendGUI tells
        // a hover only through a button, so the row is probed with an unseen
        // one whose click means nothing — the header's own button, left of
        // Remove, is what folds.
        bool isHeaderHovered = false;
        BendGUI::DrawButton(cardX, cardTop, cardWidth, (cursorY - cardTop) + ComponentHeaderHeight(), glm::vec4(0.0f),
                            glm::vec4(0.0f), 0.0f, 0.0f, glm::vec4(0.0f), &isHeaderHovered);

        if (isHeaderHovered)
        {
            // Two clicks remove: the first arms the button, its cross turning red,
            // and the second, while it is still armed, takes the component off.
            // Leaving the button disarms it, so a stray click never counts as the
            // second.
            float removeY = cursorY + (ComponentHeaderHeight() - removeHeight) * 0.5f;
            bool isRemoveArmed = (armedRemoveType == component.type);
            bool isRemoveHovered = false;
            if (BendGUI::DrawButton(removeX, removeY, removeWidth, removeHeight,
                                    isRemoveArmed ? Theme::Button : Theme::Background, Theme::Button,
                                    ComponentBoxRadius(), 0.0f, glm::vec4(0.0f), &isRemoveHovered))
            {
                if (isRemoveArmed)
                {
                    removedType = component.type;
                    armedRemoveType.clear();
                }
                else
                {
                    armedRemoveType = component.type;
                }
            }
            else if (isRemoveArmed && !isRemoveHovered)
            {
                armedRemoveType.clear();
            }
            BendGUI::DrawIcon(removeIcon, removeX + (removeWidth - removeIconSize) * 0.5f,
                              removeY + (removeHeight - removeIconSize) * 0.5f, removeIconSize, removeIconSize,
                              isRemoveArmed ? Theme::StatusDown : Theme::TextLightGray);
        }
        else if (armedRemoveType == component.type)
        {
            armedRemoveType.clear();
        }
        cursorY += ComponentHeaderHeight();

        size_t shownFieldCount = isCollapsed ? 0 : component.fields.size();
        std::string drawnGroup;
        for (size_t fieldIndex = 0; fieldIndex < shownFieldCount; ++fieldIndex)
        {
            const ComponentField& field = component.fields[fieldIndex];
            // A group's row before its first field, which folds and unfolds
            // it from the next frame on, its rows shown only while it is open.
            if (!field.group.empty())
            {
                bool isGroupOpen = IsComponentGroupOpen(component, field.group);
                if (field.group != drawnGroup)
                {
                    drawnGroup = field.group;
                    cursorY += Theme::PanelGap;
                    if (BendGUI::DrawButton(contentX, cursorY, contentWidth, ComponentBoxHeight(), glm::vec4(0.0f),
                                            Theme::ButtonHover, ComponentBoxRadius(), 0.0f, glm::vec4(0.0f)))
                    {
                        std::string key = component.type + "." + field.group;
                        if (turnedComponentGroups.count(key) > 0)
                        {
                            turnedComponentGroups.erase(key);
                        }
                        else
                        {
                            turnedComponentGroups.insert(key);
                        }
                    }
                    float baseline = BendGUI::GetCenteredTextBaseline(cursorY + ComponentBoxHeight() * 0.5f, labelScale);
                    BendGUI::DrawText(field.group, contentX, baseline, labelScale, Theme::TextLightGray);
                    std::string mark = isGroupOpen ? "-" : "+";
                    BendGUI::DrawText(mark, contentX + contentWidth - Theme::TextInset - BendGUI::GetTextWidth(mark, labelScale),
                                      baseline, labelScale, Theme::TextGray);
                    cursorY += ComponentBoxHeight();
                }
                if (!isGroupOpen)
                {
                    continue;
                }
            }
            cursorY += Theme::PanelGap;
            BendGUI::DrawText(field.name, contentX,
                              BendGUI::GetCenteredTextBaseline(cursorY + ComponentBoxHeight() * 0.5f, labelScale), labelScale,
                              Theme::TextGray);

            if (field.kind == ComponentField::Kind::Number || field.kind == ComponentField::Kind::Text)
            {
                // As the transform's fields are: the world's value while the
                // field is not being typed into, and the field's while it is.
                std::string& buffer = componentFieldBuffers[component.type + "." + field.name];
                bool isBeingEdited = BendGUI::IsInputActive(buffer);
                bool isNumber = (field.kind == ComponentField::Kind::Number);
                if (!isBeingEdited)
                {
                    buffer = isNumber ? FormatNumber(field.number) : field.text;
                }

                // A number typed outside the field's range is not written:
                // the box takes the accent's border and says the range, and
                // the field keeps its value until one inside it is typed (or
                // shows it again once the box is left).
                float parsed = field.number;
                bool isParsed = isNumber && TryParseNumber(buffer, parsed);
                bool isOutOfRange = isBeingEdited && isParsed && !field.IsInRange(parsed);

                BendGUI::DrawInput(controlX, cursorY, controlWidth, ComponentBoxHeight(), buffer, Theme::Button,
                                   Theme::TextLightGray, ComponentBoxRadius(), Theme::StrokeRegular,
                                   isOutOfRange ? Theme::AppSign : Theme::Border, "", labelScale);
                if (isOutOfRange)
                {
                    std::string range = RangeText(field);
                    BendGUI::DrawText(range, controlX + controlWidth - Theme::TextInset - BendGUI::GetTextWidth(range, labelScale),
                                      BendGUI::GetCenteredTextBaseline(cursorY + ComponentBoxHeight() * 0.5f, labelScale),
                                      labelScale, Theme::AppSign);
                }

                if (isBeingEdited)
                {
                    ObjectComponent typed = component;
                    bool changed = false;
                    std::string fieldKey = selectedObject + "." + component.type + "." + field.name;
                    if (isNumber)
                    {
                        // Written once: a number the game refused (a dash
                        // longer than its period) is not written again while
                        // the box holds it.
                        changed = isParsed && !isOutOfRange && parsed != field.number &&
                                  !(fieldKey == refusedFieldKey && parsed == refusedFieldNumber);
                        typed.fields[fieldIndex].number = parsed;
                    }
                    else
                    {
                        changed = (buffer != field.text);
                        typed.fields[fieldIndex].text = buffer;
                    }
                    if (changed)
                    {
                        if (activeGame->WriteComponent(selectedObject, typed))
                        {
                            refusedFieldKey.clear();
                        }
                        else if (isNumber)
                        {
                            refusedFieldKey = fieldKey;
                            refusedFieldNumber = parsed;
                        }
                    }
                }
            }
            else if (field.kind == ComponentField::Kind::Color)
            {
                // A swatch where the field is, which opens the picker card;
                // none is the checkerboard alone.
                glm::vec4 shownColor(0.0f);
                TryParseHexColor(field.text, shownColor);
                componentColorField.DrawSwatch(component.type + "." + field.name, controlX, cursorY, controlWidth,
                                               ComponentBoxHeight(),
                                               Vector4(shownColor.r, shownColor.g, shownColor.b, shownColor.a), false);
            }
            else if (field.kind == ComponentField::Kind::Toggle || field.kind == ComponentField::Kind::Choice)
            {
                bool isToggle = (field.kind == ComponentField::Kind::Toggle);
                std::string shown = isToggle ? (field.toggle ? "On" : "Off") : field.text;
                glm::vec4 background = (isToggle && field.toggle) ? Theme::ButtonHover : Theme::Button;
                if (BendGUI::DrawButton(controlX, cursorY, controlWidth, ComponentBoxHeight(), background, Theme::ButtonHover,
                                        ComponentBoxRadius(), Theme::StrokeRegular, Theme::Border))
                {
                    clickedComponent = component;
                    ComponentField& clicked = clickedComponent.fields[fieldIndex];
                    if (isToggle)
                    {
                        clicked.toggle = !clicked.toggle;
                    }
                    else if (!clicked.choices.empty())
                    {
                        // A click steps to the next choice, round to the first.
                        auto current = std::find(clicked.choices.begin(), clicked.choices.end(), clicked.text);
                        size_t next = (current == clicked.choices.end())
                            ? 0
                            : (size_t)(current - clicked.choices.begin() + 1) % clicked.choices.size();
                        clicked.text = clicked.choices[next];
                    }
                    hasClickedEdit = true;
                }
                // Where an input's text would stand, so a column of values starts in line.
                BendGUI::DrawText(shown, controlX + Theme::TextInset,
                                  BendGUI::GetCenteredTextBaseline(cursorY + ComponentBoxHeight() * 0.5f, labelScale), labelScale,
                                  Theme::TextLightGray);
            }
            else
            {
                // Where a field's text would stand, so the column of values is one.
                BendGUI::DrawText(ReadOnlySummary(field), controlX + Theme::TextInset,
                                  BendGUI::GetCenteredTextBaseline(cursorY + ComponentBoxHeight() * 0.5f, labelScale), labelScale,
                                  Theme::TextGray);
            }

            cursorY += ComponentBoxHeight();
        }
        cursorY = cardTop + cardHeight + Theme::PanelGap;
    }

    // The last card is the last thing, and its gap is not the end's: the
    // Inspector ends as far under it as a card's boxes end from the card's.
    cursorY += Theme::StrokeRegular;

    if (hasClickedEdit || !removedType.empty())
    {
        CommitComponentChange(selectedObject, [&](IGame& game)
        {
            if (hasClickedEdit)
            {
                game.WriteComponent(selectedObject, clickedComponent);
            }
            if (!removedType.empty())
            {
                game.RemoveComponent(selectedObject, removedType);
            }
        });
    }

    return cursorY;
}

void EditorUIProjectScene::DrawAddComponentMenu(int win_h)
{
    // The press this frame began, agent or hand alike: taken before anything
    // returns, so the frame after the menu opens knows the button was up.
    bool isLeftDown = Input::Editor::IsMouseDown(MouseButton::Left);
    bool isLeftPressed = isLeftDown && !wasLeftDownForAddMenu;
    wasLeftDownForAddMenu = isLeftDown;

    // No Add Component this frame — nothing selected, nothing left to add —
    // is no menu either.
    if (!hasAddComponentAnchor)
    {
        isAddComponentMenuOpen = false;
        return;
    }
    if (!isAddComponentMenuOpen)
    {
        return;
    }

    // A row per kind, as the Hierarchy lists objects: inset from the card's
    // edges, a little apart, lit under the pointer, with the text where a
    // card's text is.
    float labelScale = Theme::LabelScale;
    float itemGap = 2.0f;
    float itemCount = (float)addComponentTypes.size();
    float menuHeight = (ComponentCardRowInset() * 2.0f) + (itemCount * ComponentBoxHeight()) +
                       ((itemCount - 1.0f) * itemGap);

    // Under the button, 1 point over it so the two borders are one line,
    // where the window has room for the whole of it above its bottom inset;
    // over the button, the same way, where it has not.
    // As wide as the button, or as its widest kind needs, right-aligned with
    // it.
    const GameHost::ViewportCover& button = addComponentAnchor;
    float menuWidth = button.width;
    for (const std::string& type : addComponentTypes)
    {
        menuWidth = std::max(menuWidth, BendGUI::GetTextWidth(type, labelScale) +
                                            ((ComponentCardRowInset() + Theme::TextInset) * 2.0f));
    }
    float menuX = (button.x + button.width) - menuWidth;
    float buttonBottom = button.y + button.height;
    float roomBelow = ((float)win_h - Theme::WindowPadding()) - (buttonBottom - 1.0f);
    float menuTop = (menuHeight <= roomBelow) ? (buttonBottom - 1.0f) : (button.y + 1.0f - menuHeight);

    // A layer of its own, so what is under it — the Inspector's fields, the
    // Hierarchy's rows — takes no click meant for it; and a cover, so the
    // scene does not either.
    BendGUI::BeginLayer("editor.add-component");
    BendGUI::OccupyRect(menuX, menuTop, menuWidth, menuHeight);
    sidePanelCards.push_back({menuX, menuTop, menuWidth, menuHeight});
    DrawMenuCard(menuX, menuTop, menuWidth, menuHeight);

    std::string addedType;
    float itemY = menuTop + ComponentCardRowInset();
    for (const std::string& type : addComponentTypes)
    {
        if (BendGUI::DrawButton(menuX + ComponentCardRowInset(), itemY, menuWidth - (ComponentCardRowInset() * 2.0f),
                                ComponentBoxHeight(), glm::vec4(0.0f), Theme::Button, ComponentBoxRadius()))
        {
            addedType = type;
        }
        BendGUI::DrawText(type, menuX + ComponentCardRowInset() + Theme::TextInset,
                          BendGUI::GetCenteredTextBaseline(itemY + ComponentBoxHeight() * 0.5f, labelScale), labelScale,
                          Theme::TextGray);
        itemY += ComponentBoxHeight() + itemGap;
    }
    // A press anywhere but on the menu or on Add Component closes it, as a
    // dropdown does; the press still goes to what it landed on. A press on
    // Add Component is left to the button, which closes it on release.
    bool isPressOutside = isLeftPressed && !BendGUI::IsPointerOver(menuX, menuTop, menuWidth, menuHeight) &&
                          !BendGUI::IsPointerOver(button.x, button.y, button.width, button.height);
    BendGUI::EndLayer();
    if (isPressOutside)
    {
        isAddComponentMenuOpen = false;
    }

    if (!addedType.empty())
    {
        const std::string& selectedObject = Contexts::Get<GameHost>()->SelectedObject();
        CommitComponentChange(selectedObject, [&](IGame& game)
        {
            game.AddComponent(selectedObject, addedType);
        });
        isAddComponentMenuOpen = false;
    }
}

void EditorUIProjectScene::DrawObjectMenu(int win_w, int win_h)
{
    // GLFW's Escape, as the popups read it.
    const int escapeKey = 256;
    bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    bool pressedEscape = isEscapeDown && !wasEscapeDownForObjectMenu;
    wasEscapeDownForObjectMenu = isEscapeDown;

    if (!isObjectMenuOpen)
    {
        return;
    }

    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    // An object the game keeps can be neither deleted nor copied: both are
    // the authored scene's (IGame::CanDeleteObject).
    bool isAuthored = (activeGame != nullptr) && activeGame->CanDeleteObject(objectMenuObject);

    // Its items are rows like Add Component's kinds: inset from the card's
    // edges, lit under the pointer, the text where a card's text is. Duplicate
    // and Delete are grey and take no click for an object the game keeps; the
    // Create rows make a preset (ObjectPresets) whatever the row was.
    struct MenuItem
    {
        std::string label;
        bool isEnabled = true;
        std::string preset;
    };
    std::vector<MenuItem> items = {{"Duplicate", isAuthored, ""}, {"Delete", isAuthored, ""}};
    for (const std::string& preset : ObjectPresets())
    {
        std::string label = "Create " + preset;
        label[7] = static_cast<char>(std::toupper(static_cast<unsigned char>(label[7])));
        items.push_back({label, activeGame != nullptr, preset});
    }

    float labelScale = Theme::LabelScale;
    float widestLabel = 0.0f;
    for (const MenuItem& item : items)
    {
        widestLabel = std::max(widestLabel, BendGUI::GetTextWidth(item.label, labelScale));
    }
    float menuWidth = std::max(120.0f, widestLabel + ((ComponentCardRowInset() + Theme::TextInset) * 2.0f));
    float menuHeight = (ComponentCardRowInset() * 2.0f) + ComponentBoxHeight() * static_cast<float>(items.size());

    // Its top-left corner at the point the right click landed, moved in where
    // that would put it past the window's inset: left of the pointer at the
    // right edge, above it at the bottom.
    float menuX = objectMenuX;
    float menuTop = objectMenuY;
    if (menuX + menuWidth > (float)win_w - Theme::WindowPadding())
    {
        menuX = objectMenuX - menuWidth;
    }
    if (menuTop + menuHeight > (float)win_h - Theme::WindowPadding())
    {
        menuTop = objectMenuY - menuHeight;
    }

    // A layer of its own, so the Hierarchy's rows and the Inspector's fields
    // under it take no click meant for it, and a cover, so the scene does not.
    BendGUI::BeginLayer("editor.object-menu");
    BendGUI::OccupyRect(menuX, menuTop, menuWidth, menuHeight);
    sidePanelCards.push_back({menuX, menuTop, menuWidth, menuHeight});
    DrawMenuCard(menuX, menuTop, menuWidth, menuHeight);

    int clickedItem = -1;
    for (size_t index = 0; index < items.size(); ++index)
    {
        const MenuItem& item = items[index];
        float itemY = menuTop + ComponentCardRowInset() + ComponentBoxHeight() * static_cast<float>(index);
        bool clicked = BendGUI::DrawButton(menuX + ComponentCardRowInset(), itemY,
                                           menuWidth - (ComponentCardRowInset() * 2.0f), ComponentBoxHeight(),
                                           glm::vec4(0.0f), item.isEnabled ? Theme::Button : glm::vec4(0.0f),
                                           ComponentBoxRadius(), 0.0f, glm::vec4(0.0f), nullptr, item.isEnabled);
        BendGUI::DrawText(item.label, menuX + ComponentCardRowInset() + Theme::TextInset,
                          BendGUI::GetCenteredTextBaseline(itemY + ComponentBoxHeight() * 0.5f, labelScale),
                          labelScale, item.isEnabled ? Theme::TextLightGray : Theme::TextGray);
        if (clicked && item.isEnabled)
        {
            clickedItem = static_cast<int>(index);
        }
    }

    // A press of either button anywhere but on the menu closes it, as a
    // context menu does; the press still goes to what it landed on, so a
    // right press on another row opens that row's menu instead.
    bool isLeftDown = Input::Editor::IsMouseDown(MouseButton::Left);
    bool isRightDown = Input::Editor::IsMouseDown(MouseButton::Right);
    bool isPressed = (isLeftDown && !wasLeftDownForObjectMenu) || (isRightDown && !wasRightDownForObjectMenu);
    bool isPressOutside = isPressed && !isObjectMenuJustOpened &&
                          !BendGUI::IsPointerOver(menuX, menuTop, menuWidth, menuHeight);
    isObjectMenuJustOpened = false;
    BendGUI::EndLayer();

    if (pressedEscape || isPressOutside)
    {
        isObjectMenuOpen = false;
        return;
    }

    if (clickedItem < 0)
    {
        return;
    }

    // What duplicate_object (Cmd+D), the Delete key and create_object do: one
    // undo step each, saved.
    isObjectMenuOpen = false;
    CloseOpenEditSessions();
    const MenuItem& chosen = items[static_cast<size_t>(clickedItem)];
    std::string madeName;
    std::string problem;
    if (chosen.label == "Duplicate")
    {
        CommitDuplication(objectMenuObject, madeName, problem);
    }
    else if (chosen.label == "Delete")
    {
        CommitDeletion(objectMenuObject);
    }
    else
    {
        CommitCreation(PresetObjectJson(chosen.preset), madeName, problem);
    }
    if (!problem.empty())
    {
        LogService::Log("[Editor] " + chosen.label + " did nothing: " + problem);
    }
}

bool EditorUIProjectScene::CommitComponentChange(const std::string& objectName,
                                              const std::function<void(IGame&)>& change)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    std::vector<ObjectComponent> before;
    if (activeGame == nullptr || !activeGame->ReadComponents(objectName, before))
    {
        return false;
    }

    change(*activeGame);

    std::vector<ObjectComponent> after;
    activeGame->ReadComponents(objectName, after);
    if (SameComponents(before, after))
    {
        return false;
    }
    CommitComponentEdit(objectName, before, after);
    return true;
}

bool EditorUIProjectScene::CommitTransformChange(const std::string& objectName, const ObjectTransform& wanted,
                                              ObjectTransform& outLanded, bool isLocal)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    ObjectTransform before;
    if (activeGame == nullptr || !activeGame->ReadTransform(objectName, before))
    {
        return false;
    }

    if (isLocal)
    {
        activeGame->WriteLocalTransform(objectName, wanted);
    }
    else
    {
        activeGame->WriteTransform(objectName, wanted);
    }
    outLanded = before;
    activeGame->ReadTransform(objectName, outLanded);

    // Set to where it already was: not a step, as a field typed back is not.
    if (outLanded.position != before.position || outLanded.scale != before.scale ||
        outLanded.rotation != before.rotation)
    {
        CommitTransformEdit(objectName, before, outLanded);
    }
    return true;
}

void EditorUIProjectScene::CloseOpenEditSessions()
{
    if (isEditSessionOpen)
    {
        CloseEditSession();
    }
    if (isComponentSessionOpen)
    {
        CloseComponentSession();
    }
}

void EditorUIProjectScene::CloseEditSession()
{
    isEditSessionOpen = false;

    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    ObjectTransform after;
    if (activeGame == nullptr || !activeGame->ReadTransform(editSessionObject, after))
    {
        return;
    }

    // Nothing typed, or typed back to where it started: not a step.
    if (after.position == editSessionStart.position && after.scale == editSessionStart.scale &&
        after.rotation == editSessionStart.rotation)
    {
        return;
    }

    CommitTransformEdit(editSessionObject, editSessionStart, after);
}

void EditorUIProjectScene::CloseComponentSession()
{
    isComponentSessionOpen = false;

    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    std::vector<ObjectComponent> after;
    if (activeGame == nullptr || !activeGame->ReadComponents(componentSessionObject, after))
    {
        return;
    }

    // Nothing typed, or typed back to where it started: not a step.
    if (SameComponents(componentSessionStart, after))
    {
        return;
    }

    CommitComponentEdit(componentSessionObject, componentSessionStart, after);
}

void EditorUIProjectScene::CommitComponentEdit(const std::string& objectName, const std::vector<ObjectComponent>& before,
                                            const std::vector<ObjectComponent>& after)
{
    AuthoringEdit edit;
    edit.objectName = objectName;
    edit.isComponentEdit = true;
    edit.componentsBefore = before;
    edit.componentsAfter = after;
    undoStack.push_back(edit);
    redoStack.clear();
    PersistAuthoredScene();
    LogService::Log("[Editor] Edited the components of " + objectName);
}

void EditorUIProjectScene::ApplyComponents(const std::string& objectName, const std::vector<ObjectComponent>& components)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    std::vector<ObjectComponent> current;
    if (activeGame == nullptr || !activeGame->ReadComponents(objectName, current))
    {
        return;
    }

    auto lists = [](const std::vector<ObjectComponent>& list, const std::string& type)
    {
        for (const ObjectComponent& component : list)
        {
            if (component.type == type)
            {
                return true;
            }
        }
        return false;
    };

    for (const ObjectComponent& component : current)
    {
        if (!lists(components, component.type))
        {
            activeGame->RemoveComponent(objectName, component.type);
        }
    }
    for (const ObjectComponent& component : components)
    {
        if (!lists(current, component.type))
        {
            activeGame->AddComponent(objectName, component.type);
        }
        activeGame->WriteComponent(objectName, component);
    }
}

void EditorUIProjectScene::DrawObjectName(IGame* activeGame, const std::string& selectedObject, float fieldX,
                                       float fieldY, float fieldWidth, float fieldHeight, float nameScale)
{
    // A name that cannot be edited stands where an input's text would, with
    // no field around it.
    if (!activeGame->CanRename(selectedObject))
    {
        wasNameFieldActive = false;
        BendGUI::DrawText(selectedObject, fieldX + Theme::TextInset,
                          BendGUI::GetCenteredTextBaseline(fieldY + fieldHeight * 0.5f, nameScale), nameScale,
                          Theme::TextLightGray);
        return;
    }

    bool isActive = BendGUI::IsInputActive(objectNameBuffer);
    if (!isActive)
    {
        objectNameBuffer = selectedObject;
    }

    // The field is drawn, as the Inspector's other fields are, only while it is
    // being typed in; until then the name stands alone, where the field's text
    // will be, so a click into it moves nothing.
    glm::vec4 fieldColor = isActive ? glm::vec4(Theme::Button) : glm::vec4(0.0f);
    float fieldStroke = isActive ? Theme::StrokeRegular : 0.0f;
    bool submitted = BendGUI::DrawInput(fieldX, fieldY, fieldWidth, fieldHeight, objectNameBuffer, fieldColor,
                                        Theme::TextLightGray, ComponentBoxRadius(), fieldStroke, Theme::Border,
                                        "", nameScale);

    bool isActiveNow = BendGUI::IsInputActive(objectNameBuffer);
    if (isActiveNow && !wasNameFieldActive)
    {
        nameEditObject = selectedObject;
    }

    if (wasNameFieldActive && (submitted || !isActiveNow))
    {
        CommitRename(nameEditObject, objectNameBuffer);
        nameEditObject.clear();
    }
    wasNameFieldActive = isActiveNow;
}

bool EditorUIProjectScene::CommitRename(const std::string& objectName, const std::string& typedName)
{
    std::string newName = typedName;
    while (!newName.empty() && std::isspace((unsigned char)newName.back()))
    {
        newName.pop_back();
    }
    while (!newName.empty() && std::isspace((unsigned char)newName.front()))
    {
        newName.erase(newName.begin());
    }

    if (newName.empty() || newName == objectName)
    {
        return false;
    }

    if (!ApplyRename(objectName, newName))
    {
        LogService::Log("[Editor] Could not rename " + objectName + " to " + newName + ": the name is taken");
        return false;
    }

    AuthoringEdit edit;
    edit.objectName = objectName;
    edit.isRename = true;
    edit.renamedTo = newName;
    undoStack.push_back(edit);
    redoStack.clear();
    PersistAuthoredScene();
    LogService::Log("[Editor] Renamed " + objectName + " to " + newName);
    return true;
}

bool EditorUIProjectScene::ApplyRename(const std::string& fromName, const std::string& toName)
{
    GameHost* gameHost = Contexts::Get<GameHost>();
    IGame* activeGame = gameHost->ActiveGame();
    if (activeGame == nullptr || !activeGame->RenameObject(fromName, toName))
    {
        return false;
    }

    // The same object under its new name: still selected, and its inspector
    // not refilled as if the selection had changed.
    if (gameHost->SelectedObject() == fromName)
    {
        gameHost->SelectObject(toName);
    }
    if (inspectorObject == fromName)
    {
        inspectorObject = toName;
    }
    return true;
}

bool EditorUIProjectScene::CommitDeletion(const std::string& objectName)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    if (activeGame == nullptr || !activeGame->CanDeleteObject(objectName))
    {
        return false;
    }

    AuthoringEdit edit;
    edit.objectName = objectName;
    edit.isDeletion = true;
    if (!ApplyDeletion(objectName, edit.restore))
    {
        return false;
    }
    undoStack.push_back(edit);
    redoStack.clear();
    PersistAuthoredScene();
    LogService::Log("[Editor] Deleted " + objectName);
    return true;
}

bool EditorUIProjectScene::CommitCreation(const std::string& objectJson, std::string& outName,
                                          std::string& outProblem)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    if (activeGame == nullptr)
    {
        outProblem = "no game is open.";
        return false;
    }
    if (!activeGame->CreateObject(objectJson, outName, outProblem))
    {
        return false;
    }
    RecordCreation(outName);
    LogService::Log("[Editor] Made " + outName);
    return true;
}

bool EditorUIProjectScene::CommitDuplication(const std::string& objectName, std::string& outName,
                                             std::string& outProblem)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    if (activeGame == nullptr)
    {
        outProblem = "no game is open.";
        return false;
    }
    if (!activeGame->DuplicateObject(objectName, outName, outProblem))
    {
        return false;
    }
    RecordCreation(outName);
    LogService::Log("[Editor] Copied " + objectName + " as " + outName);
    return true;
}

void EditorUIProjectScene::RecordCreation(const std::string& madeName)
{
    AuthoringEdit edit;
    edit.objectName = madeName;
    edit.isCreation = true;
    undoStack.push_back(edit);
    redoStack.clear();
    PersistAuthoredScene();
    // What was made is what is worked on next, as in every editor.
    Contexts::Get<GameHost>()->SelectObject(madeName);
}

bool EditorUIProjectScene::CommitReparent(const std::string& objectName, const std::string& parent,
                                          std::string& outProblem)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    if (activeGame == nullptr)
    {
        outProblem = "No game is open.";
        return false;
    }

    AuthoringEdit edit;
    edit.objectName = objectName;
    edit.isReparent = true;
    edit.parentAfter = parent;
    activeGame->ReadParent(objectName, edit.parentBefore);
    if (edit.parentBefore == parent)
    {
        outProblem = parent.empty() ? objectName + " is a root already." :
                                      objectName + " is a child of " + parent + " already.";
        return false;
    }
    if (!activeGame->ReadLocalTransform(objectName, edit.before) ||
        !activeGame->SetParent(objectName, parent, outProblem))
    {
        if (outProblem.empty())
        {
            outProblem = "No object is named \"" + objectName + "\".";
        }
        return false;
    }
    activeGame->ReadLocalTransform(objectName, edit.after);
    undoStack.push_back(edit);
    redoStack.clear();
    PersistAuthoredScene();
    LogService::Log("[Editor] Made " + objectName + (parent.empty() ? " a root" : " a child of " + parent));
    return true;
}

void EditorUIProjectScene::ApplyReparent(const std::string& objectName, const std::string& parent,
                                         const ObjectTransform& local)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    if (activeGame == nullptr)
    {
        return;
    }
    std::string problem;
    if (!activeGame->SetParent(objectName, parent, problem))
    {
        LogService::Log("[Editor] Could not give " + objectName + " its parent back: " + problem);
        return;
    }
    activeGame->WriteLocalTransform(objectName, local);
}

std::vector<std::string> EditorUIProjectScene::ObjectPresets()
{
    return {"empty", "cube", "sphere", "camera", "text", "sprite"};
}

std::string EditorUIProjectScene::PresetObjectJson(const std::string& preset)
{
    // Each stands on y = 0 where it has a size, and has what the Architect's
    // recipes give that kind of thing (kArchitectSystemPrompt): a cube or a
    // sphere is seen and touched but not moved by physics until given a
    // Rigidbody, a camera has nothing drawn around its lens.
    nlohmann::json object;
    nlohmann::json transform = {{"type", "Transform"}, {"x", 0}, {"y", 0}, {"z", 0}};
    if (preset == "cube")
    {
        transform["y"] = 0.5;
        transform["scaleX"] = 0.5;
        transform["scaleY"] = 0.5;
        transform["scaleZ"] = 0.5;
        object = {{"name", "Cube"},
                  {"components",
                   {transform,
                    {{"type", "MeshRenderer"}, {"mesh", "cube.obj"}, {"color", "#CCCCCC"}},
                    {{"type", "Collider"}, {"shape", "box"}}}}};
    }
    else if (preset == "sphere")
    {
        transform["y"] = 0.5;
        transform["scaleX"] = 0.5;
        transform["scaleY"] = 0.5;
        transform["scaleZ"] = 0.5;
        object = {{"name", "Sphere"},
                  {"components",
                   {transform,
                    {{"type", "MeshRenderer"}, {"mesh", "sphere.obj"}, {"color", "#CCCCCC"}},
                    {{"type", "Collider"}, {"shape", "sphere"}}}}};
    }
    else if (preset == "camera")
    {
        transform["y"] = 1;
        transform["z"] = 5;
        object = {{"name", "Camera"},
                  {"components", {transform, {{"type", "Camera"}, {"fieldOfView", 50}}}}};
    }
    else if (preset == "text")
    {
        transform["y"] = 1;
        object = {{"name", "Text"},
                  {"components",
                   {transform, {{"type", "TextRenderer"}, {"text", "Text"}, {"color", "#FFFFFF"}, {"size", 0.5}}}}};
    }
    else if (preset == "sprite")
    {
        transform["y"] = 0.5;
        transform["scaleX"] = 0.5;
        transform["scaleY"] = 0.5;
        transform["scaleZ"] = 0.005;
        object = {{"name", "Sprite"},
                  {"components", {transform, {{"type", "SpriteRenderer"}, {"sprite", "square"}, {"color", "#FFFFFF"}}}}};
    }
    else
    {
        object = {{"name", "Empty"}, {"components", {transform}}};
    }
    return object.dump();
}

bool EditorUIProjectScene::ApplyDeletion(const std::string& objectName, std::string& outRestore)
{
    GameHost* gameHost = Contexts::Get<GameHost>();
    IGame* activeGame = gameHost->ActiveGame();
    if (activeGame == nullptr || !activeGame->DeleteObject(objectName, outRestore))
    {
        return false;
    }

    // Nothing is left to select or inspect.
    if (gameHost->SelectedObject() == objectName)
    {
        gameHost->SelectObject("");
    }
    if (inspectorObject == objectName)
    {
        inspectorObject.clear();
    }
    return true;
}

void EditorUIProjectScene::CommitTransformEdit(const std::string& objectName, const ObjectTransform& before,
                                            const ObjectTransform& after)
{
    AuthoringEdit edit;
    edit.objectName = objectName;
    edit.before = before;
    edit.after = after;
    undoStack.push_back(edit);
    // A new edit is a new future: whatever was undone is no longer ahead.
    redoStack.clear();
    PersistAuthoredScene();
    LogService::Log("[Editor] Edited " + objectName);
}

void EditorUIProjectScene::PersistAuthoredScene()
{
    GameHost* gameHost = Contexts::Get<GameHost>();
    IGame* activeGame = gameHost->ActiveGame();
    if (activeGame == nullptr || gameHost->IsRunning())
    {
        return;
    }

    // The game writes its own files: the editor only says when. Timed
    // (editor-performance.md M0 f): an edit's save is on the main thread.
    long long startedAt = FrameTiming::SteadyNanoseconds();
    gameHost->SaveActiveGame();
    actionTiming.save = FrameTiming::MillisecondsSince(startedAt);
    ++actionTiming.saves;
    char milliseconds[32];
    std::snprintf(milliseconds, sizeof(milliseconds), "%.2f", actionTiming.save);
    LogService::Log(std::string("[Timing] The scene was saved in ") + milliseconds + " ms.");
}

void EditorUIProjectScene::UndoAuthoringEdit()
{
    if (undoStack.empty())
    {
        return;
    }

    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    if (activeGame == nullptr)
    {
        return;
    }

    AuthoringEdit edit = undoStack.back();
    undoStack.pop_back();
    if (edit.isCreation)
    {
        ApplyDeletion(edit.objectName, edit.restore);
    }
    else if (edit.isDeletion)
    {
        if (activeGame->RestoreObject(edit.restore))
        {
            Contexts::Get<GameHost>()->SelectObject(edit.objectName);
        }
    }
    else if (edit.isRename)
    {
        ApplyRename(edit.renamedTo, edit.objectName);
    }
    else if (edit.isReparent)
    {
        ApplyReparent(edit.objectName, edit.parentBefore, edit.before);
    }
    else if (edit.isComponentEdit)
    {
        ApplyComponents(edit.objectName, edit.componentsBefore);
    }
    else
    {
        activeGame->WriteTransform(edit.objectName, edit.before);
    }
    redoStack.push_back(edit);
    PersistAuthoredScene();
    LogService::Log("[Editor] Undo " + edit.objectName);
}

void EditorUIProjectScene::RedoAuthoringEdit()
{
    if (redoStack.empty())
    {
        return;
    }

    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    if (activeGame == nullptr)
    {
        return;
    }

    AuthoringEdit edit = redoStack.back();
    redoStack.pop_back();
    if (edit.isCreation)
    {
        if (activeGame->RestoreObject(edit.restore))
        {
            Contexts::Get<GameHost>()->SelectObject(edit.objectName);
        }
    }
    else if (edit.isDeletion)
    {
        ApplyDeletion(edit.objectName, edit.restore);
    }
    else if (edit.isRename)
    {
        ApplyRename(edit.objectName, edit.renamedTo);
    }
    else if (edit.isReparent)
    {
        ApplyReparent(edit.objectName, edit.parentAfter, edit.after);
    }
    else if (edit.isComponentEdit)
    {
        ApplyComponents(edit.objectName, edit.componentsAfter);
    }
    else
    {
        activeGame->WriteTransform(edit.objectName, edit.after);
    }
    undoStack.push_back(edit);
    PersistAuthoredScene();
    LogService::Log("[Editor] Redo " + edit.objectName);
}

void EditorUIProjectScene::OpenProjectGame()
{
    // A project opens on its map (project-flow.md D2).
    ResetProjectFlow();

    ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();
    GameHost* gameHost = Contexts::Get<GameHost>();

    // Whatever was being built, asked or refused was the last project's.
    builder->ForgetProject();

    ProjectBuilder::Project project = ProjectBuilder::ActiveProject();

    if (ProjectBuilder::IsBuiltByEditor(project))
    {
        gameHost->Activate(std::make_unique<UnbuiltGame>(), project.directory,
                           Contexts::Get<ProjectService>()->ActiveGameSavesDirectory());
        builder->Request(project);
        return;
    }

    // The project's game is the whole of what the viewport shows, and it loads
    // the project itself — the engine's scene rebuilds its entities from
    // scene.json, a city builds its world. A module that cannot be opened makes
    // nothing, which is why such a project is never offered.
    gameHost->Activate(GameLoader::CreateGame(Contexts::Get<ProjectService>()->ActiveProjectModulePath()),
                       project.directory, Contexts::Get<ProjectService>()->ActiveGameSavesDirectory());
}

void EditorUIProjectScene::RebuildProject()
{
    ProjectBuilder::Project project = ProjectBuilder::ActiveProject();
    if (project.directory.empty())
    {
        return;
    }

    if (!ProjectBuilder::IsBuiltByEditor(project) && project.buildCommand.empty())
    {
        LogService::Log("[Build] Nothing to build: " + project.module + " is the engine's own.");
        return;
    }

    LogService::Log("[Build] Rebuilding " + std::filesystem::path(project.directory).filename().string() + ".");
    Contexts::Get<ProjectBuilder>()->Request(project);
}

void EditorUIProjectScene::CollectProjectBuild()
{
    ProjectBuilder::Result result;
    if (!Contexts::Get<ProjectBuilder>()->TakeBuiltModule(result))
    {
        return;
    }

    // Built for a project since left: the builder forgets on every open, so
    // this is only ever a build that finished on the way out.
    std::string projectDirectory = Contexts::Get<ProjectService>()->ActiveProjectDirectory();
    if (result.project.directory != projectDirectory)
    {
        return;
    }

    // GameLoader says why when it cannot open it, and the game already in
    // the viewport stays there.
    std::unique_ptr<IGame> game = GameLoader::CreateGame(result.modulePath, projectDirectory);
    ++collectedBuildCount;
    lastCollectedSeconds = result.seconds;
    lastCollectedWasCached = (result.outcome == ProjectBuilder::Outcome::Cached);
    lastCollectedOpened = (game != nullptr);
    if (game == nullptr)
    {
        return;
    }

    // The game being replaced is saved on its way out, so an edit still being
    // typed is written down first, and a run is stopped the way Stop stops it.
    // The history names objects of the old game, whose code is gone.
    if (isEditSessionOpen)
    {
        CloseEditSession();
    }
    StopPlayMode();
    undoStack.clear();
    redoStack.clear();

    GameHost* gameHost = Contexts::Get<GameHost>();
    if (dynamic_cast<UnbuiltGame*>(gameHost->ActiveGame()) != nullptr)
    {
        gameHost->Activate(std::move(game), projectDirectory,
                           Contexts::Get<ProjectService>()->ActiveGameSavesDirectory());
    }
    else
    {
        gameHost->Reload(std::move(game));
    }
}

void EditorUIProjectScene::DrawMainWorkspace(int offsetX, int width, int win_h, int topOffset)
{
    // 2. Right Side Panel (Chat View Base)
    BendGUI::DrawPanel(offsetX, topOffset, width, win_h - topOffset, Theme::Background);
    
    int headerHeight = 60;

    DrawChatOnMainWorkspace(offsetX, width, win_h, topOffset + headerHeight);
    DrawTopBarOnMainWorkspace(offsetX, width, headerHeight, topOffset);
}

void EditorUIProjectScene::DrawChatOnMainWorkspace(int offsetX, int width, int win_h, int topOffset)
{
    // 3. Draw the Floating Main Prompt Panel (on the right)
    float promptW = std::min((float)width * 0.74f, 800.0f);
    float promptH = 46.0f;
    float promptX = offsetX + (width - promptW) / 2.0f;
    float promptY = win_h - promptH - 40.0f; // 40px from bottom

    float scrollViewBottomOffset = 23.0f;
    // Enlarge the scroll view slightly so buttons drawn on outer sides are not clipped
    float scrollViewX = std::max((float)offsetX, promptX - 60.0f);
    float scrollViewY = topOffset;
    float scrollViewH = promptY - scrollViewY + scrollViewBottomOffset;
    // Calculate the right bound offset and ensure it doesn\'t exceed the layout
    float rightBound = std::min(offsetX + (float)width, promptX + promptW + 60.0f);
    float scrollViewW = rightBound - scrollViewX;

    // Define the chat history scroll state at static scope
    static float s_chatScrollY = 0.0f;
    static float s_targetChatScrollY = 0.0f;
    static float s_userBubbleHeight = 32.0f;
    static float s_agentBubbleHeight = 32.0f;
    static float s_chatBottomPadding = 15.0f;
    static float s_chatTopPadding = 15.0f;

    AIService& aiService = *Contexts::Get<AIService>();
    ProjectService& projectSvc = *Contexts::Get<ProjectService>();
    {
        std::lock_guard<std::mutex> lock(projectSvc.projectMutex);

        float textScale = 0.5f;
        float maxChatWidth = promptW - 60.0f; // Leaving some padding

        struct RenderInfo {
            std::vector<std::string> lines;
            float totalHeight;
            float bubbleW;
        };

        std::vector<RenderInfo> renderInfos;
        renderInfos.reserve(projectSvc.chatHistory.size());

        float contentHeight = 0.0f; 
        for (const auto& msg : projectSvc.chatHistory)
        {
            RenderInfo info;
            info.lines = BendGUI::WrapText(msg.text, maxChatWidth, textScale, BendGUI::TextWrapMode::Wrap);
            float lineH = 20.0f;
            if (msg.sender == "User") {
                info.totalHeight = std::max(s_userBubbleHeight, info.lines.size() * lineH + 12.0f);
                float maxLineW = 0.0f;
                for (const auto& l : info.lines) {
                    float w = BendGUI::GetTextWidth(l, textScale);
                    if (w > maxLineW) maxLineW = w;
                }
                info.bubbleW = maxLineW + 20.0f; // 20.0f for bubble padding
            } else {
                info.totalHeight = std::max(s_agentBubbleHeight, info.lines.size() * lineH + 12.0f);
                info.bubbleW = maxChatWidth; // Agent messages aren't bubbled strictly, just wrapped
            }
            renderInfos.push_back(info);
            contentHeight += info.totalHeight;
        }

        if (aiService.isAIGenerating.load())
        {
            contentHeight += s_agentBubbleHeight;
        }

        if (projectSvc.chatHistory.size() > 0 || aiService.isAIGenerating.load())
        {    
            contentHeight += s_chatTopPadding;
            contentHeight += s_chatBottomPadding + scrollViewBottomOffset; // Add bottom padding so the last item clears the input container when fully scrolled
        }
            
        static size_t s_cachedMsgCount = 0;
        static bool s_cachedGenerating = false;
        
        size_t currentMsgCount = projectSvc.chatHistory.size();
        bool currentGenerating = aiService.isAIGenerating.load();
        
        if (currentMsgCount > s_cachedMsgCount || (currentGenerating && !s_cachedGenerating)) {
            s_targetChatScrollY = -9999999.0f;
        } else if (currentMsgCount == 0 && s_cachedMsgCount > 0) {
            s_targetChatScrollY = 0.0f;
        }
        
        s_cachedMsgCount = currentMsgCount;
        s_cachedGenerating = currentGenerating;

        // Draw the scroll view block on the right panel
        BendGUI::BeginScrollView(scrollViewX, scrollViewY, scrollViewW, scrollViewH, s_targetChatScrollY, contentHeight);
        
        // Smooth precise Lerp interpolation using 15.0f * Time::DeltaTime()
        float scrollSpeed = 15.0f;
        s_chatScrollY += (s_targetChatScrollY - s_chatScrollY) * scrollSpeed * Time::DeltaTime();
        
        static unsigned int copyIcon = 0;
        if (copyIcon == 0) {
            copyIcon = BendGUI::LoadIcon(Constants::IconCopy);
        }
        
        // Iterate over chat messages and place them according to the scroll view
        float itemY = scrollViewY + s_chatTopPadding + s_chatScrollY; // Add top margin padding
        
        for (size_t i = 0; i < projectSvc.chatHistory.size(); ++i)
        {
            const auto& msg = projectSvc.chatHistory[i];
            const auto& info = renderInfos[i];

            // Expand hover horizontal bounds heavily so copying button remains visible when hovering on it
            bool isHovered = (uiSvc->currentMouseX >= promptX - 55.0f && uiSvc->currentMouseX <= promptX + promptW + 55.0f && 
                              uiSvc->currentMouseY >= itemY && uiSvc->currentMouseY <= itemY + info.totalHeight);
            if (uiSvc->currentMouseX < scrollViewX || uiSvc->currentMouseX > scrollViewX + scrollViewW ||
                uiSvc->currentMouseY < scrollViewY || uiSvc->currentMouseY > scrollViewY + scrollViewH) {
                isHovered = false;
            }

            bool copyClicked = false;

            if (msg.sender == "User")
            {
                float bubbleX = promptX + promptW - info.bubbleW;
                float bubbleY = itemY;
                BendGUI::DrawPanel(bubbleX, bubbleY, info.bubbleW, info.totalHeight, Theme::Button, 16.0f);
                
                float textTopY = bubbleY + 5.0f;
                BendGUI::DrawSelectableTextMultiline("msg_" + std::to_string(i), info.lines, bubbleX + 10.0f, textTopY, info.bubbleW - 20.0f, 20.0f, textScale, Theme::TextLightGray);
                
                if (isHovered) {
                    float btnW = 25.0f;
                    float btnH = Theme::HeightButton;
                    float btnX = bubbleX + info.bubbleW + 10.0f; // Right of the bubble
                    float btnY = bubbleY + (info.totalHeight - btnH) / 2.0f;
                    copyClicked = BendGUI::DrawButton(btnX, btnY, btnW, btnH, Theme::ButtonHover, Theme::Background, Theme::RadiusButton, 0.0f, Theme::Background);
                    
                    float iconW = 14.0f;
                    float iconH = 14.0f;
                    float iconX = btnX + (btnW - iconW) / 2.0f;
                    float iconY = btnY + (btnH - iconH) / 2.0f;
                    BendGUI::DrawIcon(copyIcon, iconX, iconY, iconW, iconH, Theme::TextLightGray);
                }

                itemY += info.totalHeight;
            }
            else
            {
                float bubbleX = promptX;
                float textTopY = itemY + 3.0f;
                BendGUI::DrawSelectableTextMultiline("msg_" + std::to_string(i), info.lines, bubbleX, textTopY, info.bubbleW, 20.0f, textScale, Theme::TextLightGray);
                
                if (isHovered) {
                    float btnW = 25.0f;
                    float btnH = Theme::HeightButton;
                    float btnX = bubbleX - btnW - 10.0f; // Left of the text
                    float btnY = itemY + (info.totalHeight - btnH) / 2.0f;
                    copyClicked = BendGUI::DrawButton(btnX, btnY, btnW, btnH, Theme::ButtonHover, Theme::Background, Theme::RadiusButton, 0.0f, Theme::Background);
                    
                    float iconW = 14.0f;
                    float iconH = 14.0f;
                    float iconX = btnX + (btnW - iconW) / 2.0f;
                    float iconY = btnY + (btnH - iconH) / 2.0f;
                    BendGUI::DrawIcon(copyIcon, iconX, iconY, iconW, iconH, Theme::TextLightGray);
                }

                itemY += info.totalHeight;
            }

            if (copyClicked) {
                Contexts::Get<WindowService>()->GetBridge()->SetClipboardString(msg.text.c_str());
            }
        }

        if (aiService.isAIGenerating.load())
        {
            static float timeAccum = 0.0f;
            timeAccum += Time::DeltaTime();
            int dotCount = ((int)(timeAccum * 3.0f)) % 4; // 0, 1, 2, 3
            std::string dots = "";
            for (int i = 0; i < dotCount; ++i) dots += ".";

            // Pulsing opacity
            float alpha = 0.7f + 0.3f * std::sin(timeAccum * 4.0f);
            
            // Cursor-style orange text
            glm::vec4 textColor = Theme::AppSign;
            textColor.a = alpha;

            float bubbleX = promptX;
            float bubbleY = itemY + 18.0f;
            
            BendGUI::DrawText("* Thinking" + dots, bubbleX, bubbleY, textScale, textColor);
            
            itemY += s_agentBubbleHeight;
        }
        
        BendGUI::EndScrollView();
    }

    // Main Prompt Text Field
    static std::string mainPromptBuffer = "";
    bool submitRight = BendGUI::DrawInput(promptX, promptY, promptW, promptH, mainPromptBuffer,
                       Theme::Background, // Panel background color
                       Theme::TextLightGray, // Text color
                       Theme::RadiusButtonSmall, // Border radius
                       Theme::StrokeRegular, Theme::BorderLight, // Border width and color
                       "Find a small todo in the codebase and do it", 0.5f); // Placeholder and scale

    if (submitRight && !mainPromptBuffer.empty())
    {
        aiService.ExecuteAIPrompt(mainPromptBuffer);
        mainPromptBuffer.clear();
    }
}

void EditorUIProjectScene::DrawTopBarOnMainWorkspace(int offsetX, int width, int headerHeight, int topOffset)
{
    // Top Header
    BendGUI::DrawPanel(offsetX, topOffset, width, headerHeight, Theme::Background);

    // The project title used to live here; it is drawn in the top toolbar now, so
    // this header is just the band above the chat.
    BendGUI::DrawSeparatorHorizontal(offsetX, topOffset + headerHeight, width, Theme::StrokeRegular, Theme::Border);
}

void EditorUIProjectScene::DrawProjectTitle(float startX, float maxWidth, float centreY, float textScale,
                                            float fieldHeight, float fieldWidth)
{
    // A window narrow enough to squeeze the title against Play is better off
    // showing no title than a two-character one.
    const float minimumWidth = 120.0f;
    if (maxWidth < minimumWidth)
    {
        isTitleHovered = false;
        return;
    }

    // The reply worker writes the active project under projectMutex, so the
    // title and id are copied out under it and the BendGUI calls below run
    // without it.
    ProjectService& projectSvc = *Contexts::Get<ProjectService>();
    std::string fullTitle;
    std::string projectId;
    {
        std::lock_guard<std::mutex> lock(projectSvc.projectMutex);
        fullTitle = projectSvc.activeProjectTitle;
        projectId = projectSvc.activeProjectId;
        if (fullTitle.empty() || fullTitle == "New Project")
        {
            fullTitle = "New Project";
            for (const auto& message : projectSvc.chatHistory)
            {
                if (message.sender == "User")
                {
                    fullTitle = ProjectService::LimitTitle(message.text);
                    break;
                }
            }
        }
    }

    static std::string lastProjectId = "UNINITIALIZED_MAGIC_STRING";
    if (projectId != lastProjectId)
    {
        lastProjectId = projectId;
        titleEditBuffer = fullTitle;
        if (titleEditBuffer.empty())
        {
            titleEditBuffer = "New Project";
        }
    }

    // As tall as the top bar's other controls, unless told.
    float inputHeight = fieldHeight > 0.0f ? fieldHeight : Theme::HeightButtonSmall;
    float inputY = (centreY >= 0.0f ? centreY : TopBarCentre()) - inputHeight / 2.0f;
    // One width whatever the title says, so typing never moves the field's edge.
    float inputWidth = std::min(fieldWidth, maxWidth);

    // Clicking the title must edit it, not drag the window, so the top bar's
    // drag check has to know the pointer is over the field.
    isTitleHovered = BendGUI::IsPointerOver(startX, inputY, inputWidth, inputHeight);

    // As the Inspector's name: the field is drawn only while it is being typed
    // in, and the title stands where its text will be until then.
    bool isEditing = BendGUI::IsInputActive(titleEditBuffer);
    glm::vec4 fieldColor = isEditing ? glm::vec4(Theme::Button) : glm::vec4(0.0f);
    float fieldStroke = isEditing ? Theme::StrokeRegular : 0.0f;
    BendGUI::LimitInputCharacters(titleEditBuffer, static_cast<int>(ProjectService::MaxTitleCharacters));
    bool submit = BendGUI::DrawInput(startX, inputY, inputWidth, inputHeight, titleEditBuffer,
                                     fieldColor, Theme::TextLightGray, Theme::RadiusButtonSmall, fieldStroke,
                                     Theme::Border, "Project Title", textScale);

    // The pointer the frame already resolved, agent or hand alike: the
    // editor's, since the game's reads nothing while the game is stopped.
    bool leftDown = Input::Editor::IsMouseDown(MouseButton::Left);
    static bool wasLeftDown = false;
    bool clickedOutside = (leftDown && !wasLeftDown && !isTitleHovered);
    wasLeftDown = leftDown;

    if (submit || clickedOutside)
    {
        CommitTitleEdit(fullTitle);
    }
}

void EditorUIProjectScene::CommitTitleEdit(const std::string& currentTitle)
{
    while (!titleEditBuffer.empty() && std::isspace((unsigned char)titleEditBuffer.back()))
    {
        titleEditBuffer.pop_back();
    }

    if (titleEditBuffer.empty())
    {
        // An emptied field gives the title back rather than naming nothing.
        titleEditBuffer = currentTitle;
        return;
    }

    if (titleEditBuffer != currentTitle)
    {
        // SaveCurrentProject assumes the lock; without it this save could
        // interleave with the reply worker's and write a torn project.
        ProjectService& projectSvc = *Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectSvc.projectMutex);
        projectSvc.activeProjectTitle = titleEditBuffer;
        projectSvc.SaveCurrentProject();
    }
}

void EditorUIProjectScene::DrawSeperators(int win_w, int win_h, int topPanelHeight, float gamePanelWidth)
{
    glm::vec4 color = Theme::Border;
    float thickness = Theme::StrokeRegular;

    // No line under the top bar: its card has a border of its own.
    // Draw thin vertical separator border between the game panel and whatever
    // column is beside it — the chat, or the Scene view's side panel.
    if (isChatPanelVisible || gamePanelWidth < win_w)
    {
        BendGUI::DrawSeparatorVertical(gamePanelWidth, topPanelHeight, win_h - topPanelHeight, thickness, color);
    }
}

float EditorUIProjectScene::TopBarCardTop()
{
    // Below what the system's border covers of the window's top
    // (UseWindowTopBorder), and the tab strip where there is one.
    bool isBelowStrip = s_tabStripHeight > 0.0f || s_isUnderStrip;
    return s_windowTopBorder + s_tabStripHeight + (isBelowStrip ? Theme::PanelGap : Theme::WindowPadding());
}

float EditorUIProjectScene::TopBarCardBottom()
{
    return TopBarCardTop() + TopBarCardHeight();
}

void EditorUIProjectScene::DrawTopToolbar(int win_w, int topPanelHeight, bool isViewportUnderBar, int viewportRight)
{
    // Over the map, in a tab, nothing of the bar is drawn (IsBarDropped):
    // the map reaches the tab's top.
    if (IsBarDropped())
    {
        homeButtonWidth = 0.0f;
        isHomeBtnHovered = false;
        isViewToggleHovered = false;
        isPlayBtnHovered = false;
        isFlowBarHovered = false;
        isAdjustButtonHovered = false;
        isMuteButtonHovered = false;
        isGizmosToggleHovered = false;
        isPhysicsToggleHovered = false;
        isModellingButtonHovered = false;
        isExportBtnHovered = false;
        isTrustPromptHovered = false;
        flow.barButtons.clear();
        flow.barName.clear();
        return;
    }

    // The band around the card is the background wherever the viewport does
    // not reach under it: all of it above the Game view's frame, and above
    // the chat column beside a viewport that does.
    int bandLeft = isViewportUnderBar ? viewportRight : 0;
    if (bandLeft < win_w)
    {
        BendGUI::DrawPanel(bandLeft, 0, win_w - bandLeft, topPanelHeight, Theme::Background);
    }

    // The card: the side panel's colour, border and corners, ending short of
    // the window's own buttons where the editor draws them (Windows).
    float cardWidth = TopBarCardRight((float)win_w) - Theme::WindowPadding();
    BendGUI::DrawPanel(Theme::WindowPadding(), TopBarCardTop(), cardWidth, TopBarCardHeight(), Theme::Background, Theme::RadiusPanel,
                       Theme::StrokeRegular, Theme::Border);

    // Custom Top Bar GUI Buttons
    float btnW = 40.0f;
    float btnH = Theme::HeightButtonSmall;
    float btnY = TopBarCentre() - btnH / 2.0f;
    float btnRoundness = Theme::RadiusButton;
    float iconW = 14.0f;
    float iconH = 14.0f;
    float btnBorder = 0.0f;
    glm::vec4 btnBorderColor = Theme::Border;
    glm::vec4 btnHoverColor = Theme::Button;
    glm::vec4 btnColor = Theme::Background;
    glm::vec4 btnTextColor = Theme::TextLightGray;

    // Home Button - back to the project list
#ifdef __APPLE__
    float homeX = 90.0f; // Clear macOS window controls
#else
    // The system's title bar holds the window controls: Home starts the
    // card's padding in from its left edge.
    float homeX = Theme::WindowPadding() + Theme::CardPadding();
#endif
    // A tab of a shell's window has no Home in its bar: it is in the tab
    // strip, at its left end, which is the shell's (EditorUI::DrawTabStrip,
    // send_tab_home), and the bar begins with the view toggle. An editor with
    // a window of its own keeps it here.
    float toggleStartX = homeX;
    homeButtonX = homeX;
    homeButtonY = btnY;
    homeButtonHeight = btnH;
    if (IsUnderStrip())
    {
        homeButtonWidth = 0.0f;
        isHomeBtnHovered = false;
    }
    else
    {
        homeButtonWidth = btnW;
        if (DrawHomeButton(&isHomeBtnHovered))
        {
            GoHome();
        }
        toggleStartX = homeX + btnW + 18.0f;
    }

    // The bar is the workspace's (project-flow.md D7): Game's and
    // Modelling's begin with the project's title, the way back to the map,
    // and the workspace's name (in the Game's viewport the way back to the
    // Game's own map, D16); the Scene/Game toggle and Play are the Game
    // viewport's alone. Over the map it holds only what is the window's and the
    // project's (Home, the code's question): the map's heading carries the
    // title, where it is renamed, and the map is the flow. Which project is
    // open never changes what is there.
    bool isMapShown = IsMapDrawn();
    // The Game's own map (D16) has the bar's way back and nothing else, as
    // Modelling's has: what it would say of the code its Build node says.
    bool isGameMapShown = !isMapShown && IsGameMapDrawn();
    bool isGameWorkspace = !isMapShown && !isGameMapShown && flow.workspace == "game";
    // Modelling's bar has none of the game's buttons on its right, the
    // gizmos, the sound, Adjust and Export (the user, 2026-12-08: "model'ing
    // sayfasında bu butonlar olmasın"): its workspace is the models'. Nor
    // has the map's (the user, 2026-12-09: "bu görünümde, sağ üstteki üç
    // tuş olmasın"): Export is its own node there, and Cmd+Shift+M still
    // mutes. Game alone keeps them.
    bool isModellingWorkspace = !isMapShown && flow.workspace == "modelling";
    float playX = (win_w - btnW) / 2.0f;
    isTitleHovered = isMapShown && isTitleHovered;
    isViewToggleHovered = false;
    isPlayBtnHovered = false;
    isFlowBarHovered = false;
    flow.barButtons.clear();
    flow.barName.clear();
    float leftEndX = toggleStartX;
    if (!isMapShown)
    {
        leftEndX = DrawFlowBarCrumb(toggleStartX, btnY, btnH, playX - 24.0f);
        if (isGameWorkspace)
        {
            leftEndX = DrawViewModeToggle(leftEndX + 14.0f, btnY, btnH);
        }
    }

    if (isGameWorkspace)
    {
        // While the game runs the button stays filled, so the bar says it is on.
        bool isRunning = Contexts::Get<GameHost>()->IsRunning();
        glm::vec4 playColor = isRunning ? glm::vec4(Theme::Button) : btnColor;
        glm::vec4 playHoverColor = isRunning ? glm::vec4(Theme::ButtonHover) : btnHoverColor;
        bool clickedPlay = BendGUI::DrawButton(playX, btnY, btnW, btnH, playColor, playHoverColor, btnRoundness, btnBorder, btnBorderColor, &isPlayBtnHovered);
        static unsigned int playIcon = 0;
        static unsigned int stopIcon = 0;
        if (playIcon == 0)
        {
            playIcon = BendGUI::LoadIcon(Constants::IconPlay);
        }
        if (stopIcon == 0)
        {
            stopIcon = BendGUI::LoadIcon(Constants::IconStop);
        }
        unsigned int activePlayIcon = isRunning ? stopIcon : playIcon;
        float pIconX = playX + (btnW - iconW) / 2.0f;
        float pIconY = btnY + (btnH - iconH) / 2.0f;
        BendGUI::DrawIcon(activePlayIcon, pIconX, pIconY, iconW, iconH, Theme::TextLightGray);
        if (clickedPlay)
        {
            PlayClicked();
        }
    }

    // Export the card's padding in from its right edge. The chat has no
    // button: Cmd+L and toggle_chat open it.
    float exportX = TopBarRightEnd((float)win_w) - btnW;
    if (isModellingWorkspace || isMapShown || isGameMapShown)
    {
        isAdjustButtonHovered = false;
        isMuteButtonHovered = false;
        isGizmosToggleHovered = false;
        isPhysicsToggleHovered = false;
        isModellingButtonHovered = false;
        isExportBtnHovered = false;
        // Nor does Modelling's ask the code's question (the user,
        // 2026-12-09: "bu görünümde, sağ üstteki tuşlar olmasın"), nor the
        // Game's map's, whose Build node asks it: the project's map's bar
        // and the Game's viewport still do, and trust_code answers it.
        float statusStartX = leftEndX + 24.0f;
        DrawCodeStatus(statusStartX, TopBarRightEnd((float)win_w), btnY, btnH, isMapShown);
        return;
    }
    // Adjust, left of Export: the scene's light and sky, set beside where
    // the game is shipped from.
    float adjustButtonX = exportX - btnW - 4.0f;
    bool clickedAdjustButton = BendGUI::DrawButton(adjustButtonX, btnY, btnW, btnH, btnColor, btnHoverColor, btnRoundness, btnBorder, btnBorderColor, &isAdjustButtonHovered);
    static unsigned int adjustIcon = 0;
    if (adjustIcon == 0)
    {
        adjustIcon = BendGUI::LoadIcon(Constants::IconAdjust);
    }
    float sIconX = adjustButtonX + (btnW - iconW) / 2.0f;
    float sIconY = btnY + (btnH - iconH) / 2.0f;
    BendGUI::DrawIcon(adjustIcon, sIconX, sIconY, iconW, iconH, Theme::TextLightGray);
    if (clickedAdjustButton)
    {
        isAdjustPopupOpen = true;
        // Escape held from before the popup opened is not a request to close it.
        wasEscapeDown = true;
    }

    // The game's sound, left of Adjust: a speaker, crossed and filled while it
    // is muted, as Play stays filled while the game runs. set_audio_muted and
    // Cmd+Shift+M do the same.
    float muteX = adjustButtonX - btnW - 4.0f;
    {
        AudioService* audio = Contexts::Get<AudioService>();
        bool isMuted = audio->IsMuted();
        glm::vec4 muteColor = isMuted ? glm::vec4(Theme::Button) : btnColor;
        glm::vec4 muteHoverColor = isMuted ? glm::vec4(Theme::ButtonHover) : btnHoverColor;
        bool clickedMute = BendGUI::DrawButton(muteX, btnY, btnW, btnH, muteColor, muteHoverColor, btnRoundness, btnBorder, btnBorderColor, &isMuteButtonHovered);
        static unsigned int soundOnIcon = 0;
        static unsigned int soundOffIcon = 0;
        if (soundOnIcon == 0)
        {
            soundOnIcon = BendGUI::LoadIcon(Constants::IconSoundOn);
        }
        if (soundOffIcon == 0)
        {
            soundOffIcon = BendGUI::LoadIcon(Constants::IconSoundOff);
        }
        float muteIconX = muteX + (btnW - iconW) / 2.0f;
        float muteIconY = btnY + (btnH - iconH) / 2.0f;
        BendGUI::DrawIcon(isMuted ? soundOffIcon : soundOnIcon, muteIconX, muteIconY, iconW, iconH, Theme::TextLightGray);
        if (clickedMute)
        {
            audio->SetMuted(!isMuted);
            LogService::Log(std::string("Mute button toggled: ") + (isMuted ? "OFF" : "ON"));
        }
    }

    // The game's gizmos, for whichever view is shown, left of the speaker; the
    // map shows no view. The modelling panel's cube is gone (D7), and so is
    // the small flow of the nodes' dots that stood left of them (2026-12-08):
    // a node opens from the map.
    isGizmosToggleHovered = false;
    isPhysicsToggleHovered = false;
    isModellingButtonHovered = false;
    float rightStartX = muteX;
    if (!isMapShown)
    {
        rightStartX = DrawGizmosToggle(muteX - 4.0f, btnY, btnW, btnH);
        // Jolt's drawing of the bodies, left of Gizmos, in the Scene view.
        rightStartX = DrawPhysicsDebugToggle(rightStartX - 4.0f, btnY, btnW, btnH);
    }

    float statusStartX = isGameWorkspace ? playX + btnW + 14.0f : leftEndX + 24.0f;
    DrawCodeStatus(statusStartX, rightStartX - 16.0f, btnY, btnH, true);

    // Drawn for every project. What it does differs — a project that names a
    // game runs the build its manifest gives, one that names none is an engine
    // scene and is shipped by copying the player — but which of those it is, is
    // not something the top bar rearranges itself around. A project that can do
    // neither says so on the Export screen rather than by having no button.
    {
        bool clickedExport = BendGUI::DrawButton(exportX, btnY, btnW, btnH, btnColor, btnHoverColor, btnRoundness, btnBorder, btnBorderColor, &isExportBtnHovered);
        static unsigned int exportIcon = 0;
        if (exportIcon == 0)
        {
            exportIcon = BendGUI::LoadIcon(Constants::IconExport);
        }
        float eIconX = exportX + (btnW - iconW) / 2.0f;
        float eIconY = btnY + (btnH - iconH) / 2.0f;
        BendGUI::DrawIcon(exportIcon, eIconX, eIconY, iconW, iconH, Theme::TextLightGray);
        if (clickedExport)
        {
            OpenExportPopup();
        }
    }
}

bool EditorUIProjectScene::DrawHomeButton(bool* outHovered)
{
    bool clicked = BendGUI::DrawButton(homeButtonX, homeButtonY, homeButtonWidth, homeButtonHeight, Theme::Background,
                                       Theme::Button, Theme::RadiusButton, 0.0f, Theme::Border, outHovered);
    static unsigned int homeIcon = 0;
    if (homeIcon == 0)
    {
        homeIcon = BendGUI::LoadIcon(Constants::IconHome);
    }
    const float iconSize = 14.0f;
    BendGUI::DrawIcon(homeIcon, homeButtonX + (homeButtonWidth - iconSize) / 2.0f,
                      homeButtonY + (homeButtonHeight - iconSize) / 2.0f, iconSize, iconSize, Theme::TextLightGray);
    return clicked;
}

void EditorUIProjectScene::DrawCodeStatus(float startX, float endX, float buttonY, float buttonHeight, bool asksTrust)
{
    isTrustPromptHovered = false;

    ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();
    float textScale = 0.4f;
    float baseline = BendGUI::GetCenteredTextBaseline(buttonY + buttonHeight / 2.0f, textScale);

    // The module first: nothing of the project runs until it is built. The
    // popup says it while it is up.
    if (builder->IsBusy())
    {
        if (!isBuildPopupOpen)
        {
            BendGUI::DrawText(BuildingLabel(builder), startX, baseline, textScale, Theme::TextGray);
        }
        return;
    }

    if (builder->PendingTrust().has_value())
    {
        if (!asksTrust)
        {
            return;
        }
        int answer = DrawTrustPrompt(startX, endX, buttonY, buttonHeight, "This project has code. Build and run it?",
                                     "Build it");
        if (answer > 0)
        {
            builder->TrustPendingCode();
        }
        else if (answer < 0)
        {
            builder->DeclinePendingCode();
        }
        return;
    }

    if (builder->WasDeclined())
    {
        BendGUI::DrawText("Not built: its code was not trusted", startX, baseline, textScale, Theme::TextGray);
        return;
    }

    // One line of it, cut to fit: the whole of what was said is in the log.
    if (!builder->LastFailure().empty())
    {
        std::string failure = "Build failed: " + builder->LastFailure();
        float availableWidth = endX - startX;
        if (BendGUI::GetTextWidth(failure, textScale) > availableWidth)
        {
            while (!failure.empty() && BendGUI::GetTextWidth(failure + "...", textScale) > availableWidth)
            {
                failure.pop_back();
            }
            failure += "...";
        }
        BendGUI::DrawText(failure, startX, baseline, textScale, Theme::AppSign);
    }
}

int EditorUIProjectScene::DrawTrustPrompt(float startX, float endX, float buttonY, float buttonHeight,
                                       const std::string& prompt, const char* runLabel)
{
    // Right-aligned against Export, so it reads as the project's own question
    // rather than a label of Play's: the question, then the two answers.
    float textScale = 0.4f;
    float baseline = BendGUI::GetCenteredTextBaseline(buttonY + buttonHeight / 2.0f, textScale);
    const char* declineLabel = "Not now";
    float labelPadding = 22.0f;
    float spacing = 6.0f;
    float runWidth = BendGUI::GetTextWidth(runLabel, textScale) + labelPadding;
    float declineWidth = BendGUI::GetTextWidth(declineLabel, textScale) + labelPadding;
    float promptWidth = BendGUI::GetTextWidth(prompt, textScale);

    float declineX = endX - declineWidth;
    float runX = declineX - spacing - runWidth;
    float promptX = runX - 12.0f - promptWidth;
    if (promptX < startX)
    {
        // No room for the sentence: the buttons still say what they do.
        promptX = -1.0f;
    }

    if (promptX >= 0.0f)
    {
        BendGUI::DrawText(prompt, promptX, baseline, textScale, Theme::TextLightGray);
    }

    bool isRunHovered = false;
    bool runClicked = BendGUI::DrawButtonWithText(runX, buttonY, runWidth, buttonHeight, runLabel, Theme::Button,
                                                  Theme::ButtonHover, Theme::TextLightGray, textScale, Theme::RadiusButton,
                                                  Theme::StrokeRegular, Theme::AppSign, &isRunHovered);

    bool isDeclineHovered = false;
    bool declineClicked = BendGUI::DrawButtonWithText(declineX, buttonY, declineWidth, buttonHeight, declineLabel,
                                                      Theme::Background, Theme::ButtonHover, Theme::TextGray, textScale,
                                                      Theme::RadiusButton, 0.0f, Theme::Border, &isDeclineHovered);

    isTrustPromptHovered = isRunHovered || isDeclineHovered;

    if (runClicked)
    {
        return 1;
    }
    if (declineClicked)
    {
        return -1;
    }
    return 0;
}

void EditorUIProjectScene::DrawUnbuiltNotice(float left, float right, float top, float height)
{
    if (right - left <= 0.0f || height <= 0.0f)
    {
        return;
    }

    // What the project waits on, and what the button does about it. A build
    // under way has nothing to answer.
    enum class Answer
    {
        None,
        Trust,
        Rebuild
    };
    ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();
    std::string message = "Not built yet";
    std::string detail;
    const char* buttonLabel = "Build it";
    Answer answer = Answer::Rebuild;
    if (builder->IsBusy())
    {
        // Under the popup, which says it, the viewport says nothing.
        if (isBuildPopupOpen)
        {
            return;
        }
        message = BuildingLabel(builder);
        answer = Answer::None;
    }
    else if (builder->PendingTrust().has_value())
    {
        message = "This project has code. Build it to see it.";
        answer = Answer::Trust;
    }
    else if (builder->WasDeclined())
    {
        message = "Not built: its code was not trusted";
        buttonLabel = "Ask again";
    }
    else if (!builder->LastFailure().empty())
    {
        message = "The build failed";
        detail = builder->LastFailure();
        buttonLabel = "Build again";
    }

    float centerX = (left + right) * 0.5f;
    float centerY = top + height * 0.5f;
    float messageScale = 0.5f;
    float detailScale = 0.4f;
    float buttonHeight = Theme::HeightButton;
    float gap = 14.0f;

    float messageY = (answer == Answer::None) ? centerY : centerY - (buttonHeight + gap) * 0.5f;
    float messageWidth = BendGUI::GetTextWidth(message, messageScale);
    BendGUI::DrawText(message, centerX - messageWidth * 0.5f, BendGUI::GetCenteredTextBaseline(messageY, messageScale),
                      messageScale, Theme::TextLightGray);

    // One line of the failure, cut to the width it has: the rest is in the log.
    float buttonY = messageY + gap;
    if (!detail.empty())
    {
        float availableWidth = (right - left) - 40.0f;
        if (BendGUI::GetTextWidth(detail, detailScale) > availableWidth)
        {
            while (!detail.empty() && BendGUI::GetTextWidth(detail + "...", detailScale) > availableWidth)
            {
                detail.pop_back();
            }
            detail += "...";
        }
        float detailY = messageY + 24.0f;
        float detailWidth = BendGUI::GetTextWidth(detail, detailScale);
        BendGUI::DrawText(detail, centerX - detailWidth * 0.5f, BendGUI::GetCenteredTextBaseline(detailY, detailScale),
                          detailScale, Theme::AppSign);
        buttonY = detailY + gap;
    }

    if (answer == Answer::None)
    {
        return;
    }

    float labelScale = 0.42f;
    float buttonWidth = BendGUI::GetTextWidth(buttonLabel, labelScale) + 44.0f;
    float buttonX = centerX - buttonWidth * 0.5f;
    sidePanelCards.push_back({buttonX, buttonY, buttonWidth, buttonHeight});
    bool clicked = BendGUI::DrawButtonWithText(buttonX, buttonY, buttonWidth, buttonHeight, buttonLabel, Theme::Button,
                                               Theme::ButtonHover, Theme::TextLightGray, labelScale, Theme::RadiusButton,
                                               Theme::StrokeRegular, Theme::AppSign);
    if (!clicked)
    {
        return;
    }

    if (answer == Answer::Trust)
    {
        builder->TrustPendingCode();
    }
    else
    {
        RebuildProject();
    }
}

void EditorUIProjectScene::GoHome()
{
    // A field still being typed into is an edit that has not been written down
    // yet. Close it here, while the game is still loaded and can be asked what
    // it now says, and drop the history: it names objects in a world that is
    // about to be torn down.
    if (isEditSessionOpen)
    {
        CloseEditSession();
    }

    // So is a title still being typed: the Home button is drawn before the
    // title, so the click that leaves never reaches the field's own commit.
    if (BendGUI::IsInputActive(titleEditBuffer))
    {
        std::string currentTitle;
        {
            ProjectService& projectSvc = *Contexts::Get<ProjectService>();
            std::lock_guard<std::mutex> lock(projectSvc.projectMutex);
            currentTitle = projectSvc.activeProjectTitle;
        }
        CommitTitleEdit(currentTitle);
        BendGUI::ClearInputFocus();
    }

    // Before the history is dropped, because stopping puts back the history
    // Play found.
    StopPlayMode();

    undoStack.clear();
    redoStack.clear();

    // The home screen lists saved projects, so the active one has to go back into
    // that list before we leave. Empty the 3D view too: the next project opened
    // from home rebuilds it from its own spec.
    // The game goes the same way the project does: unloaded here, so its GL
    // resources are released while the context is still current. The next
    // project opened from Home builds its own game, which loads its own scene.
    Contexts::Get<GameHost>()->Clear();
    Contexts::Get<ProjectBuilder>()->ForgetProject();
    Contexts::Get<ProjectService>()->StashActiveProject();
    isExportPopupOpen = false;
    ui.SetScene(EditorScene::Home);
}

void EditorUIProjectScene::DrawAdjustPopup(int win_w, int win_h)
{
    // GLFW's Escape. Input.h keeps GLFW out of the headers, as the shortcuts do.
    const int escapeKey = 256;
    bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    bool pressedEscape = isEscapeDown && !wasEscapeDown;
    wasEscapeDown = isEscapeDown;

    float popupWidth = Theme::PopupWidth;
    float popupHeight = PopupHeight((float)win_h);
    float popupX = ((float)win_w - popupWidth) / 2.0f;
    float popupY = PopupTop();
    float padding = 24.0f;

    // The dim over the whole window is itself a button: a click that lands on
    // it outside the popup is the ordinary way to dismiss one. A click inside
    // the popup lands on it too, and is told apart by where the pointer is.
    // It leaves the cursor alone, or the pointer would be a hand everywhere.
    glm::vec4 dimColor = Theme::Dim;
    bool clickedDim = BendGUI::DrawButton(0.0f, 0.0f, (float)win_w, (float)win_h, dimColor, dimColor, 0.0f, 0.0f,
                                          glm::vec4(0.0f), nullptr, false);
    bool isPointerInPopup = (uiSvc->currentMouseX >= popupX && uiSvc->currentMouseX <= popupX + popupWidth &&
                             uiSvc->currentMouseY >= popupY && uiSvc->currentMouseY <= popupY + popupHeight);

    BendGUI::DrawPanel(popupX, popupY, popupWidth, popupHeight, Theme::Background, Theme::RadiusPanel, Theme::StrokeRegular, Theme::Border);

    float titleScale = Theme::LabelScale;
    float titleBaseline = BendGUI::GetCenteredTextBaseline(popupY + padding + 12.0f, titleScale);
    BendGUI::DrawText("Adjust", popupX + padding, titleBaseline, titleScale, Theme::TextLightGray);

    float separatorY = popupY + padding + 36.0f;
    BendGUI::DrawSeparatorHorizontal(popupX, separatorY, popupWidth, Theme::StrokeRegular, Theme::Border);

    float bodyScale = Theme::LabelScale;
    float rowY = separatorY + padding;
    float lightingHeight = DrawLightingSetting(popupX + padding, rowY, popupWidth - padding * 2.0f, bodyScale);
    if (lightingHeight > 0.0f)
    {
        rowY += lightingHeight + 16.0f;
    }
    float skyModelHeight = DrawSkyModelSetting(popupX + padding, rowY, popupWidth - padding * 2.0f, bodyScale);
    if (skyModelHeight > 0.0f)
    {
        rowY += skyModelHeight + 16.0f;
    }
    // A physical sky's colour is the atmosphere's: the Sky color row is for
    // the other kind.
    ComponentField skyModel;
    bool isPhysicalSky = ReadEnvironmentField("sky", skyModel) && skyModel.text == "physical";
    bool drewSkyColor = !isPhysicalSky && DrawSkyColorSetting(popupX + padding, rowY, popupWidth - padding * 2.0f,
                                                              popupY + popupHeight - padding, bodyScale);
    if (!drewSkyColor && lightingHeight <= 0.0f && skyModelHeight <= 0.0f)
    {
        BendGUI::DrawText("Nothing to set yet.", popupX + padding, rowY + 12.0f, bodyScale, Theme::TextGray);
    }

    // No buttons of its own, as Home's settings popup has none: Escape or a
    // click outside closes it. Escape closes the sky's picker card first.
    if (pressedEscape && skyColorField.IsOpen())
    {
        skyColorField.Close();
        PersistAuthoredScene();
    }
    else if (pressedEscape || (clickedDim && !isPointerInPopup))
    {
        isAdjustPopupOpen = false;
        skyColorField.Close();
        PersistAuthoredScene();
    }
}

bool EditorUIProjectScene::DrawSkyColorSetting(float x, float y, float width, float bottom, float scale)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    std::vector<ComponentField> fields;
    if (activeGame == nullptr || !activeGame->ReadEnvironment(fields))
    {
        return false;
    }
    auto skyField = std::find_if(fields.begin(), fields.end(),
                                 [](const ComponentField& field) { return field.name == "skyColor"; });
    if (skyField == fields.end())
    {
        return false;
    }

    // Default and the colour are small buttons, as the Inspector's are.
    float rowHeight = Theme::HeightButtonSmall;
    BendGUI::DrawText("Sky color", x, BendGUI::GetCenteredTextBaseline(y + rowHeight * 0.5f, scale), scale,
                      Theme::TextLightGray);

    // Right to left, as a colour's row in Home's settings is: the colour
    // where a field is, against the row's right edge, then Default while
    // there is a sky to clear.
    const char* defaultLabel = "Default";
    float defaultWidth = BendGUI::GetTextWidth(defaultLabel, scale) + 24.0f;
    float fieldWidth = 120.0f;
    float fieldX = x + width - fieldWidth;
    float defaultX = fieldX - 8.0f - defaultWidth;

    // The colour the Game view shows behind the scene: the sky's own, and
    // the scene background for a scene with no sky of its own.
    glm::vec4 skyColor = Theme::SceneBackground;
    TryParseHexColor(skyField->text, skyColor);
    skyColorField.DrawSwatch(skyField->name, fieldX, y, fieldWidth, rowHeight,
                             Vector4(skyColor.r, skyColor.g, skyColor.b, 1.0f), false);

    // Back to the editor's scene background, which is no sky at all.
    bool hasSky = !skyField->text.empty();
    if (hasSky)
    {
        if (BendGUI::DrawButtonWithText(defaultX, y, defaultWidth, rowHeight, defaultLabel, Theme::Button,
                                        Theme::ButtonHover, Theme::TextLightGray, scale, Theme::RadiusButtonSmall,
                                        Theme::StrokeRegular, Theme::Border))
        {
            SetSkyColor("");
        }
    }

    // The card: each colour a drag or the hex reaches drawn at once, and the
    // scene written to its file when the drag or the hex lets go.
    Vector4 pickedColor;
    if (skyColorField.DrawCard(x, y, bottom, pickedColor))
    {
        ComponentField picked = *skyField;
        picked.text = Theme::ToHex(pickedColor);
        activeGame->WriteEnvironment({picked});
    }
    if (skyColorField.FinishedEditing())
    {
        PersistAuthoredScene();
    }
    return true;
}

float EditorUIProjectScene::DrawLightingSetting(float x, float y, float width, float scale)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    std::vector<ComponentField> fields;
    if (activeGame == nullptr || !activeGame->ReadEnvironment(fields))
    {
        return 0.0f;
    }
    auto lightingField = std::find_if(fields.begin(), fields.end(),
                                      [](const ComponentField& field) { return field.name == "lighting"; });
    if (lightingField == fields.end() || lightingField->choices.empty())
    {
        return 0.0f;
    }

    float rowHeight = Theme::HeightButtonSmall;
    BendGUI::DrawText("Lighting", x, BendGUI::GetCenteredTextBaseline(y + rowHeight * 0.5f, scale), scale,
                      Theme::TextLightGray);

    // One button that steps to the next choice, as the Inspector draws a
    // choice, against the row's right edge where the sky's colour is.
    bool isPathTraced = lightingField->text == "pathTraced";
    const char* label = isPathTraced ? "Path traced" : "Raster";
    float fieldWidth = 120.0f;
    float fieldX = x + width - fieldWidth;
    if (BendGUI::DrawButtonWithText(fieldX, y, fieldWidth, rowHeight, label, Theme::Button, Theme::ButtonHover,
                                    Theme::TextLightGray, scale, Theme::RadiusButtonSmall, Theme::StrokeRegular,
                                    Theme::Border))
    {
        std::vector<std::string>::const_iterator current =
            std::find(lightingField->choices.begin(), lightingField->choices.end(), lightingField->text);
        size_t next = (current == lightingField->choices.end())
                          ? 0
                          : static_cast<size_t>(current - lightingField->choices.begin() + 1) %
                                lightingField->choices.size();
        SetLighting(lightingField->choices[next]);
    }

    // What the choice does here: path traced on a machine that can, and why
    // not where it cannot (an Intel Mac, Windows, a stopped GPU frame).
    std::string status;
    if (!isPathTraced)
    {
        status = "The raster renderer, as every scene has been drawn.";
    }
    else
    {
        RayTracingService* tracer = Contexts::Get<RayTracingService>();
        std::string whyNot = tracer->WhyNotTraced();
        status = (whyNot != "nothing stops it") ? "Drawn raster here, because " + whyNot + "."
                                                : "Traced on this machine, in the Game view and the Scene view.";
    }
    float statusScale = scale * 0.9f;
    float statusY = y + rowHeight + 6.0f;
    BendGUI::DrawText(status.c_str(), x, BendGUI::GetCenteredTextBaseline(statusY + 9.0f, statusScale), statusScale,
                      Theme::TextGray);
    return rowHeight + 6.0f + 18.0f;
}

float EditorUIProjectScene::DrawSkyModelSetting(float x, float y, float width, float scale)
{
    ComponentField skyField;
    ComponentField exposureField;
    if (!ReadEnvironmentField("sky", skyField) || skyField.choices.empty())
    {
        return 0.0f;
    }
    bool hasExposure = ReadEnvironmentField("ev100", exposureField);

    float rowHeight = Theme::HeightButtonSmall;
    BendGUI::DrawText("Sky", x, BendGUI::GetCenteredTextBaseline(y + rowHeight * 0.5f, scale), scale,
                      Theme::TextLightGray);
    bool isPhysical = skyField.text == "physical";
    float fieldWidth = 120.0f;
    float fieldX = x + width - fieldWidth;
    if (BendGUI::DrawButtonWithText(fieldX, y, fieldWidth, rowHeight, isPhysical ? "Physical" : "Color",
                                    Theme::Button, Theme::ButtonHover, Theme::TextLightGray, scale,
                                    Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border))
    {
        SetSkyModel(isPhysical ? "color" : "physical");
    }

    char exposureText[32];
    std::snprintf(exposureText, sizeof(exposureText), "%g", hasExposure ? exposureField.number : 15.0f);
    std::string status = isPhysical ? std::string("An atmosphere over the sun, lit in lux, seen at EV100 ") +
                                          exposureText + "."
                                    : "One colour behind the scene, set below.";
    float statusScale = scale * 0.9f;
    float statusY = y + rowHeight + 6.0f;
    BendGUI::DrawText(status.c_str(), x, BendGUI::GetCenteredTextBaseline(statusY + 9.0f, statusScale), statusScale,
                      Theme::TextGray);
    return rowHeight + 6.0f + 18.0f;
}

bool EditorUIProjectScene::ReadEnvironmentField(const std::string& name, ComponentField& outField) const
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    std::vector<ComponentField> fields;
    if (activeGame == nullptr || !activeGame->ReadEnvironment(fields))
    {
        return false;
    }
    auto found = std::find_if(fields.begin(), fields.end(),
                              [&name](const ComponentField& field) { return field.name == name; });
    if (found == fields.end())
    {
        return false;
    }
    outField = *found;
    return true;
}

bool EditorUIProjectScene::SetSkyModel(const std::string& model)
{
    ComponentField skyField;
    if (!ReadEnvironmentField("sky", skyField) ||
        std::find(skyField.choices.begin(), skyField.choices.end(), model) == skyField.choices.end())
    {
        return false;
    }
    if (skyField.text == model)
    {
        return true;
    }
    skyField.text = model;
    if (!Contexts::Get<GameHost>()->ActiveGame()->WriteEnvironment({skyField}))
    {
        return false;
    }
    PersistAuthoredScene();
    return true;
}

bool EditorUIProjectScene::SetExposureValue(float ev100)
{
    ComponentField exposureField;
    if (!ReadEnvironmentField("ev100", exposureField))
    {
        return false;
    }
    if (exposureField.number == ev100)
    {
        return true;
    }
    exposureField.number = ev100;
    if (!Contexts::Get<GameHost>()->ActiveGame()->WriteEnvironment({exposureField}))
    {
        return false;
    }
    PersistAuthoredScene();
    return true;
}

bool EditorUIProjectScene::SetCameraFields(const std::vector<ComponentField>& fields)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    std::vector<ComponentField> written;
    for (const ComponentField& field : fields)
    {
        ComponentField current;
        if (!ReadEnvironmentField(field.name, current))
        {
            return false;
        }
        current.number = field.number;
        current.text = field.text;
        current.toggle = field.toggle;
        written.push_back(current);
    }
    if (written.empty())
    {
        return true;
    }
    // A write that changes nothing is a write that was asked for.
    activeGame->WriteEnvironment(written);
    for (const ComponentField& field : written)
    {
        ComponentField now;
        ReadEnvironmentField(field.name, now);
        bool held = (field.kind == ComponentField::Kind::Number) ? now.number == field.number
                  : (field.kind == ComponentField::Kind::Toggle) ? now.toggle == field.toggle
                                                                 : now.text == field.text;
        if (!held)
        {
            return false;
        }
    }
    PersistAuthoredScene();
    return true;
}

bool EditorUIProjectScene::OpenSkyColorPicker()
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    std::vector<ComponentField> fields;
    if (activeGame == nullptr || !activeGame->ReadEnvironment(fields))
    {
        return false;
    }
    auto skyField = std::find_if(fields.begin(), fields.end(),
                                 [](const ComponentField& field) { return field.name == "skyColor"; });
    if (skyField == fields.end())
    {
        return false;
    }
    if (!isAdjustPopupOpen)
    {
        isAdjustPopupOpen = true;
        // Escape held from before the popup opened is not a request to close it.
        wasEscapeDown = true;
    }
    glm::vec4 skyColor = Theme::SceneBackground;
    TryParseHexColor(skyField->text, skyColor);
    skyColorField.Open(skyField->name, Vector4(skyColor.r, skyColor.g, skyColor.b, 1.0f), false);
    return true;
}

bool EditorUIProjectScene::SetSkyColor(const std::string& color)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    std::vector<ComponentField> fields;
    if (activeGame == nullptr || !activeGame->ReadEnvironment(fields))
    {
        return false;
    }
    auto skyField = std::find_if(fields.begin(), fields.end(),
                                 [](const ComponentField& field) { return field.name == "skyColor"; });
    if (skyField == fields.end())
    {
        return false;
    }

    ComponentField written = *skyField;
    written.text = color;
    if (!activeGame->WriteEnvironment({written}))
    {
        return false;
    }
    PersistAuthoredScene();
    return true;
}

bool EditorUIProjectScene::SetLighting(const std::string& lighting)
{
    IGame* activeGame = Contexts::Get<GameHost>()->ActiveGame();
    std::vector<ComponentField> fields;
    if (activeGame == nullptr || !activeGame->ReadEnvironment(fields))
    {
        return false;
    }
    auto lightingField = std::find_if(fields.begin(), fields.end(),
                                      [](const ComponentField& field) { return field.name == "lighting"; });
    if (lightingField == fields.end())
    {
        return false;
    }
    if (lightingField->text == lighting)
    {
        return true;
    }

    ComponentField written = *lightingField;
    written.text = lighting;
    if (!activeGame->WriteEnvironment({written}))
    {
        return false;
    }
    PersistAuthoredScene();
    return true;
}

void EditorUIProjectScene::UpdateBuildPopup()
{
    // A build that has just begun is a new one: its popup comes up again even
    // if the last one's was hidden.
    bool isBuildBusy = Contexts::Get<ProjectBuilder>()->IsBusy();
    if (isBuildBusy && !wasBuildBusy)
    {
        buildBusySince = std::chrono::steady_clock::now();
        isBuildPopupHidden = false;
    }
    wasBuildBusy = isBuildBusy;

    // The Build card open shows the build in its place (project-flow.md M2 b).
    isBuildPopupOpen = isBuildBusy && !isBuildPopupHidden && flow.card != "build" &&
                       std::chrono::steady_clock::now() - buildBusySince >= kBuildPopupDelay;
}

void EditorUIProjectScene::DrawBuildPopup(int win_w, int win_h)
{
    // GLFW's Escape, as the Adjust popup reads it.
    const int escapeKey = 256;
    bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    bool pressedEscape = isEscapeDown && !wasEscapeDown;
    wasEscapeDown = isEscapeDown;

    // The Adjust popup's frame: the same dim, panel, title and button. The
    // dim is only drawn: a click on it does nothing, since a build is not
    // something to wave away by missing the popup. Its layer covers the editor,
    // so the click reaches nothing else either, but for Home, drawn again
    // over it below, and the window's own buttons and drag strip, which are
    // above it.
    float popupWidth = Theme::PopupWidth;
    float popupHeight = std::min(220.0f, (float)win_h - 32.0f);
    float popupX = ((float)win_w - popupWidth) / 2.0f;
    float popupY = ((float)win_h - popupHeight) / 2.0f;
    float padding = 24.0f;

    glm::vec4 dimColor = Theme::Dim;
    BendGUI::DrawPanel(0.0f, 0.0f, (float)win_w, (float)win_h, dimColor);

    // Home, lit over the dim where the bar has it: a long build is not a
    // reason to be kept in the project, and leaving is what Cancel does.
    // Drawn in this layer, so it takes the click the dim would. A tab's Home
    // is in its window's strip, which no popup of the tab's covers.
    bool isHomeHovered = false;
    if (homeButtonWidth > 0.0f && DrawHomeButton(&isHomeHovered))
    {
        isBuildPopupOpen = false;
        GoHome();
        return;
    }

    BendGUI::DrawPanel(popupX, popupY, popupWidth, popupHeight, Theme::Background, Theme::RadiusPanel, Theme::StrokeRegular, Theme::Border);

    float titleScale = 0.55f;
    float titleBaseline = BendGUI::GetCenteredTextBaseline(popupY + padding + 12.0f, titleScale);
    BendGUI::DrawText("Building", popupX + padding, titleBaseline, titleScale, Theme::TextLightGray);

    float separatorY = popupY + padding + 36.0f;
    BendGUI::DrawSeparatorHorizontal(popupX, separatorY, popupWidth, Theme::StrokeRegular, Theme::Border);

    // Which project, copied out under the lock the reply worker writes it under.
    std::string projectTitle;
    {
        ProjectService& projectSvc = *Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectSvc.projectMutex);
        projectTitle = projectSvc.activeProjectTitle;
    }

    // What the build is doing: its compiles counted, the link after them, or —
    // before they begin, and for a project's own build — only that it runs.
    size_t finished = 0;
    size_t needed = 0;
    bool hasProgress = Contexts::Get<ProjectBuilder>()->CompileProgress(finished, needed);
    std::string status = "Getting the build ready...";
    float fraction = 0.0f;
    if (hasProgress && finished < needed)
    {
        status = "Compiling " + std::to_string(finished) + " of " + std::to_string(needed) +
                 (needed == 1 ? " file" : " files");
        fraction = (float)finished / (float)needed;
    }
    else if (hasProgress)
    {
        status = "Linking...";
        fraction = 1.0f;
    }

    float bodyScale = 0.42f;
    float textWidth = popupWidth - padding * 2.0f;
    if (BendGUI::GetTextWidth(projectTitle, bodyScale) > textWidth)
    {
        while (!projectTitle.empty() && BendGUI::GetTextWidth(projectTitle + "...", bodyScale) > textWidth)
        {
            projectTitle.pop_back();
        }
        projectTitle += "...";
    }
    float projectY = separatorY + padding + 4.0f;
    BendGUI::DrawText(projectTitle, popupX + padding, BendGUI::GetCenteredTextBaseline(projectY, bodyScale), bodyScale,
                      Theme::TextLightGray);
    float statusY = projectY + 26.0f;
    BendGUI::DrawText(status, popupX + padding, BendGUI::GetCenteredTextBaseline(statusY, bodyScale), bodyScale,
                      Theme::TextGray);

    // The bar: a track, and as much of it filled as the compiles have come. A
    // fill thinner than its own rounding is left out rather than drawn bent.
    // The track is a hairline, so it is the border colour itself rather than
    // a bordered panel, which at this height would be all border.
    float barHeight = 0.5f;
    float barY = statusY + 22.0f;
    float barRadius = barHeight / 2.0f;
    BendGUI::DrawPanel(popupX + padding, barY, textWidth, barHeight, Theme::Border, barRadius);
    float fillWidth = textWidth * fraction;
    if (fillWidth >= barHeight)
    {
        BendGUI::DrawPanel(popupX + padding, barY, fillWidth, barHeight, Theme::AppSign, barRadius);
    }

    const char* cancelLabel = "Cancel";
    float cancelScale = 0.45f;
    float cancelHeight = Theme::HeightButton;
    float cancelWidth = BendGUI::GetTextWidth(cancelLabel, cancelScale) + 32.0f;
    float cancelX = popupX + popupWidth - padding - cancelWidth;
    float cancelY = popupY + popupHeight - padding - cancelHeight;
    bool clickedCancel = BendGUI::DrawButtonWithText(cancelX, cancelY, cancelWidth, cancelHeight, cancelLabel,
                                                     Theme::Button, Theme::ButtonHover, Theme::TextLightGray, cancelScale,
                                                     Theme::RadiusButton, Theme::StrokeRegular, Theme::Border);

    // Cancel gives up on the project: Home, which stops the build
    // (ProjectBuilder::ForgetProject) and keeps what it had compiled.
    if (clickedCancel)
    {
        isBuildPopupOpen = false;
        GoHome();
        return;
    }

    // Hidden for this build; the build goes on, and the top bar counts it.
    if (pressedEscape)
    {
        isBuildPopupHidden = true;
        isBuildPopupOpen = false;
    }
}

int EditorUIProjectScene::StartExport(bool revealWhenDone, ProjectBuilder::Target target, bool development)
{
    // The Export screen shows it either way; the run is the export's own. The
    // popup that asked for it, or one export_project found up, has had its
    // answer.
    isExportPopupOpen = false;
    ui.SetScene(EditorScene::Export);
    return ui.GetExportScene().StartProjectBuild(revealWhenDone, target, development);
}

void EditorUIProjectScene::OpenExportPopup()
{
    macExportWhyNot = EditorUIExportScene::PlatformUnavailability("macos");
    windowsExportWhyNot = EditorUIExportScene::PlatformUnavailability("windows");
    {
        ProjectService& projectService = *Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService.projectMutex);
        isExportByOwnBuild = !projectService.activeProjectBuild.empty();
    }
    isExportPopupOpen = true;
    // Escape held from before the popup opened is not a request to close it.
    wasEscapeDown = true;
}

void EditorUIProjectScene::DrawExportPopup(int win_w, int win_h)
{
    // GLFW's Escape, as the other popups read it.
    const int escapeKey = 256;
    bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    bool pressedEscape = isEscapeDown && !wasEscapeDown;
    wasEscapeDown = isEscapeDown;

    // The two choices, in the order the popup lists them: the platform as
    // export_project names it, as the button says it, and what is said under
    // the button — why it cannot be chosen, or else what it makes.
    struct ExportChoice
    {
        const char* platform;
        const char* label;
        std::string note;
        bool isChoosable;
    };
    std::string ownBuildMakes = "Whatever the project's own build command makes.";
#ifdef _WIN32
    std::string windowsMakes = "A folder for 64-bit Windows, unsigned, in the project's export folder.";
#else
    std::string windowsMakes = "A folder and its .zip for 64-bit Windows, unsigned, in the project's export folder.";
#endif
    std::string macMakes = "A signed .app, in the project's export folder.";
    const int choiceCount = 2;
    ExportChoice choices[choiceCount] = {
        {"macos", "macOS", macExportWhyNot.empty() ? (isExportByOwnBuild ? ownBuildMakes : macMakes) : macExportWhyNot,
         macExportWhyNot.empty()},
        {"windows", "Windows",
         windowsExportWhyNot.empty() ? (isExportByOwnBuild ? ownBuildMakes : windowsMakes) : windowsExportWhyNot,
         windowsExportWhyNot.empty()}};

    // The build popup's frame, side by side buttons under its lines, and as
    // tall as the longer of the notes under them needs.
    float popupWidth = Theme::PopupWidth;
    float padding = 24.0f;
    float textWidth = popupWidth - padding * 2.0f;
    float choiceGap = 12.0f;
    float choiceWidth = (textWidth - choiceGap) / 2.0f;
    float choiceHeight = Theme::HeightButtonBig;
    float noteScale = 0.38f;
    float noteLineHeight = 18.0f;
    std::vector<std::string> noteLines[choiceCount];
    size_t noteLineCount = 1;
    for (int choiceIndex = 0; choiceIndex < choiceCount; ++choiceIndex)
    {
        noteLines[choiceIndex] = BendGUI::WrapText(choices[choiceIndex].note, choiceWidth, noteScale);
        noteLineCount = std::max(noteLineCount, noteLines[choiceIndex].size());
    }
    // From the popup's top: its separator, the project's line and the
    // question's (their middles), the buttons, the notes and Cancel.
    float separatorOffset = padding + 36.0f;
    float projectOffset = separatorOffset + padding + 4.0f;
    float questionOffset = projectOffset + 26.0f;
    float choicesOffset = questionOffset + 22.0f;
    float notesOffset = choicesOffset + choiceHeight + 8.0f;
    float cancelOffset = notesOffset + (float)noteLineCount * noteLineHeight + 16.0f;
    float popupHeight = cancelOffset + Theme::HeightButton + padding;
    float popupX = ((float)win_w - popupWidth) / 2.0f;
    float popupY = std::max(((float)win_h - popupHeight) / 2.0f, 16.0f);

    // The Adjust popup's dim: a click on it outside the popup closes it, as
    // Cancel does. A click inside lands on it too, and is told apart by where
    // the pointer is.
    glm::vec4 dimColor = Theme::Dim;
    bool clickedDim = BendGUI::DrawButton(0.0f, 0.0f, (float)win_w, (float)win_h, dimColor, dimColor, 0.0f, 0.0f,
                                          glm::vec4(0.0f), nullptr, false);
    bool isPointerInPopup = (uiSvc->currentMouseX >= popupX && uiSvc->currentMouseX <= popupX + popupWidth &&
                             uiSvc->currentMouseY >= popupY && uiSvc->currentMouseY <= popupY + popupHeight);

    BendGUI::DrawPanel(popupX, popupY, popupWidth, popupHeight, Theme::Background, Theme::RadiusPanel,
                       Theme::StrokeRegular, Theme::Border);

    float titleScale = 0.55f;
    float titleBaseline = BendGUI::GetCenteredTextBaseline(popupY + padding + 12.0f, titleScale);
    BendGUI::DrawText("Export", popupX + padding, titleBaseline, titleScale, Theme::TextLightGray);
    BendGUI::DrawSeparatorHorizontal(popupX, popupY + separatorOffset, popupWidth, Theme::StrokeRegular,
                                     Theme::Border);

    // Which project, copied out under the lock the reply worker writes it under.
    std::string projectTitle;
    {
        ProjectService& projectSvc = *Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectSvc.projectMutex);
        projectTitle = projectSvc.activeProjectTitle;
    }
    float bodyScale = 0.42f;
    if (BendGUI::GetTextWidth(projectTitle, bodyScale) > textWidth)
    {
        while (!projectTitle.empty() && BendGUI::GetTextWidth(projectTitle + "...", bodyScale) > textWidth)
        {
            projectTitle.pop_back();
        }
        projectTitle += "...";
    }
    BendGUI::DrawText(projectTitle, popupX + padding,
                      BendGUI::GetCenteredTextBaseline(popupY + projectOffset, bodyScale), bodyScale,
                      Theme::TextLightGray);
    BendGUI::DrawText("Which platform is it for?", popupX + padding,
                      BendGUI::GetCenteredTextBaseline(popupY + questionOffset, bodyScale), bodyScale, Theme::TextGray);

    std::string chosenPlatform;
    for (int choiceIndex = 0; choiceIndex < choiceCount; ++choiceIndex)
    {
        const ExportChoice& choice = choices[choiceIndex];
        float choiceX = popupX + padding + (choiceWidth + choiceGap) * (float)choiceIndex;

        // One that cannot be chosen stays where it is, as the shading buttons
        // do where they would change nothing: dimmed, unlit by the pointer
        // and deaf to a click, with why under it.
        glm::vec4 restColor = choice.isChoosable ? glm::vec4(Theme::Button) : glm::vec4(Theme::Background);
        glm::vec4 hoverColor = choice.isChoosable ? glm::vec4(Theme::ButtonHover) : restColor;
        glm::vec4 labelColor = Theme::TextLightGray;
        if (!choice.isChoosable)
        {
            labelColor = Theme::TextGray;
            labelColor.a *= 0.45f;
        }
        bool clicked = BendGUI::DrawButtonWithText(choiceX, popupY + choicesOffset, choiceWidth, choiceHeight,
                                                   choice.label, restColor, hoverColor, labelColor, 0.5f,
                                                   Theme::RadiusButtonBig, Theme::StrokeRegular, Theme::Border,
                                                   nullptr, choice.isChoosable);
        if (clicked && choice.isChoosable)
        {
            chosenPlatform = choice.platform;
        }

        float noteY = popupY + notesOffset;
        for (const std::string& line : noteLines[choiceIndex])
        {
            BendGUI::DrawText(line, choiceX, BendGUI::GetCenteredTextBaseline(noteY + noteLineHeight / 2.0f, noteScale),
                              noteScale, Theme::TextGray);
            noteY += noteLineHeight;
        }
    }

    const char* cancelLabel = "Cancel";
    float cancelScale = 0.45f;
    float cancelHeight = Theme::HeightButton;
    float cancelWidth = BendGUI::GetTextWidth(cancelLabel, cancelScale) + 32.0f;
    float cancelX = popupX + popupWidth - padding - cancelWidth;
    bool clickedCancel = BendGUI::DrawButtonWithText(cancelX, popupY + cancelOffset, cancelWidth, cancelHeight,
                                                     cancelLabel, Theme::Button, Theme::ButtonHover,
                                                     Theme::TextLightGray, cancelScale, Theme::RadiusButton,
                                                     Theme::StrokeRegular, Theme::Border);

    // A choice is export_project's export. Shown in Finder when it is done
    // only for a hand: while an agent drives, the click was the agent's, since
    // the user's pointer is kept off everything but the chat then.
    if (!chosenPlatform.empty())
    {
        LogService::Log("[Action] Export popup: " + chosenPlatform + ".");
        StartExport(!Contexts::Get<AgentServer>()->IsDriving(), EditorUIExportScene::PlatformTarget(chosenPlatform),
                    EditorUIExportScene::IsDevelopmentDefault());
        return;
    }
    if (clickedCancel || pressedEscape || (clickedDim && !isPointerInPopup))
    {
        LogService::Log("[Action] Export popup closed without exporting.");
        isExportPopupOpen = false;
    }
}

void EditorUIProjectScene::PlayClicked()
{
    // The host owns the run; this button is only the two ends of one. An
    // editor's Play is a rehearsal, so it starts the kind that can be taken
    // back: the world is kept first and Stop puts it back, which is what makes a
    // run something to watch rather than something that happens to the project.
    GameHost* gameHost = Contexts::Get<GameHost>();
    if (gameHost->IsRunning())
    {
        StopPlayMode();
    }
    else
    {
        // Nothing needs doing first to make a crash during the run cheap:
        // every edit has already been written to disk by the path that made
        // it (CommitTransformEdit, an AI reply's own save), and an open field
        // is closed just below.
        // An edit typed before Play is the project's: commit it now, while
        // committing still writes it down, rather than on the first frame of the
        // run when the click on Play takes the field's focus away.
        if (isEditSessionOpen)
        {
            CloseEditSession();
        }

        undoStackAtPlay = undoStack;
        redoStackAtPlay = redoStack;
        gameHost->StartUndoableRun();
    }

    LogService::Log(std::string("[Action] Play button toggled: ") + (gameHost->IsRunning() ? "ON" : "OFF"));

    // Custom GUI uses the text so native toolbar update is deprecated, but kept safe.
    if (window) {
        BendGUI::UpdateToolbarItemIcon(window, "play-button", gameHost->IsRunning() ? "stop.fill" : "play.fill");
    }
}
float EditorUIProjectScene::DrawViewModeToggle(float startX, float buttonY, float buttonHeight)
{
    isViewToggleHovered = false;

    GameHost* gameHost = Contexts::Get<GameHost>();
    if (gameHost->ActiveGame() == nullptr)
    {
        // No viewport to choose a view of. Hand back the start so whatever comes
        // next sits where the toggle would have ended.
        return startX;
    }

    // The same two, in the same order, for every game: Scene first, because that
    // is the one a project opens in.
    const GameView views[] = {GameView::Scene, GameView::Game};
    const char* viewNames[] = {"Scene", "Game"};
    const int viewCount = 2;

    float textScale = kTopBarTextScale;
    float labelPadding = 22.0f;
    // The two sit in a pill of their own (project-flow.md D7, as the
    // mockup's), so they read apart from the workspace's name before them:
    // the live one lit inside it, its text bright, the other dim.
    const float inset = 2.0f;
    float pillWidth = inset;
    for (int viewIndex = 0; viewIndex < viewCount; ++viewIndex)
    {
        pillWidth += BendGUI::GetTextWidth(viewNames[viewIndex], textScale) + labelPadding;
    }
    pillWidth += inset;
    BendGUI::DrawPanel(startX, buttonY, pillWidth, buttonHeight, Theme::Button, Theme::RadiusButton);
    float roundness = std::max(0.0f, Theme::RadiusButton - inset);
    float currentX = startX + inset;

    for (int viewIndex = 0; viewIndex < viewCount; ++viewIndex)
    {
        const char* label = viewNames[viewIndex];
        bool isActive = (views[viewIndex] == gameHost->ActiveView());
        float buttonWidth = BendGUI::GetTextWidth(label, textScale) + labelPadding;
        glm::vec4 restColor = isActive ? glm::vec4(Theme::ButtonHover) : glm::vec4(Theme::Button);
        glm::vec4 textColor = isActive ? Theme::TextLightGray : Theme::TextGray;

        bool isButtonHovered = false;
        bool clicked = BendGUI::DrawButtonWithText(currentX, buttonY + inset, buttonWidth, buttonHeight - inset * 2.0f,
                                                   label, restColor, Theme::ButtonHover, textColor, textScale, roundness,
                                                   0.0f, Theme::Border, &isButtonHovered);
        isViewToggleHovered = isViewToggleHovered || isButtonHovered;

        if (clicked)
        {
            gameHost->SetActiveView(views[viewIndex]);
        }

        currentX += buttonWidth;
    }

    return startX + pillWidth;
}

void EditorUIProjectScene::SetChatShown(bool shown)
{
    isChatCardShown = shown;
    if (shown)
    {
        // Opened to type into, as a palette is: the user's keys, the chat layer's.
        BendGUI::FocusInput(chatPromptBuffer, BendGUI::SecondInputSource);
        chatScroll = -1.0e7f;
    }
    else
    {
        BendGUI::ClearInputFocus();
    }
}

bool EditorUIProjectScene::SendChatPrompt(const std::string& prompt)
{
    AIService* aiService = Contexts::Get<AIService>();
    if (prompt.empty() || aiService->isAIGenerating.load())
    {
        return false;
    }
    aiService->ExecuteAIPrompt(prompt);
    return aiService->isAIGenerating.load();
}

bool EditorUIProjectScene::StopArchitect()
{
    return Contexts::Get<AIService>()->RequestStop();
}

bool EditorUIProjectScene::UndoArchitectTurn(bool evenIfChanged, std::string& outMessage)
{
    std::string directory = ProjectBuilder::ActiveProject().directory;
    if (directory.empty() || !Contexts::Get<AIService>()->UndoLastTurn(directory, evenIfChanged, outMessage))
    {
        return false;
    }
    CloseOpenEditSessions();
    // What the editor's undo remembers is of a world that is going.
    undoStack.clear();
    redoStack.clear();
    chatUndoableAge = 1000;
    isChatUndoArmed = false;
    RebuildProject();
    return true;
}

void EditorUIProjectScene::DrawChatCard(float cardX, float top, float cardWidth, float bottom)
{
    AIService* aiService = Contexts::Get<AIService>();
    bool isWriting = aiService->isAIGenerating.load();
    AIService::TurnProgress turn = aiService->ReadTurnProgress();
    chatFrames++;

    float cardHeight = std::max(bottom - top, 0.0f);
    const float borderWidth = Theme::StrokeRegular;
    // A popup's shadow, as the menus have, wider for its size: it floats over
    // the editor rather than sitting in it.
    const float shadowBlur = 28.0f;
    const float shadowOffsetY = 6.0f;
    BendGUI::DrawDropShadow(cardX, top, cardWidth, cardHeight, Theme::MenuShadow, shadowBlur, shadowOffsetY,
                            Theme::RadiusPanel);
    BendGUI::DrawPanel(cardX, top, cardWidth, cardHeight, Theme::Background, Theme::RadiusPanel, borderWidth,
                       Theme::Border);
    BendGUI::BeginRoundedClip(cardX + borderWidth, top + borderWidth, cardWidth - (borderWidth * 2.0f),
                              cardHeight - (borderWidth * 2.0f), Theme::RadiusPanel - borderWidth);

    float inset = Theme::CardPadding();
    float labelScale = Theme::LabelScale;
    float lineHeight = 17.0f;
    float contentLeft = cardX + inset;
    float contentWidth = cardWidth - (inset * 2.0f);

    // The title row: what it is, and what it is doing.
    float titleCentre = top + inset + Theme::HeightButtonSmall * 0.5f;
    BendGUI::DrawText("Architect", contentLeft + Theme::TextInset, BendGUI::GetCenteredTextBaseline(titleCentre, labelScale),
                      labelScale, Theme::TextLightGray);
    // Close on the right, as a popup has; Cmd+L opens it again.
    std::string closeLabel = "Close";
    float closeWidth = BendGUI::GetTextWidth(closeLabel, labelScale) + Theme::TextInset * 4.0f;
    float closeLeft = cardX + cardWidth - inset - closeWidth;
    if (BendGUI::DrawButtonWithText(closeLeft, top + inset, closeWidth, Theme::HeightButtonSmall, closeLabel,
                                    Theme::Button, Theme::ButtonHover, Theme::TextLightGray, labelScale,
                                    Theme::RadiusButtonSmall, 0.0f, Theme::Border))
    {
        SetChatShown(false);
    }
    if (isWriting)
    {
        std::string status = turn.isStopping ? "Stopping..." : "Working";
        float statusWidth = BendGUI::GetTextWidth(status, labelScale);
        BendGUI::DrawText(status, closeLeft - Theme::PanelGap - Theme::TextInset - statusWidth,
                          BendGUI::GetCenteredTextBaseline(titleCentre, labelScale), labelScale, Theme::AppSign);
    }

    // The field and its button along the bottom.
    float fieldHeight = Theme::HeightButton + 6.0f;
    float buttonWidth = 58.0f;
    float fieldTop = top + cardHeight - inset - fieldHeight;
    float fieldWidth = contentWidth - buttonWidth - Theme::PanelGap;
    bool isSubmitted = BendGUI::DrawInput(contentLeft, fieldTop, fieldWidth, fieldHeight, chatPromptBuffer,
                                          Theme::Background, Theme::TextLightGray, Theme::RadiusButton,
                                          Theme::StrokeRegular, Theme::BorderLight, "Ask the Architect", labelScale);
    bool isButtonClicked = BendGUI::DrawButtonWithText(contentLeft + fieldWidth + Theme::PanelGap, fieldTop, buttonWidth, fieldHeight,
                                                       isWriting ? "Stop" : "Send", Theme::Button, Theme::ButtonHover,
                                                       Theme::TextLightGray, labelScale, Theme::RadiusButton,
                                                       Theme::StrokeRegular, Theme::Border);
    if (isWriting && isButtonClicked)
    {
        StopArchitect();
    }
    else if ((isSubmitted || isButtonClicked) && !isWriting && SendChatPrompt(chatPromptBuffer))
    {
        chatPromptBuffer.clear();
    }

    // The conversation between them: what was said, then — for the turn
    // running or the one just over — its steps, and the answer as it streams.
    struct ChatItem
    {
        const ChatWrap* wrap = nullptr;
        bool isUser = false;
        glm::vec4 color = glm::vec4(0.0f);
        float height = 0.0f;
        std::string id;
    };
    std::vector<ChatItem> items;
    float bubbleInset = 8.0f;
    float userWidth = contentWidth * 0.85f;
    auto addItem = [&](const std::string& text, bool isUser, glm::vec4 color, const std::string& id)
    {
        ChatItem item;
        item.isUser = isUser;
        item.color = color;
        item.id = id;
        // An answer is drawn Theme::TextInset in from the content's edge, as
        // every label of the side panel is: it wraps that much short of it on
        // both sides. Wrapped again only when its text or width changed.
        float width = isUser ? userWidth - bubbleInset * 2.0f : contentWidth - Theme::TextInset * 2.0f;
        ChatWrap& wrap = chatWraps[id];
        if (wrap.width != width || wrap.scale != labelScale || wrap.text.size() != text.size() || wrap.text != text)
        {
            wrap.text = text;
            wrap.width = width;
            wrap.scale = labelScale;
            wrap.lines = BendGUI::WrapText(text, width, labelScale, BendGUI::TextWrapMode::Wrap);
            wrap.widest = 0.0f;
            for (const std::string& line : wrap.lines)
            {
                wrap.widest = std::max(wrap.widest, BendGUI::GetTextWidth(line, labelScale));
            }
            chatWrapsMade++;
        }
        wrap.usedAt = chatFrames;
        item.wrap = &wrap;
        item.height = (float)std::max<size_t>(wrap.lines.size(), 1) * lineHeight + (isUser ? 10.0f : 4.0f);
        items.push_back(item);
    };

    // The history is read in place, under its lock, not copied: each
    // message's text is only compared with what its wrap was made from.
    size_t messageCount = 0;
    {
        ProjectService* projectService = Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService->projectMutex);
        const std::vector<ProjectService::ChatMessage>& messages = projectService->chatHistory;
        messageCount = messages.size();
        bool hasLastTurn = !turn.steps.empty() || isWriting;
        size_t lastAnswerIndex = messages.size();
        if (!isWriting && hasLastTurn && !messages.empty() && messages.back().sender == "AI")
        {
            lastAnswerIndex = messages.size() - 1;
        }
        for (size_t index = 0; index < messages.size(); ++index)
        {
            if (index == lastAnswerIndex)
            {
                // A finished turn's steps, folded into a line above its answer.
                addItem("Worked through " + std::to_string(turn.steps.size()) +
                            (turn.steps.size() == 1 ? " step" : " steps"),
                        false, Theme::TextGray, "chat-steps");
            }
            const ProjectService::ChatMessage& message = messages[index];
            bool isUser = message.sender == "User";
            addItem(message.text, isUser, Theme::TextLightGray, "chat-" + std::to_string(index));
        }
    }
    if (isWriting)
    {
        for (size_t index = 0; index < turn.steps.size(); ++index)
        {
            addItem(turn.steps[index], false, Theme::TextGray, "chat-step-" + std::to_string(index));
        }
        if (!turn.answer.empty())
        {
            addItem(turn.answer, false, Theme::TextLightGray, "chat-live");
        }
        else if (turn.steps.empty())
        {
            addItem("Thinking...", false, Theme::AppSign, "chat-thinking");
        }
    }
    // The latest turn's undo, under it, read from disk once a second or so.
    if (++chatUndoableAge > 60)
    {
        chatUndoableAge = 0;
        chatUndoable = aiService->ReadUndoableTurn(ProjectBuilder::ActiveProject().directory);
    }
    bool isUndoShown = !isWriting && chatUndoable.exists && messageCount > 0;
    if (!isUndoShown)
    {
        isChatUndoArmed = false;
    }
    if (messageCount == 0 && !isWriting)
    {
        addItem("Describe what to make or change. The Architect edits the project's files, builds them and "
                "answers here.",
                false, Theme::TextGray, "chat-empty");
    }

    float itemGap = 8.0f;
    float undoButtonHeight = Theme::HeightButtonSmall;
    float contentHeight = 0.0f;
    for (const ChatItem& item : items)
    {
        contentHeight += item.height + itemGap;
    }
    if (isUndoShown)
    {
        contentHeight += undoButtonHeight + itemGap;
    }

    // New lines scroll it to the bottom; the wheel moves it otherwise.
    size_t signature = (messageCount * 1000003u) ^ (turn.steps.size() * 7919u) ^ turn.answer.size() ^
                       (isWriting ? 0x5bd1e995u : 0u);
    if (signature != chatShownSignature)
    {
        chatShownSignature = signature;
        chatScroll = -1.0e7f;
    }

    float listTop = top + inset + Theme::HeightButtonSmall + 6.0f;
    float listBottom = fieldTop - 8.0f;
    float listHeight = std::max(listBottom - listTop, 0.0f);
    // A wrap no item used this frame is of a message gone.
    for (auto entry = chatWraps.begin(); entry != chatWraps.end();)
    {
        entry = entry->second.usedAt == chatFrames ? std::next(entry) : chatWraps.erase(entry);
    }

    BendGUI::BeginScrollView(cardX, listTop, cardWidth, listHeight, chatScroll, contentHeight);
    float itemY = listTop + chatScroll;
    // Only what the list shows is drawn. While the left button is down every
    // item is: a press away from a selected text clears its selection in
    // that text's own call.
    bool isEveryItemDrawn = Contexts::Get<WindowService>()->GetBridge()->IsLeftMouseButtonDown();
    chatItemsDrawn = 0;
    for (const ChatItem& item : items)
    {
        bool isSeen = itemY + item.height >= listTop && itemY <= listTop + listHeight;
        if (!isSeen && !isEveryItemDrawn)
        {
            itemY += item.height + itemGap;
            continue;
        }
        chatItemsDrawn++;
        if (item.isUser)
        {
            float bubbleWidth = item.wrap->widest + bubbleInset * 2.0f;
            float bubbleX = contentLeft + contentWidth - bubbleWidth;
            BendGUI::DrawPanel(bubbleX, itemY, bubbleWidth, item.height, Theme::Button, Theme::RadiusButton);
            BendGUI::DrawSelectableTextMultiline(item.id, item.wrap->lines, bubbleX + bubbleInset, itemY + 5.0f,
                                                 bubbleWidth - bubbleInset * 2.0f, lineHeight, labelScale, item.color);
        }
        else
        {
            BendGUI::DrawSelectableTextMultiline(item.id, item.wrap->lines, contentLeft + Theme::TextInset,
                                                 itemY + 2.0f, contentWidth - Theme::TextInset * 2.0f, lineHeight,
                                                 labelScale, item.color);
        }
        itemY += item.height + itemGap;
    }
    if (isUndoShown)
    {
        std::string label = isChatUndoArmed ? "Undo anyway: your later edits go too" : "Undo this turn";
        float labelWidth = BendGUI::GetTextWidth(label, labelScale) + Theme::TextInset * 4.0f;
        if (BendGUI::DrawButtonWithText(contentLeft, itemY, labelWidth, undoButtonHeight, label, Theme::Button,
                                        Theme::ButtonHover, Theme::TextLightGray, labelScale,
                                        Theme::RadiusButtonSmall, 0.0f, Theme::Border))
        {
            std::string message;
            if (!UndoArchitectTurn(isChatUndoArmed, message))
            {
                // Refused because the files changed since: the next click is
                // the developer saying so.
                isChatUndoArmed = chatUndoable.isChangedSince;
                LogService::Log("[Editor] " + message);
            }
        }
    }
    BendGUI::EndScrollView();

    EndSidePanelCard();
}

float EditorUIProjectScene::DrawPhysicsDebugToggle(float endX, float buttonY, float buttonWidth, float buttonHeight)
{
    isPhysicsToggleHovered = false;

    GameHost* host = Contexts::Get<GameHost>();
    if (host->ActiveGame() == nullptr || host->ActiveView() != GameView::Scene || !PhysicsRuntime::HasDebugRenderer())
    {
        return endX;
    }

    float iconSize = 14.0f;
    float buttonX = endX - buttonWidth;
    static unsigned int icon = 0;

    bool isShown = PhysicsRuntime::IsDebugShown();
    glm::vec4 restColor = isShown ? Theme::Button : Theme::Background;
    bool isButtonHovered = false;
    bool clicked = BendGUI::DrawButton(buttonX, buttonY, buttonWidth, buttonHeight, restColor, Theme::Button,
                                       Theme::RadiusButton, 0.0f, Theme::Border, &isButtonHovered, true);
    isPhysicsToggleHovered = isButtonHovered;
    if (clicked)
    {
        // What toggle_physics_debug does.
        PhysicsRuntime::ShowDebug(!isShown);
    }

    if (icon == 0)
    {
        icon = BendGUI::LoadIcon(Constants::IconPhysicsDebug);
    }
    glm::vec4 iconColor = isShown ? Theme::TextGray : Theme::TextLightGray;
    BendGUI::DrawIcon(icon, buttonX + (buttonWidth - iconSize) * 0.5f, buttonY + (buttonHeight - iconSize) * 0.5f,
                      iconSize, iconSize, iconColor);

    return buttonX;
}

float EditorUIProjectScene::DrawGizmosToggle(float endX, float buttonY, float buttonWidth, float buttonHeight)
{
    isGizmosToggleHovered = false;

    GameHost* host = Contexts::Get<GameHost>();
    if (host->ActiveGame() == nullptr)
    {
        return endX;
    }

    float iconSize = 14.0f;
    float buttonX = endX - buttonWidth;
    static unsigned int icon = 0;

    bool isShown = host->AreGizmosShown(host->ActiveView());
    glm::vec4 restColor = isShown ? Theme::Button : Theme::Background;
    bool isButtonHovered = false;
    bool clicked = BendGUI::DrawButton(buttonX, buttonY, buttonWidth, buttonHeight, restColor, Theme::Button,
                                       Theme::RadiusButton, 0.0f, Theme::Border, &isButtonHovered, true);
    isGizmosToggleHovered = isButtonHovered;
    if (clicked)
    {
        // What toggle_gizmos does.
        host->ShowGizmos(host->ActiveView(), !isShown);
    }

    if (icon == 0)
    {
        icon = BendGUI::LoadIcon(Constants::IconGizmos);
    }
    glm::vec4 iconColor = isShown ? Theme::TextGray : Theme::TextLightGray;
    BendGUI::DrawIcon(icon, buttonX + (buttonWidth - iconSize) * 0.5f, buttonY + (buttonHeight - iconSize) * 0.5f,
                      iconSize, iconSize, iconColor);

    return buttonX;
}
